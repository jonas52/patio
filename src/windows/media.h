// SPDX-License-Identifier: GPL-3.0-only
// Morceau en cours, commandes de lecture et batterie des enceintes.
// Windows centralise les lecteurs (Spotify, Apple Music, navigateurs…) dans une interface WinRT,
// appelée ici directement par sa table de fonctions.
#ifndef MEDIA_H
#define MEDIA_H
#include <cfgmgr32.h>
#include <setupapi.h>

#include "audio.h"

typedef void* HStr;
typedef HRESULT(WINAPI* Call1)(void*, void*);
typedef HRESULT(WINAPI* CallAt)(void*, UINT32, void*);
typedef HRESULT(WINAPI* CallPos)(void*, INT64, void*);
#define SLOT(p, i) ((*(void***)(p))[i])
#define GET(p, i, out) (((Call1)SLOT(p, i))((p), (out)))

// Rang des fonctions dans chaque interface (les six premières sont communes à tout objet WinRT)
enum {
  ASYNC_STATUS = 7,
  ASYNC_RESULT = 8,
  MANAGER_REQUEST = 6,
  MANAGER_CURRENT = 6,
  MANAGER_SESSIONS = 7,
  LIST_AT = 6,
  LIST_SIZE = 7,
  SESSION_APP = 6,
  SESSION_PROPS = 7,
  SESSION_TIMELINE = 8,
  SESSION_INFO = 9,
  SESSION_NEXT = 16,
  SESSION_PREV = 17,
  SESSION_TOGGLE = 20,
  SESSION_SEEK = 24,
  PROPS_TITLE = 6,
  PROPS_ARTIST = 9,
  PROPS_ALBUM = 10,
  PROPS_IMAGE = 15,
  INFO_STATUS = 7,
  TIME_START = 6,
  TIME_END = 7,
  TIME_POSITION = 10,
  TIME_UPDATED = 11,
  IMAGE_OPEN = 6
};
GUID_(IidAsyncInfo, 0x36, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);
GUID_(IidMediaStatics, 0x2050C4EE, 0x11A0, 0x57DE, 0xAE, 0xD7, 0xC9, 0x7C, 0x70, 0x33, 0x82, 0x45);
GUID_(IidStream, 0xC, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);

static struct {
  HRESULT(WINAPI* init)(int);
  HRESULT(WINAPI* factory)(HStr, REFIID, void**);
  HRESULT(WINAPI* create)(const WCHAR*, UINT32, HStr*);
  const WCHAR*(WINAPI* raw)(HStr, UINT32*);
  HRESULT(WINAPI* drop)(HStr);
  HRESULT(WINAPI* stream)(IUnknown*, REFIID, void**);
} rt;

static bool rtLoad(void) {
  HMODULE m = LoadLibraryExW(L"combase.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
  HMODULE s = LoadLibraryExW(L"shcore.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!m || !s)
    return false;
  rt.init = (void*)GetProcAddress(m, "RoInitialize");
  rt.factory = (void*)GetProcAddress(m, "RoGetActivationFactory");
  rt.create = (void*)GetProcAddress(m, "WindowsCreateString");
  rt.raw = (void*)GetProcAddress(m, "WindowsGetStringRawBuffer");
  rt.drop = (void*)GetProcAddress(m, "WindowsDeleteString");
  rt.stream = (void*)GetProcAddress(s, "CreateStreamOverRandomAccessStream");
  return rt.init && rt.factory && rt.create && rt.raw && rt.drop && rt.stream;
}
static char* rtText(void* p, int slot) {
  HStr h = NULL;
  if (FAILED(GET(p, slot, &h)))
    return strdup("");
  char* s = toUtf8(rt.raw(h, NULL));
  rt.drop(h);
  return s;
}
static void* rtWait(void* op) {  // attend la fin d'une opération et renvoie son résultat
  IUnknown *u = op, *info = NULL;
  void* r = NULL;
  int status = 0;
  if (!op)
    return NULL;
  if (SUCCEEDED(IUnknown_QueryInterface(u, &IidAsyncInfo, (void**)&info))) {
    for (int i = 0; i < 600 && SUCCEEDED(GET(info, ASYNC_STATUS, &status)) && status == 0; i++)
      Sleep(5);
    if (status == 1 && FAILED(GET(op, ASYNC_RESULT, &r)))
      r = NULL;
  }
  RELEASE(info);
  RELEASE(u);
  return r;
}
static bool containsText(const char* a, const char* b) {
  size_t n = strlen(b);
  for (; *a; a++)
    if (!_strnicmp(a, b, n))
      return true;
  return false;
}
// La session de lecture de l'app choisie
static void* mediaSession(void* manager, const char* app) {
  void *list = NULL, *s = NULL;
  UINT32 n = 0;
  char want[64];
  if (!strcmp(app, "*")) {
    GET(manager, MANAGER_CURRENT, &s);
    return s;
  }
  snprintf(want, sizeof want, "%s",
           !strcmp(app, "com.apple.Music")      ? "AppleMusic"
           : !strcmp(app, "com.spotify.client") ? "Spotify"
                                                : app);
  char* dot = strrchr(want, '.');
  if (dot)
    *dot = 0;
  if (FAILED(GET(manager, MANAGER_SESSIONS, &list)) || !list)
    return NULL;
  GET(list, LIST_SIZE, &n);
  for (UINT32 i = 0; i < n && !s; i++) {
    void* x = NULL;
    if (FAILED(((CallAt)SLOT(list, LIST_AT))(list, i, &x)) || !x)
      continue;
    char* id = rtText(x, SESSION_APP);
    if (containsText(id, want))
      s = x;
    else
      RELEASE(x);
    free(id);
  }
  RELEASE(list);
  return s;
}
static char* base64(const BYTE* p, size_t n) {
  static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  char *r = malloc((n + 2) / 3 * 4 + 1), *o = r;
  for (size_t i = 0; i < n; i += 3) {
    unsigned v = p[i] << 16 | (i + 1 < n ? p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
    *o++ = A[v >> 18];
    *o++ = A[v >> 12 & 63];
    *o++ = i + 1 < n ? A[v >> 6 & 63] : '=';
    *o++ = i + 2 < n ? A[v & 63] : '=';
  }
  *o = 0;
  return r;
}
static BYTE* mediaImage(void* props, size_t* size) {
  void *ref = NULL, *op = NULL;
  IStream* st = NULL;
  BYTE* r = NULL;
  size_t n = 0, cap = 1 << 16;
  *size = 0;
  if (FAILED(GET(props, PROPS_IMAGE, &ref)) || !ref)
    return NULL;
  GET(ref, IMAGE_OPEN, &op);
  void* ras = rtWait(op);
  if (ras && SUCCEEDED(rt.stream(ras, &IidStream, (void**)&st))) {
    r = malloc(cap);
    ULONG k = 0;
    while (n < 12000000 && SUCCEEDED(IStream_Read(st, r + n, (ULONG)(cap - n), &k)) && k) {
      n += k;
      if (n == cap)
        r = realloc(r, cap *= 2);
    }
  }
  RELEASE(st);
  RELEASE(ras);
  RELEASE(ref);
  bool ok = n > 100 && ((r[0] == 0xFF && r[1] == 0xD8) || (r[0] == 0x89 && r[1] == 'P'));
  if (!ok) {
    free(r);
    return NULL;
  }
  *size = n;
  return r;
}

static CRITICAL_SECTION gMediaLock;
static HANDLE gMediaWake;
static char gMediaApp[64];
static int gMediaCmd;
static double gMediaSeek;
static Remote* gRemote;

static void mediaFollow(const char* app) {
  EnterCriticalSection(&gMediaLock);
  snprintf(gMediaApp, sizeof gMediaApp, "%s", app);
  LeaveCriticalSection(&gMediaLock);
  SetEvent(gMediaWake);
}
static void mediaCommand(int slot, double t) {
  EnterCriticalSection(&gMediaLock);
  gMediaCmd = slot;
  gMediaSeek = t;
  LeaveCriticalSection(&gMediaLock);
  SetEvent(gMediaWake);
}
static DWORD WINAPI mediaThread(void* arg) {
  if (!rtLoad() || FAILED(rt.init(1)))
    return 0;
  HStr name = NULL;
  void *statics = NULL, *manager = NULL, *op = NULL;
  const WCHAR* cls = L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager";
  rt.create(cls, (UINT32)wcslen(cls), &name);
  if (SUCCEEDED(rt.factory(name, &IidMediaStatics, &statics)) &&
      SUCCEEDED(GET(statics, MANAGER_REQUEST, &op)))
    manager = rtWait(op);
  rt.drop(name);
  if (!manager)
    return 0;
  char *last = strdup(""), app[64] = "", followed[64] = "";
  int imageTries = 0;
  for (;;) {
    WaitForSingleObject(gMediaWake, 1000);
    EnterCriticalSection(&gMediaLock);
    strcpy(app, gMediaApp);
    int cmd = gMediaCmd;
    double seek = gMediaSeek;
    gMediaCmd = 0;
    LeaveCriticalSection(&gMediaLock);
    if (strcmp(app, followed)) {
      strcpy(followed, app);
      free(last);
      last = strdup("");
    }
    void* s = *app ? mediaSession(manager, app) : NULL;
    if (!s) {
      if (*last) {
        free(last);
        last = strdup("");
        uiSend("track", strdup("{}"));
      }
      continue;
    }
    if (cmd) {
      void* done = NULL;
      if (cmd == SESSION_SEEK)
        ((CallPos)SLOT(s, SESSION_SEEK))(s, (INT64)(seek * 1e7), &done);
      else
        GET(s, cmd, &done);
      rtWait(done);
      Sleep(250);
    }
    void *props = NULL, *info = NULL, *time = NULL;
    op = NULL;
    GET(s, SESSION_PROPS, &op);
    props = rtWait(op);
    GET(s, SESSION_INFO, &info);
    GET(s, SESSION_TIMELINE, &time);
    int status = 0;
    INT64 start = 0, end = 0, pos = 0, at = 0;
    if (info)
      GET(info, INFO_STATUS, &status);
    if (time) {
      GET(time, TIME_START, &start);
      GET(time, TIME_END, &end);
      GET(time, TIME_POSITION, &pos);
      GET(time, TIME_UPDATED, &at);
    }
    if (props) {
      char *title = rtText(props, PROPS_TITLE), *artist = rtText(props, PROPS_ARTIST),
           *album = rtText(props, PROPS_ALBUM);
      char* dash =
          strstr(artist, " \xE2\x80\x94 ");  // Apple Music écrit « artiste — album » dans un seul champ
      if (dash && !*album) {
        free(album);
        album = strdup(dash + 5);
        *dash = 0;
      }
      bool playing = status == 4;
      double dur = (double)(end - start) / 1e7, p = (double)(pos - start) / 1e7;
      FILETIME ft;
      GetSystemTimeAsFileTime(&ft);
      double age = (double)(((INT64)ft.dwHighDateTime << 32 | ft.dwLowDateTime) - at) / 1e7;
      if (playing && at > 0 && age > 0 && age < 36000)
        p += age;
      p = fmax(0, dur > 0 ? fmin(p, dur) : p);
      Buf key = {0}, b = {0};
      bufFmt(&key, "%.150s|", title);
      bufFmt(&key, "%.150s|", artist);
      bufFmt(&key, "%.150s", album);
      bufStr(&b, "{\"app\":");
      bufJson(&b, app);
      bufStr(&b, ",\"key\":");
      bufJson(&b, key.s);
      bufStr(&b, ",\"title\":");
      bufJson(&b, title);
      bufStr(&b, ",\"artist\":");
      bufJson(&b, artist);
      bufStr(&b, ",\"album\":");
      bufJson(&b, album);
      bufFmt(&b, ",\"dur\":%.2f,\"pos\":%.2f,\"playing\":%s}", dur, p, playing ? "true" : "false");
      uiSend("track", b.s);
      if (strcmp(last, key.s)) {
        free(last);
        last = strdup(key.s);
        imageTries = 6;  // la pochette arrive parfois après le titre
      }
      if (imageTries > 0) {
        size_t n = 0;
        BYTE* img = mediaImage(props, &n);
        imageTries = img ? 0 : imageTries - 1;
        if (img) {
          char* text = base64(img, n);
          Buf a = {0};
          bufStr(&a, "{\"key\":");
          bufJson(&a, key.s);
          bufStr(&a,
                 img[0] == 0x89 ? ",\"url\":\"data:image/png;base64," : ",\"url\":\"data:image/jpeg;base64,");
          bufStr(&a, text);
          bufStr(&a, "\"}");
          free(text);
          remoteSetArt(gRemote, img, n);
          uiSend("art", a.s);
          free(img);
        }
      }
      free(key.s);
      free(title);
      free(artist);
      free(album);
    }
    RELEASE(props);
    RELEASE(info);
    RELEASE(time);
    RELEASE(s);
  }
}

// --- Batterie : propriété publiée par le pilote Bluetooth, rapprochée par identifiant d'appareil
static const DEVPROPKEY KeyBattery = {
    {0x104EA319, 0x6EE2, 0x4701, {0xBD, 0x47, 0x8D, 0xDB, 0xF4, 0x25, 0xBB, 0xE5}}, 2};
static const DEVPROPKEY KeyDevContainer = {
    {0x8C7ED206, 0x3F8A, 0x4827, {0xB3, 0xAB, 0xAE, 0x9E, 0x1F, 0xAE, 0xFC, 0x6C}}, 2};
typedef struct {
  int n;
  struct {
    char* uid;
    GUID box;
    int level;
  } v[MAXOUT];
} Batteries;
static DWORD WINAPI batteryThread(void* arg) {
  Batteries* q = arg;
  HDEVINFO set = SetupDiGetClassDevsW(NULL, NULL, NULL, DIGCF_ALLCLASSES | DIGCF_PRESENT);
  SP_DEVINFO_DATA d = {.cbSize = sizeof d};
  for (DWORD i = 0; set != INVALID_HANDLE_VALUE && SetupDiEnumDeviceInfo(set, i, &d); i++) {
    DEVPROPTYPE type = 0;
    BYTE level = 0;
    GUID box;
    if (!SetupDiGetDevicePropertyW(set, &d, &KeyBattery, &type, &level, 1, NULL, 0) || level > 100 ||
        !SetupDiGetDevicePropertyW(set, &d, &KeyDevContainer, &type, (BYTE*)&box, sizeof box, NULL, 0))
      continue;
    for (int k = 0; k < q->n; k++)
      if (IsEqualGUID(&box, &q->v[k].box))
        q->v[k].level = level;
  }
  if (set != INVALID_HANDLE_VALUE)
    SetupDiDestroyDeviceInfoList(set);
  Buf b = {0};
  bufStr(&b, "{\"levels\":{");
  bool first = true;
  for (int k = 0; k < q->n; k++) {
    if (q->v[k].level >= 0) {
      if (!first)
        bufStr(&b, ",");
      first = false;
      bufJson(&b, q->v[k].uid);
      bufFmt(&b, ":%d", q->v[k].level);
    }
    free(q->v[k].uid);
  }
  bufStr(&b, "}}");
  uiSend("bat", b.s);
  free(q);
  return 0;
}
static void batteryPoll(void) {
  Batteries* q = calloc(1, sizeof *q);
  for (int i = 0; i < gOutCount; i++) {
    static const GUID none = {0};
    if (strcmp(gOuts[i]->kind, "bt") || IsEqualGUID(&gOuts[i]->container, &none))
      continue;
    q->v[q->n].uid = strdup(gOuts[i]->uid);
    q->v[q->n].box = gOuts[i]->container;
    q->v[q->n++].level = -1;
  }
  HANDLE t = q->n ? CreateThread(NULL, 0, batteryThread, q, 0, NULL) : NULL;
  if (t)
    CloseHandle(t);
  else {
    for (int k = 0; k < q->n; k++)
      free(q->v[k].uid);
    free(q);
  }
}
#endif
