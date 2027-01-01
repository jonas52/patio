// SPDX-License-Identifier: GPL-3.0-only
// Télécommande : petit serveur web limité au réseau local, protégé par un code secret de 128 bits.
#ifndef REMOTE_H
#define REMOTE_H
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

typedef void (*RemoteCmd)(void* ctx, const char* what, double v, int i);
typedef struct {
  pthread_mutex_t mu;
  pthread_t th;
  _Atomic bool run;
  _Atomic int busy;
  int fd, port;
  char token[33];
  char *page, *state;
  unsigned char* art;
  size_t artLen;
  const void* icon;
  size_t iconLen;
  RemoteCmd cmd;
  void* ctx;
} Remote;
typedef struct {
  Remote* r;
  int fd;
} RemoteConn;

static bool remoteLocal(uint32_t ip) {  // adresses privées uniquement
  return (ip >> 24) == 10 || (ip >> 20) == 0xAC1 || (ip >> 16) == 0xC0A8 || (ip >> 24) == 127 ||
         (ip >> 16) == 0xA9FE;
}
static void remoteWrite(int fd, const void* p, size_t n) {
  const char* c = p;
  while (n) {
    ssize_t k = send(fd, c, n, 0);
    if (k <= 0)
      return;
    c += k;
    n -= (size_t)k;
  }
}
static void remoteReply(int fd, const char* status, const char* type, const void* body, size_t n) {
  char h[900];
  int k = snprintf(h, sizeof h,
                   "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: "
                   "close\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\n"
                   "X-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\nContent-Security-Policy: "
                   "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; "
                   "img-src 'self'; connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors "
                   "'none'\r\n\r\n",
                   status, type, n);
  remoteWrite(fd, h, (size_t)k);
  if (n)
    remoteWrite(fd, body, n);
}
static bool remoteToken(const char* a, const char* b) {
  unsigned char d = 0;
  for (int i = 0; i < 32; i++) {
    if (!a[i])
      return false;
    d |= (unsigned char)(a[i] ^ b[i]);
  }
  return d == 0;
}
static void remoteHandle(Remote* r, int fd) {
  char q[2049];
  size_t n = 0;
  char* end = NULL;
  while (n < sizeof q - 1 && !end) {
    ssize_t k = recv(fd, q + n, sizeof q - 1 - n, 0);
    if (k <= 0)
      return;
    n += (size_t)k;
    q[n] = 0;
    end = strstr(q, "\r\n\r\n");
  }
  bool get = !strncmp(q, "GET /", 5), post = !strncmp(q, "POST /", 6);
  if (!end || !(get || post)) {
    remoteReply(fd, "400 Bad Request", "text/plain", "", 0);
    return;
  }
  char tok[33];
  pthread_mutex_lock(&r->mu);
  memcpy(tok, r->token, 33);
  pthread_mutex_unlock(&r->mu);
  char* p = q + (get ? 5 : 6);
  if (strlen(p) < 33 || !remoteToken(p, tok) || p[32] != '/') {
    usleep(200000);
    remoteReply(fd, "404 Not Found", "text/plain", "", 0);
    return;
  }
  p += 33;
  if (get && *p == ' ')
    remoteReply(fd, "200 OK", "text/html; charset=utf-8", r->page, strlen(r->page));
  else if (get && !strncmp(p, "state ", 6)) {
    pthread_mutex_lock(&r->mu);
    char* s = strdup(r->state ? r->state : "{}");
    pthread_mutex_unlock(&r->mu);
    remoteReply(fd, "200 OK", "application/json; charset=utf-8", s, strlen(s));
    free(s);
  } else if (get && !strncmp(p, "icon.png ", 9) && r->icon)
    remoteReply(fd, "200 OK", "image/png", r->icon, r->iconLen);
  else if (get && !strncmp(p, "art", 3) && (p[3] == ' ' || p[3] == '?')) {
    pthread_mutex_lock(&r->mu);
    size_t len = r->artLen;
    unsigned char* a = len ? malloc(len) : NULL;
    if (a)
      memcpy(a, r->art, len);
    pthread_mutex_unlock(&r->mu);
    if (a)
      remoteReply(fd, "200 OK", a[0] == 0x89 ? "image/png" : "image/jpeg", a, len);
    else
      remoteReply(fd, "404 Not Found", "text/plain", "", 0);
    free(a);
  } else if (post && !strncmp(p, "cmd?", 4)) {
    char what[8] = {0};
    int v = 0, i = -1;
    int k = sscanf(p + 4, "do=%7[a-z]&v=%d&i=%d", what, &v, &i);
    static const struct {
      const char* n;
      int lo, hi;
      bool needs;
    } OKS[] = {{"toggle", 0, 0, false},   {"next", 0, 0, false},  {"prev", 0, 0, false},
               {"seek", 0, 86400, false}, {"vol", 0, 100, false}, {"mute", 0, 1, false},
               {"undo", 0, 0, false},     {"redo", 0, 0, false},  {"sync", 0, 0, false},
               {"act", 0, 0, false},      {"pre", 0, 99, false},  {"src", 0, 99, false},
               {"sp", 0, 100, true},      {"on", 0, 1, true},     {"smute", 0, 1, true},
               {"low", -24, 24, true},    {"mid", -24, 24, true}, {"high", -24, 24, true},
               {"delay", 0, 1000, true},  {"ch", 0, 3, true},     {"beep", 0, 0, true}};
    bool ok = false;
    for (size_t j = 0; j < sizeof OKS / sizeof *OKS; j++)
      if (!strcmp(what, OKS[j].n))
        ok = v >= OKS[j].lo && v <= OKS[j].hi && (OKS[j].needs ? i >= 0 && i < 10000 : i == -1);
    if (k < 1 || !ok) {
      remoteReply(fd, "400 Bad Request", "text/plain", "", 0);
      return;
    }
    r->cmd(r->ctx, what, v, i);
    remoteReply(fd, "204 No Content", "text/plain", "", 0);
  } else
    remoteReply(fd, "404 Not Found", "text/plain", "", 0);
}
static void* remoteConn(void* a) {
  RemoteConn c = *(RemoteConn*)a;
  free(a);
  struct timeval t = {4, 0};
  setsockopt(c.fd, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof t);
  setsockopt(c.fd, SOL_SOCKET, SO_SNDTIMEO, &t, sizeof t);
  remoteHandle(c.r, c.fd);
  shutdown(c.fd, SHUT_WR);
  close(c.fd);
  atomic_fetch_sub(&c.r->busy, 1);
  return NULL;
}
static void* remoteLoop(void* a) {
  Remote* r = a;
  while (r->run) {
    struct pollfd f = {r->fd, POLLIN, 0};
    if (poll(&f, 1, 250) <= 0)
      continue;
    struct sockaddr_in s;
    socklen_t n = sizeof s;
    int fd = accept(r->fd, (struct sockaddr*)&s, &n);
    if (fd < 0)
      continue;
    if (!remoteLocal(ntohl(s.sin_addr.s_addr)) || r->busy >= 24) {
      close(fd);
      continue;
    }
    RemoteConn* c = malloc(sizeof *c);
    c->r = r;
    c->fd = fd;
    atomic_fetch_add(&r->busy, 1);
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &at, remoteConn, c)) {
      close(fd);
      free(c);
      atomic_fetch_sub(&r->busy, 1);
    }
    pthread_attr_destroy(&at);
  }
  return NULL;
}
static Remote* remoteNew(const char* page, RemoteCmd cmd, void* ctx) {
  Remote* r = calloc(1, sizeof *r);
  pthread_mutex_init(&r->mu, NULL);
  signal(SIGPIPE, SIG_IGN);
  r->page = strdup(page);
  r->cmd = cmd;
  r->ctx = ctx;
  r->fd = -1;
  return r;
}
static void remoteSetToken(Remote* r, const char* t) {
  pthread_mutex_lock(&r->mu);
  strncpy(r->token, t, 32);
  pthread_mutex_unlock(&r->mu);
}
static void remoteSetState(Remote* r, const char* s) {
  char* c = strdup(s);
  pthread_mutex_lock(&r->mu);
  char* o = r->state;
  r->state = c;
  pthread_mutex_unlock(&r->mu);
  free(o);
}
static void remoteSetArt(Remote* r, const void* p, size_t n) {
  unsigned char* c = n ? malloc(n) : NULL;
  if (c)
    memcpy(c, p, n);
  pthread_mutex_lock(&r->mu);
  unsigned char* o = r->art;
  r->art = c;
  r->artLen = c ? n : 0;
  pthread_mutex_unlock(&r->mu);
  free(o);
}
// Écoute uniquement sur l'adresse donnée (celle du Wi-Fi)
static bool remoteStart(Remote* r, const char* ip) {
  if (r->run)
    return true;
  if (strlen(r->token) != 32)
    return false;
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  if (inet_pton(AF_INET, ip, &a.sin_addr) != 1 || !remoteLocal(ntohl(a.sin_addr.s_addr)))
    return false;
  for (int port = 48618; port < 48624; port++) {
    int fd = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    if (fd < 0)
      return false;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    a.sin_port = htons((uint16_t)port);
    if (bind(fd, (struct sockaddr*)&a, sizeof a) == 0 && listen(fd, 16) == 0) {
      r->fd = fd;
      r->port = port;
      r->run = true;
      if (pthread_create(&r->th, NULL, remoteLoop, r) == 0)
        return true;
      r->run = false;
    }
    close(fd);
  }
  return false;
}
static void remoteStop(Remote* r) {
  if (!r->run)
    return;
  r->run = false;
  pthread_join(r->th, NULL);
  close(r->fd);
  r->fd = -1;
}
#endif
