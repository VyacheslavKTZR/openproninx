// fnusmit: a menu over the system's own tools. the menus are files under
// /usr/share/fnu/smit, so this program adds no command of its own.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fnu/sys.h>

#define MENUDIR "/usr/share/fnu/smit"
#define SHELL "/usr/bin/sh"
#define MAXDEPTH 16

enum { A_NONE, A_RUN, A_GOTO, A_VIEW };

struct ask {
  char *var, *prompt;
  struct ask *next;
};

struct item {
  char *label, *help, *confirm;
  struct ask *asks, **atail;
  int kind;
  char *arg;
};

struct menu {
  char *name, *title;
  struct item **items;
  int nitems, cap;
};

struct binding {
  const char *var, *value;
};

static struct menu **menus;
static int nmenus;
static struct menu *parsing;
static struct item *parsing_item;
static const char *parsing_path;
static int parsing_line;
static int interactive = 1;

static void browse(struct menu *m, int depth);

static void fail(const char *what, const char *detail) {
  if (parsing_path != 0)
    fprintf(stderr, "fnusmit: %s:%d: %s%s%s\n", parsing_path, parsing_line, what,
            detail != 0 ? ": " : "", detail != 0 ? detail : "");
  else
    fprintf(stderr, "fnusmit: %s%s%s\n", what, detail != 0 ? ": " : "",
            detail != 0 ? detail : "");
  exit(1);
}

static void *xrealloc(void *p, size_t n) {
  void *q = realloc(p, n);

  if (q == 0)
    fail("out of memory", 0);
  return q;
}

static char *xstrdup(const char *s) {
  char *p = strdup(s);

  if (p == 0)
    fail("out of memory", 0);
  return p;
}

// MENUS

static struct menu *menu_get(const char *name, int create) {
  struct menu *m;
  int i;

  for (i = 0; i < nmenus; i++)
    if (strcmp(menus[i]->name, name) == 0)
      return menus[i];
  if (!create)
    return 0;
  m = calloc(1, sizeof(*m));
  if (m == 0)
    fail("out of memory", 0);
  m->name = xstrdup(name);
  menus = xrealloc(menus, (size_t)(nmenus + 1) * sizeof(*menus));
  menus[nmenus++] = m;
  return m;
}

static struct item *item_new(struct menu *m, const char *label) {
  struct item *it = calloc(1, sizeof(*it));

  if (it == 0)
    fail("out of memory", 0);
  it->label = xstrdup(label);
  it->atail = &it->asks;
  if (m->nitems == m->cap) {
    m->cap = m->cap != 0 ? m->cap * 2 : 8;
    m->items = xrealloc(m->items, (size_t)m->cap * sizeof(*m->items));
  }
  m->items[m->nitems++] = it;
  return it;
}

static void action(struct item *it, int kind, const char *arg) {
  if (it->kind != A_NONE)
    fail("an item takes one action only", it->label);
  it->kind = kind;
  it->arg = xstrdup(arg);
}

static void close_item(void) {
  if (parsing_item != 0 && parsing_item->kind == A_NONE)
    fail("the item has no action", parsing_item->label);
  parsing_item = 0;
}

// PARSING

static char *trim(char *s) {
  char *end;

  while (*s == ' ' || *s == '\t')
    s++;
  for (end = s + strlen(s); end > s && (end[-1] == ' ' || end[-1] == '\t'); end--)
    ;
  *end = 0;
  return s;
}

static void line_parse(char *line) {
  char *key = line, *rest;

  while (*key == ' ' || *key == '\t')
    key++;
  if (*key == 0 || *key == '#')
    return;
  rest = key;
  while (*rest != 0 && *rest != ' ' && *rest != '\t')
    rest++;
  if (*rest != 0)
    *rest++ = 0;
  rest = trim(rest);

  if (strcmp(key, "menu") == 0) {
    close_item();
    if (*rest == 0)
      fail("menu needs a name", 0);
    parsing = menu_get(rest, 1);
  } else if (strcmp(key, "endmenu") == 0) {
    if (parsing == 0)
      fail("endmenu outside a menu", 0);
    close_item();
    parsing = 0;
  } else if (strcmp(key, "title") == 0) {
    if (parsing == 0)
      fail("title outside a menu", 0);
    free(parsing->title);
    parsing->title = xstrdup(rest);
  } else if (strcmp(key, "item") == 0) {
    if (parsing == 0)
      fail("item outside a menu", 0);
    if (*rest == 0)
      fail("item needs a label", 0);
    close_item();
    parsing_item = item_new(parsing, rest);
  } else if (strcmp(key, "help") == 0) {
    if (parsing_item == 0)
      fail("help outside an item", 0);
    free(parsing_item->help);
    parsing_item->help = xstrdup(rest);
  } else if (strcmp(key, "confirm") == 0) {
    if (parsing_item == 0)
      fail("confirm outside an item", 0);
    free(parsing_item->confirm);
    parsing_item->confirm = xstrdup(rest);
  } else if (strcmp(key, "ask") == 0) {
    struct ask *a;
    char *var = rest, *prompt = rest;

    if (parsing_item == 0)
      fail("ask outside an item", 0);
    while (*prompt != 0 && *prompt != ' ' && *prompt != '\t')
      prompt++;
    if (*prompt != 0)
      *prompt++ = 0;
    if (*var == 0)
      fail("ask needs a variable name", 0);
    prompt = trim(prompt);
    a = calloc(1, sizeof(*a));
    if (a == 0)
      fail("out of memory", 0);
    a->var = xstrdup(var);
    if (*prompt != 0)
      a->prompt = xstrdup(prompt);
    *parsing_item->atail = a;
    parsing_item->atail = &a->next;
  } else if (strcmp(key, "run") == 0) {
    if (parsing_item == 0)
      fail("run outside an item", 0);
    if (*rest == 0)
      fail("run needs a command", 0);
    action(parsing_item, A_RUN, rest);
  } else if (strcmp(key, "goto") == 0) {
    if (parsing_item == 0)
      fail("goto outside an item", 0);
    if (*rest == 0)
      fail("goto needs a menu name", 0);
    action(parsing_item, A_GOTO, rest);
  } else if (strcmp(key, "view") == 0) {
    if (parsing_item == 0)
      fail("view outside an item", 0);
    if (*rest == 0)
      fail("view needs a path", 0);
    action(parsing_item, A_VIEW, rest);
  } else
    fail("unknown keyword", key);
}

static int parse_file(const char *path) {
  FILE *f;
  char *line = 0;
  size_t cap = 0;
  ssize_t n;

  if ((f = fopen(path, "r")) == 0) {
    fprintf(stderr, "fnusmit: %s: %s\n", path, strerror(errno));
    return -1;
  }
  parsing_path = path;
  parsing_line = 0;
  while ((n = getline(&line, &cap, f)) >= 0) {
    parsing_line++;
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
      line[--n] = 0;
    line_parse(line);
  }
  if (parsing != 0 || parsing_item != 0)
    fail("the file ends inside a menu", 0);
  free(line);
  fclose(f);
  return 0;
}

static int compare_names(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}

// every file in the directory, in name order
static int parse_dir(const char *dir) {
  char **names = 0, *path;
  int n = 0, i, r = 0;
  struct dirent *d;
  DIR *dp;
  size_t len;

  if ((dp = opendir(dir)) == 0) {
    fprintf(stderr, "fnusmit: %s: %s\n", dir, strerror(errno));
    return -1;
  }
  while ((d = readdir(dp)) != 0)
    if (d->d_name[0] != '.') {
      names = xrealloc(names, (size_t)(n + 1) * sizeof(*names));
      names[n++] = xstrdup(d->d_name);
    }
  closedir(dp);
  qsort(names, (size_t)n, sizeof(*names), compare_names);
  for (i = 0; i < n; i++) {
    len = strlen(dir) + strlen(names[i]) + 2;
    path = xrealloc(0, len);
    snprintf(path, len, "%s/%s", dir, names[i]);
    if (parse_file(path) < 0)
      r = -1;
    free(path);
    free(names[i]);
  }
  free(names);
  return r;
}

static void validate(void) {
  int i, j;

  for (i = 0; i < nmenus; i++)
    for (j = 0; j < menus[i]->nitems; j++) {
      struct item *it = menus[i]->items[j];

      if (it->kind == A_GOTO && menu_get(it->arg, 0) == 0) {
        parsing_path = 0;
        fprintf(stderr, "fnusmit: item '%s' goes to an unknown menu '%s'\n",
                it->label, it->arg);
        exit(1);
      }
    }
}

// THE SCREEN

static int read_line(const char *prompt, char *buf, size_t len) {
  size_t n;

  if (prompt != 0) {
    fputs(prompt, stdout);
    fflush(stdout);
  }
  if (fgets(buf, (int)len, stdin) == 0)
    return 0;
  n = strlen(buf);
  while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
    buf[--n] = 0;
  return 1;
}

static void pause_here(void) {
  char buf[16];

  if (interactive)
    read_line("Press Enter to continue...", buf, sizeof(buf));
}

static void rule(size_t n) {
  while (n-- > 0)
    putchar('=');
  putchar('\n');
}

static void show_menu(struct menu *m, int depth) {
  const char *title = m->title != 0 ? m->title : m->name;
  int i;

  printf("\n");
  rule(strlen(title));
  printf("%s\n", title);
  rule(strlen(title));
  printf("\n");
  for (i = 0; i < m->nitems; i++)
    printf("  %2d. %s\n", i + 1, m->items[i]->label);
  if (m->nitems == 0)
    printf("      (no items)\n");
  printf("\n  q. %s\n\n", depth > 0 ? "Back" : "Quit");
}

// {NAME} in a command is an answer; in a path it is the answer itself
static char *expand(const char *text, struct binding *b, int nb, int quote) {
  size_t cap = strlen(text) + 64, len = 0;
  char *out = xrealloc(0, cap), *name;
  const char *p = text;

  while (*p != 0) {
    if (*p == '{') {
      const char *end = strchr(p + 1, '}');
      int i, found = 0;

      if (end != 0) {
        name = xrealloc(0, (size_t)(end - p));
        memcpy(name, p + 1, (size_t)(end - p - 1));
        name[end - p - 1] = 0;
        for (i = 0; i < nb; i++)
          if (strcmp(b[i].var, name) == 0) {
            const char *v = b[i].value;

            // one more byte for each quote, plus two around the whole
            if (len + strlen(v) * 4 + 8 > cap) {
              cap = (len + strlen(v) * 4 + 8) * 2;
              out = xrealloc(out, cap);
            }
            if (quote) {
              out[len++] = '\'';
              for (; *v != 0; v++) {
                if (*v == '\'') {
                  memcpy(out + len, "'\\''", 4);
                  len += 4;
                } else
                  out[len++] = *v;
              }
              out[len++] = '\'';
            } else {
              memcpy(out + len, v, strlen(v));
              len += strlen(v);
            }
            found = 1;
            break;
          }
        free(name);
        if (found) {
          p = end + 1;
          continue;
        }
      }
    }
    if (len + 2 > cap) {
      cap *= 2;
      out = xrealloc(out, cap);
    }
    out[len++] = *p++;
  }
  out[len] = 0;
  return out;
}

static int view(const char *path) {
  char buf[512];
  ssize_t n;
  FILE *f;

  if ((f = fopen(path, "r")) == 0) {
    fprintf(stderr, "fnusmit: %s: %s\n", path, strerror(errno));
    return -1;
  }
  while ((n = (ssize_t)fread(buf, 1, sizeof(buf), f)) > 0)
    fwrite(buf, 1, (size_t)n, stdout);
  fclose(f);
  return 0;
}

static int run(const char *command) {
  pid_t pid;
  int status;

  fflush(stdout);
  fflush(stderr);
  if ((pid = fork()) < 0) {
    fprintf(stderr, "fnusmit: fork: %s\n", strerror(errno));
    return -1;
  }
  if (pid == 0) {
    execl(SHELL, "sh", "-c", command, (char *)0);
    _exit(127);
  }
  while (waitpid(pid, &status, 0) < 0)
    if (errno != EINTR)
      return -1;
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static void run_item(struct item *it, int depth) {
  struct binding values[32];
  struct ask *a;
  char answer[256], line[64];
  int n = 0, r = 0;

  if (depth >= MAXDEPTH) {
    printf("\nfnusmit: the menus go too deep\n");
    pause_here();
    return;
  }
  if (it->help != 0)
    printf("\n%s\n", it->help);
  else if (it->kind != A_GOTO)
    printf("\n%s\n", it->label);
  if (it->confirm != 0) {
    printf("\n%s [y/N] ", it->confirm);
    fflush(stdout);
    if (!read_line(0, line, sizeof(line)) || (line[0] != 'y' && line[0] != 'Y')) {
      printf("cancelled\n");
      pause_here();
      return;
    }
  }
  for (a = it->asks; a != 0; a = a->next) {
    if (n == (int)(sizeof(values) / sizeof(values[0]))) {
      printf("fnusmit: too many answers\n");
      return;
    }
    snprintf(line, sizeof(line), "%s: ", a->prompt != 0 ? a->prompt : a->var);
    if (!read_line(line, answer, sizeof(answer)) || answer[0] == 0) {
      printf("cancelled\n");
      pause_here();
      return;
    }
    values[n].var = a->var;
    values[n].value = xstrdup(answer);
    n++;
  }
  if (it->kind == A_GOTO) {
    struct menu *m = menu_get(it->arg, 0);

    if (m != 0)
      browse(m, depth + 1);
  } else if (it->kind == A_VIEW) {
    char *path = expand(it->arg, values, n, 0);

    view(path);
    free(path);
    pause_here();
  } else if (it->kind == A_RUN) {
    char *command = expand(it->arg, values, n, 1);

    printf("\n%s\n\n", command);
    fflush(stdout);
    r = run(command);
    if (r != 0)
      printf("\nfnusmit: exit status %d\n", r);
    free(command);
    pause_here();
  } else {
    printf("fnusmit: the item does nothing\n");
    pause_here();
  }
  while (n-- > 0)
    free((char *)values[n].value);
}

static void browse(struct menu *m, int depth) {
  char line[64];
  char *end;
  long n;

  for (;;) {
    show_menu(m, depth);
    if (!read_line("Select: ", line, sizeof(line))) {
      printf("\n");
      return;
    }
    if (line[0] == 0)
      continue;
    if (line[0] == 'q' || line[0] == 'Q')
      return;
    n = strtol(line, &end, 10);
    if (*end != 0 || n < 1 || n > m->nitems) {
      printf("\nThere is no item '%s'.\n", line);
      pause_here();
      continue;
    }
    run_item(m->items[n - 1], depth);
  }
}

// MAIN

static void usage(void) {
  fprintf(stderr,
          "usage: fnusmit [-f path] [-m menu] [-e number] [-l]\n"
          "  -f path    the menu file, or a directory of them (default " MENUDIR
          ")\n"
          "  -m menu    open this menu (default main)\n"
          "  -e number  run that item of the menu, then exit\n"
          "  -l         list the menus\n");
  exit(2);
}

int main(int argc, char **argv) {
  const char *path = MENUDIR, *start = "main";
  int ch, list = 0, execute = 0, i;
  struct stat st;
  struct menu *m;

  while ((ch = getopt(argc, argv, "f:m:e:lh")) != -1)
    switch (ch) {
    case 'f': path = optarg; break;
    case 'm': start = optarg; break;
    case 'e':
      execute = (int)strtol(optarg, 0, 10);
      if (execute < 1)
        usage();
      break;
    case 'l': list = 1; break;
    default: usage();
    }
  if (optind != argc)
    usage();

  if (stat(path, &st) < 0) {
    fprintf(stderr, "fnusmit: %s: %s\n", path, strerror(errno));
    return 1;
  }
  if (S_ISDIR(st.st_mode)) {
    if (parse_dir(path) < 0)
      return 1;
  } else if (parse_file(path) < 0)
    return 1;
  validate();

  if (list) {
    for (i = 0; i < nmenus; i++)
      printf("%-16s %s\n", menus[i]->name,
             menus[i]->title != 0 ? menus[i]->title : "");
    return 0;
  }
  if ((m = menu_get(start, 0)) == 0) {
    fprintf(stderr, "fnusmit: no menu called '%s'\n", start);
    return 1;
  }
  if (getuid() != 0)
    printf("fnusmit: some items need root\n");
  if (execute != 0) {
    interactive = 0;
    if (execute > m->nitems) {
      fprintf(stderr, "fnusmit: %s has %d items\n", m->name, m->nitems);
      return 1;
    }
    run_item(m->items[execute - 1], 0);
    return 0;
  }
  browse(m, 0);
  return 0;
}
