// inet_ntop(3): a binary address back to text; IPv6 in its shortest form
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

static const char *ntop4(const uint8_t *src, char *dst, socklen_t size) {
  char text[INET_ADDRSTRLEN];

  snprintf(text, sizeof(text), "%u.%u.%u.%u", src[0], src[1], src[2], src[3]);
  if (strlen(text) + 1 > (size_t)size)
    return 0;
  strcpy(dst, text);
  return dst;
}

static const char *ntop6(const uint8_t *src, char *dst, socklen_t size) {
  uint16_t groups[8];
  char text[INET6_ADDRSTRLEN], *p = text;
  int i, best = -1, bestlen = 0, run = -1, runlen = 0;

  for (i = 0; i < 8; i++)
    groups[i] = (uint16_t)((src[i * 2] << 8) | src[i * 2 + 1]);
  // the longest run of zero groups, two or more of them, is written "::"
  for (i = 0; i < 8; i++) {
    if (groups[i] == 0) {
      if (run < 0) {
        run = i;
        runlen = 0;
      }
      if (++runlen > bestlen) {
        best = run;
        bestlen = runlen;
      }
    } else
      run = -1;
  }
  if (bestlen < 2)
    best = -1;
  for (i = 0; i < 8; i++) {
    if (i == best) {
      *p++ = ':';
      *p++ = ':';
      i += bestlen - 1;
      continue;
    }
    if (i != 0 && i != best + bestlen)
      *p++ = ':';
    p += sprintf(p, "%x", groups[i]);
  }
  if (strlen(text) + 1 > (size_t)size)
    return 0;
  strcpy(dst, text);
  return dst;
}

const char *inet_ntop(int family, const void *src, char *dst, socklen_t size) {
  const char *r;

  if (src == 0 || dst == 0 || size <= 0) {
    errno = EINVAL;
    return 0;
  }
  switch (family) {
  case AF_INET: r = ntop4(src, dst, size); break;
  case AF_INET6: r = ntop6(src, dst, size); break;
  default:
    errno = EAFNOSUPPORT;
    return 0;
  }
  if (r == 0) {
    errno = ENOSPC;
    return 0;
  }
  return r;
}
