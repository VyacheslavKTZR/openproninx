// inet_pton(3): text to a binary address, IPv4 or IPv6
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <errno.h>
#include <string.h>

static int hexval(int c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

static int pton4(const char *text, uint8_t *out) {
  int i, v, digits;

  for (i = 0; i < 4; i++) {
    for (v = 0, digits = 0; *text >= '0' && *text <= '9'; text++) {
      v = v * 10 + (*text - '0');
      if (++digits > 3 || v > 255)
        return 0;
    }
    if (digits == 0)
      return 0;
    out[i] = (uint8_t)v;
    if (i < 3 && *text++ != '.')
      return 0;
  }
  return *text == 0;
}

// one group of 1 to 4 hex digits, then "*pp" points after it
static int group(const char **pp, uint16_t *value) {
  const char *p = *pp;
  int digits = 0, v = 0, d;

  while ((d = hexval((unsigned char)*p)) >= 0) {
    if (++digits > 4)
      return 0;
    v = (v << 4) | d;
    p++;
  }
  if (digits == 0)
    return 0;
  *value = (uint16_t)v;
  *pp = p;
  return 1;
}

static int pton6(const char *text, uint8_t *out) {
  char head[64];
  const char *dot = strrchr(text, '.'), *colon, *p;
  uint16_t groups[8];
  uint8_t v4[4];
  int n = 0, gap = -1, i, shift, v4n = 0;
  size_t len;

  memset(groups, 0, sizeof(groups));
  if (dot != 0) {
    // an IPv4 address in the last 32 bits
    if ((colon = strrchr(text, ':')) == 0 || !pton4(colon + 1, v4))
      return 0;
    v4n = 2;
    len = (size_t)(colon - text);
    if (len > 0 && text[len - 1] == ':')
      len++;
  } else
    len = strlen(text);
  if (len >= sizeof(head))
    return 0;
  memcpy(head, text, len);
  head[len] = 0;

  p = head;
  if (*p == ':') {
    if (p[1] != ':')
      return 0;
    gap = 0;
    p += 2;
  }
  while (*p != 0) {
    if (n + v4n >= 8 || !group(&p, &groups[n]))
      return 0;
    n++;
    if (*p == 0)
      break;
    if (*p != ':')
      return 0;
    if (p[1] == ':') {
      if (gap >= 0)
        return 0;
      gap = n;
      p += 2;
      if (*p == 0)
        break;
    } else
      p++;
  }
  if (gap >= 0) {
    shift = 8 - v4n - n;
    if (shift <= 0)
      return 0;
    for (i = n - 1; i >= gap; i--)
      groups[i + shift] = groups[i];
    for (i = gap; i < gap + shift; i++)
      groups[i] = 0;
    n += shift;
  } else if (n + v4n != 8)
    return 0;
  if (v4n != 0) {
    groups[6] = (uint16_t)((v4[0] << 8) | v4[1]);
    groups[7] = (uint16_t)((v4[2] << 8) | v4[3]);
  }
  for (i = 0; i < 8; i++) {
    out[i * 2] = (uint8_t)(groups[i] >> 8);
    out[i * 2 + 1] = (uint8_t)(groups[i] & 0xff);
  }
  return 1;
}

int inet_pton(int family, const char *text, void *out) {
  if (text == 0 || out == 0) {
    errno = EINVAL;
    return -1;
  }
  switch (family) {
  case AF_INET: return pton4(text, out);
  case AF_INET6: return pton6(text, out);
  default:
    errno = EAFNOSUPPORT;
    return -1;
  }
}
