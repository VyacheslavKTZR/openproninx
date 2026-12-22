# FNU System Management Interface Tool

`fnusmit` is a menu over the system's own tools. There is no second copy of
each tool inside it: a menu item runs a command that the image already has.
The menus are data files, so a new function is a new file, not a new build.

```
root@openproninx [~] # smit
```

`smit` is a link to `fnusmit`. The program reads every file in
`/usr/share/fnu/smit`, puts the menus together by name, and shows `main`.

## Using it

```
  FNU System Management
  =====================

    1. Network and interfaces
    2. User accounts and groups
    ...

    q. Quit
```

Type a number to open that item. `q` goes back one menu, or leaves the
program. An item asks for the values it needs before it runs. An empty
answer cancels the item. Read-only output waits for Enter.

Run one item without the menus, for a script:

```
smit -m network -e 1
```

## Options

| option | meaning |
| :--- | :--- |
| `-f path` | a menu file, or a directory of them (default `/usr/share/fnu/smit`) |
| `-m menu` | open this menu (default `main`) |
| `-e number` | run that item, then exit |
| `-l` | list the menus |

## The file format

A file holds one or more menus. A file may add items to a menu that another
file made; the names join them. Every file in the directory is read in name
order.

```
menu network
title Network and interfaces

item Show the interfaces and their addresses
help netinfo lists every interface.
run netinfo

item Ping a host
ask Host [Host]
run ping {Host}

endmenu
```

| line | meaning |
| :--- | :--- |
| `menu NAME` | start a menu, or continue one with that name |
| `title TEXT` | the heading of the menu |
| `item LABEL` | start an item; the lines below belong to it |
| `help TEXT` | what the item does; shown before it runs |
| `confirm TEXT` | ask first; only `y` or `Y` goes on |
| `ask VAR [TEXT]` | read a line into `VAR`; `TEXT` is the prompt |
| `run COMMAND` | run it with `/usr/bin/sh -c` |
| `goto NAME` | open another menu |
| `view PATH` | print a file |
| `endmenu` | end the menu |

An item takes one action: `run`, `goto` or `view`. A line that starts with
`#` is a comment. A bad line stops the program with the file and the line
number, so a broken file is easy to find.

`{VAR}` in a `run` command becomes the answer, quoted for the shell. In a
`view` path it becomes the answer as it is. A name that no `ask` declared
stays as it was written.

## A new function

Write a file in `/usr/share/fnu/smit`, for example `95-backup.menu`:

```
menu backup
title Backups

item Copy the home directories to /data
confirm Copy them now?
ask Name [Name of the copy]
run pax -rw -s /home/ {Name} /data/

endmenu
```

Add `item Backups` with `goto backup` to the `main` menu, or let another file
do it. The program needs no change.
