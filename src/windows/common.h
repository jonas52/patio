// SPDX-License-Identifier: GPL-3.0-only
// Outils communs : textes, JSON et envoi de messages à l'interface.
#ifndef COMMON_H
#define COMMON_H
#include <stdio.h>
#include <windows.h>

#define RELEASE(p)                                       \
  do {                                                   \
    if (p) {                                             \
      ((IUnknown*)(p))->lpVtbl->Release((IUnknown*)(p)); \
      (p) = NULL;                                        \
    }                                                    \
  } while (0)

static char* toUtf8(const WCHAR* w) {
  if (!w)
    return strdup("");
  int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
  char* s = calloc(1, (size_t)n + 1);
  WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
  return s;
}
static WCHAR* toWide(const char* s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s ? s : "", -1, NULL, 0);
  WCHAR* w = calloc((size_t)n + 1, sizeof *w);
  MultiByteToWideChar(CP_UTF8, 0, s ? s : "", -1, w, n);
  return w;
}

// --- Texte extensible
typedef struct {
  char* s;
  size_t n, cap;
} Buf;
static void bufAdd(Buf* b, const char* s, size_t n) {
  if (b->n + n + 1 > b->cap) {
    b->cap = (b->n + n + 1) * 2;
    b->s = realloc(b->s, b->cap);
  }
  memcpy(b->s + b->n, s, n);
  b->n += n;
  b->s[b->n] = 0;
}
static void bufStr(Buf* b, const char* s) {
  bufAdd(b, s, strlen(s));
}
static void bufFmt(Buf* b, const char* f, ...) {
  char t[512];
  va_list a;
  va_start(a, f);
  int n = vsnprintf(t, sizeof t, f, a);
  va_end(a);
  bufAdd(b, t, n < (int)sizeof t ? (size_t)n : sizeof t - 1);
}
static void bufJson(Buf* b, const char* s) {  // texte entre guillemets, échappé
  bufStr(b, "\"");
  for (; *s; s++) {
    unsigned char c = (unsigned char)*s;
    if (c == '"' || c == '\\') {
      char e[2] = {'\\', (char)c};
      bufAdd(b, e, 2);
    } else if (c < 32)
      bufFmt(b, "\\u%04x", c);
    else
      bufAdd(b, s, 1);
  }
  bufStr(b, "\"");
}

// --- Lecture d'un objet JSON simple, tel que l'envoie l'interface
static const char* jsonSkip(const char* p) {  // saute une valeur
  int depth = 0;
  for (; *p; p++) {
    if (*p == '"') {
      for (p++; *p && *p != '"'; p++)
        if (*p == '\\' && p[1])
          p++;
      if (!*p)
        return p;
      if (!depth)
        return p + 1;
    } else if (*p == '{' || *p == '[')
      depth++;
    else if (*p == '}' || *p == ']') {
      if (depth <= 1)
        return depth ? p + 1 : p;
      depth--;
    } else if (!depth && *p == ',')
      return p;
  }
  return p;
}
static const char* jsonGet(const char* p, const char* key) {
  size_t k = strlen(key);
  while (*p && *p != '{')
    p++;
  if (*p)
    p++;
  while (*p && *p != '}') {
    while (*p == ' ' || *p == ',')
      p++;
    if (*p != '"')
      return NULL;
    bool same = !strncmp(p + 1, key, k) && p[k + 1] == '"';
    p = jsonSkip(p);
    while (*p == ' ' || *p == ':')
      p++;
    if (same)
      return p;
    p = jsonSkip(p);
  }
  return NULL;
}
static unsigned hex4(const char* p) {
  unsigned v = 0;
  for (int i = 0; i < 4; i++) {
    char c = p[i];
    int d = c >= '0' && c <= '9'   ? c - '0'
            : c >= 'a' && c <= 'f' ? c - 'a' + 10
            : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                   : -1;
    if (d < 0)
      return 0xFFFD;
    v = v * 16 + (unsigned)d;
  }
  return v;
}
static char* jsonText(const char* p) {  // décode un texte ; à libérer
  if (!p || *p != '"')
    return strdup("");
  char *r = malloc(strlen(p) * 2 + 1), *o = r;
  for (p++; *p && *p != '"'; p++) {
    if (*p != '\\') {
      *o++ = *p;
      continue;
    }
    p++;
    if (!*p)
      break;
    if (*p == 'n')
      *o++ = '\n';
    else if (*p == 't')
      *o++ = '\t';
    else if (*p == 'r')
      *o++ = '\r';
    else if (*p == 'b' || *p == 'f')
      *o++ = ' ';
    else if (*p == 'u' && strlen(p) >= 5) {
      WCHAR w[2] = {(WCHAR)hex4(p + 1), 0};
      int n = 1;
      p += 4;
      if (w[0] >= 0xD800 && w[0] < 0xDC00 && p[1] == '\\' && p[2] == 'u' && strlen(p) >= 7) {
        w[1] = (WCHAR)hex4(p + 3);
        n = 2;
        p += 6;
      }
      o += WideCharToMultiByte(CP_UTF8, 0, w, n, o, 8, NULL, NULL);
    } else
      *o++ = *p;
  }
  *o = 0;
  return r;
}
static char* jsonStr(const char* json, const char* key) {
  return jsonText(jsonGet(json, key));
}
static double jsonNum(const char* json, const char* key, double lo, double hi) {
  const char* p = jsonGet(json, key);
  double v = p && *p != '"' ? strtod(p, NULL) : lo;
  return isfinite(v) ? fmin(hi, fmax(lo, v)) : lo;
}
static bool jsonBool(const char* json, const char* key) {
  const char* p = jsonGet(json, key);
  return p && !strncmp(p, "true", 4);
}

// --- Messages vers l'interface, depuis n'importe quel fil d'exécution
enum {
  WM_SEND = WM_APP + 1,
  WM_DEVICES,
  WM_TRAY,
  WM_COMMAND_FROM_PHONE,
  WM_FILE_READY,
  WM_SYNC_DONE,
  WM_SHOW
};
static HWND gWin;
static void uiSend(const char* name, char* json) {  // prend possession de json
  Buf b = {0};
  bufFmt(&b, "on('%s',", name);
  bufStr(&b, json);
  bufStr(&b, ")");
  free(json);
  if (!PostMessageW(gWin, WM_SEND, 0, (LPARAM)b.s))
    free(b.s);
}
static void uiError(const char* big, const char* small) {
  Buf b = {0};
  bufStr(&b, "{\"big\":");
  bufJson(&b, big);
  bufStr(&b, ",\"small\":");
  bufJson(&b, small);
  bufStr(&b, "}");
  uiSend("error", b.s);
}
#endif
