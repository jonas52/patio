// SPDX-License-Identifier: GPL-3.0-only
// Son sous Windows (WASAPI) : sorties, capture d'une app, micro et lecture des fichiers.
#ifndef AUDIO_H
#define AUDIO_H
#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#define __strmif_h__  // inutile ici, et incompatible avec Media Foundation dans certains MinGW
typedef struct _AMMediaType AM_MEDIA_TYPE;  // les MinGW récents la veulent quand même
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmdeviceapi.h>
#include <tlhelp32.h>

#include "common.h"
#include "duck.h"

#define GUID_(name, a, b, c, ...) static const GUID name = {a, b, c, {__VA_ARGS__}}
GUID_(ClsEnumerator, 0xBCDE0395, 0xE52F, 0x467C, 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E);
GUID_(IidEnumerator, 0xA95664D2, 0x9614, 0x4F35, 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6);
GUID_(IidAudioClient, 0x1CB9AD4C, 0xDBFA, 0x4C32, 0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2);
GUID_(IidRenderClient, 0xF294ACFC, 0x3146, 0x4483, 0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2);
GUID_(IidCaptureClient, 0xC8ADBD64, 0xE71E, 0x48A0, 0xA4, 0xDE, 0x18, 0x5C, 0x39, 0x5C, 0xD3, 0x17);
GUID_(IidEndpointVolume, 0x5CDF2C82, 0x841E, 0x4546, 0x97, 0x22, 0x0C, 0xF7, 0x40, 0x78, 0x22, 0x9A);
GUID_(IidSessionManager, 0x77AA99A0, 0x1BD6, 0x484F, 0x8B, 0xC7, 0x2C, 0x65, 0x4C, 0x9A, 0x9B, 0x6F);
GUID_(IidSessionControl2, 0xBFB7FF88, 0x7239, 0x4FC9, 0x8F, 0xA2, 0x07, 0xC9, 0x50, 0xBE, 0x9C, 0x6D);
GUID_(IidSimpleVolume, 0x87CE5498, 0x68D6, 0x44E5, 0x92, 0x15, 0x6D, 0xA4, 0x7E, 0xF8, 0x83, 0xD8);
GUID_(IidCompletion, 0x41D949AB, 0x9862, 0x444A, 0x80, 0xF6, 0xC2, 0x61, 0x33, 0x4D, 0xA5, 0xEB);
GUID_(IidAgile, 0x94EA2B94, 0xE9CC, 0x49E0, 0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90);
GUID_(IidUnknown, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);
GUID_(IidNotification, 0x7991EEC9, 0x7E89, 0x4D85, 0x83, 0x90, 0x6C, 0x70, 0x3C, 0xEC, 0x60, 0xC0);
GUID_(ClsPolicy, 0x870AF99C, 0x171D, 0x4F9E, 0xAF, 0x0D, 0xE6, 0x3D, 0xF4, 0x0C, 0x2B, 0xC9);
GUID_(IidPolicy, 0xF8679F50, 0x850A, 0x41CF, 0x9C, 0x72, 0x43, 0x0F, 0x29, 0x02, 0x90, 0xC8);
GUID_(FmtFloat, 3, 0, 0x10, 0x80, 0, 0, 0xAA, 0, 0x38, 0x9B, 0x71);
static const PROPERTYKEY KeyName = {
    {0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 14};
static const PROPERTYKEY KeyBus = {
    {0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 24};
static const PROPERTYKEY KeyContainer = {
    {0x8C7ED206, 0x3F8A, 0x4827, {0xB3, 0xAB, 0xAE, 0x9E, 0x1F, 0xAE, 0xFC, 0x6C}}, 2};
static const PROPERTYKEY KeyForm = {
    {0x1DA5D803, 0xD492, 0x4EDD, {0x8C, 0x23, 0xE0, 0xC0, 0xFF, 0xEE, 0x7F, 0x0E}}, 0};

#define CONVERT (0x80000000u | 0x08000000u)  // conversion automatique vers le format de l'appareil
#define MAXOUT 48

typedef struct {
  char *uid, *name;
  const char* kind;
  GUID container;
  Speaker* sp;
  HANDLE thread, stop, ready;
  HRESULT result;
  _Atomic bool dead;
  bool seen;
} Output;
static Output* gOuts[MAXOUT];
static int gOutCount;
static Engine* gEngine;
static IMMDeviceEnumerator* gEnum;

static WAVEFORMATEXTENSIBLE floatFormat(DWORD rate, WORD ch) {
  WAVEFORMATEXTENSIBLE f = {0};
  f.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
  f.Format.nChannels = ch;
  f.Format.nSamplesPerSec = rate;
  f.Format.wBitsPerSample = 32;
  f.Format.nBlockAlign = (WORD)(ch * 4);
  f.Format.nAvgBytesPerSec = rate * ch * 4;
  f.Format.cbSize = 22;
  f.Samples.wValidBitsPerSample = 32;
  f.dwChannelMask = ch == 1 ? 4 : 3;
  f.SubFormat = FmtFloat;
  return f;
}
static IMMDevice* deviceById(IMMDeviceEnumerator* e, const char* uid) {
  WCHAR* w = toWide(uid);
  IMMDevice* d = NULL;
  IMMDeviceEnumerator_GetDevice(e, w, &d);
  free(w);
  return d;
}
static char* deviceId(IMMDevice* d) {
  WCHAR* w = NULL;
  if (!d || FAILED(IMMDevice_GetId(d, &w)))
    return NULL;
  char* s = toUtf8(w);
  CoTaskMemFree(w);
  return s;
}
static char* defaultOut(void) {
  IMMDevice* d = NULL;
  IMMDeviceEnumerator_GetDefaultAudioEndpoint(gEnum, eRender, eConsole, &d);
  char* s = deviceId(d);
  RELEASE(d);
  return s;
}
static Output* outById(const char* uid) {
  for (int i = 0; uid && i < gOutCount; i++)
    if (!strcmp(gOuts[i]->uid, uid))
      return gOuts[i];
  return NULL;
}

// --- Sorties
static const char* deviceKind(const WCHAR* bus, int form) {
  if (bus && !_wcsnicmp(bus, L"BTHHFENUM", 9))
    return "virtuel";  // profil téléphone : son dégradé
  if (bus && !_wcsnicmp(bus, L"BTH", 3))
    return "bt";
  if (bus && (!_wcsicmp(bus, L"ROOT") || !_wcsicmp(bus, L"SWD")))
    return "virtuel";
  if (bus && (!_wcsicmp(bus, L"HDAUDIO") || !_wcsicmp(bus, L"INTELAUDIO")) && form == 1)
    return "interne";
  return "autre";
}
// « Haut-parleurs (Ma Flip Stereo) » devient « Ma Flip » pour une enceinte Bluetooth
static char* shortName(char* name, bool bt) {
  char *a = strchr(name, '('), *b = strrchr(name, ')');
  if (bt && a && b && b > a + 1) {
    *b = 0;
    char* s = strdup(a + 1);
    size_t n = strlen(s);
    if (n > 7 && !_stricmp(s + n - 7, " Stereo"))
      s[n - 7] = 0;
    free(name);
    return s;
  }
  return name;
}
static DWORD WINAPI outThread(void* arg) {
  Output* o = arg;
  Speaker* sp = o->sp;
  HANDLE stop = o->stop;
  CoInitializeEx(NULL, COINIT_MULTITHREADED);
  IMMDeviceEnumerator* e = NULL;
  IMMDevice* d = NULL;
  IAudioClient* c = NULL;
  IAudioRenderClient* r = NULL;
  WAVEFORMATEX* mix = NULL;
  UINT32 size = 0;
  HANDLE ev = CreateEventW(NULL, FALSE, FALSE, NULL);
  HRESULT h = CoCreateInstance(&ClsEnumerator, NULL, CLSCTX_ALL, &IidEnumerator, (void**)&e);
  if (SUCCEEDED(h))
    h = (d = deviceById(e, o->uid)) ? S_OK : E_FAIL;
  if (SUCCEEDED(h))
    h = IMMDevice_Activate(d, &IidAudioClient, CLSCTX_ALL, NULL, (void**)&c);
  if (SUCCEEDED(h))
    h = IAudioClient_GetMixFormat(c, &mix);
  if (SUCCEEDED(h)) {
    WAVEFORMATEXTENSIBLE f = floatFormat(mix->nSamplesPerSec, 2);
    sp->rate = (float)mix->nSamplesPerSec;
    CoTaskMemFree(mix);
    h = IAudioClient_Initialize(c, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK | CONVERT,
                                600000, 0, &f.Format, NULL);
  }
  if (SUCCEEDED(h))
    h = IAudioClient_SetEventHandle(c, ev);
  if (SUCCEEDED(h))
    h = IAudioClient_GetBufferSize(c, &size);
  if (SUCCEEDED(h))
    h = IAudioClient_GetService(c, &IidRenderClient, (void**)&r);
  if (SUCCEEDED(h))
    h = IAudioClient_Start(c);
  o->result = h;
  SetEvent(o->ready);

  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
  HANDLE wait[2] = {stop, ev};
  while (SUCCEEDED(h) && WaitForMultipleObjects(2, wait, FALSE, 500) != WAIT_OBJECT_0) {
    UINT32 used = 0;
    BYTE* p = NULL;
    h = IAudioClient_GetCurrentPadding(c, &used);
    UINT32 n = size - used;
    if (n > 4096)
      n = 4096;
    if (FAILED(h) || !n)
      continue;
    h = IAudioRenderClient_GetBuffer(r, n, &p);
    if (FAILED(h))
      break;
    speakerRender(sp, sp->tl, sp->tr, (int)n);
    float* f = (float*)p;
    for (UINT32 i = 0; i < n; i++) {
      f[i * 2] = sp->tl[i];
      f[i * 2 + 1] = sp->tr[i];
    }
    h = IAudioRenderClient_ReleaseBuffer(r, n, 0);
  }
  if (FAILED(h) && SUCCEEDED(o->result)) {  // enceinte débranchée
    o->dead = true;
    PostMessageW(gWin, WM_DEVICES, 0, 0);
  }
  if (c)
    IAudioClient_Stop(c);
  RELEASE(r);
  RELEASE(c);
  RELEASE(d);
  RELEASE(e);
  CloseHandle(ev);
  CoUninitialize();
  return 0;
}
static void outStop(Output* o) {
  if (!o->sp)
    return;
  engineRemove(gEngine, o->sp);
  SetEvent(o->stop);
  if (WaitForSingleObject(o->thread, 4000) == WAIT_OBJECT_0)
    speakerFree(o->sp);
  CloseHandle(o->thread);
  CloseHandle(o->stop);
  CloseHandle(o->ready);
  o->sp = NULL;
  o->dead = false;
}
static HRESULT outStart(Output* o) {
  if (o->sp)
    return S_OK;
  o->sp = speakerNew(48000);
  o->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
  o->ready = CreateEventW(NULL, TRUE, FALSE, NULL);
  o->result = E_PENDING;
  o->dead = false;
  engineAdd(gEngine, o->sp);
  o->thread = CreateThread(NULL, 0, outThread, o, 0, NULL);
  WaitForSingleObject(o->ready, 6000);
  HRESULT h = o->result;
  if (FAILED(h))
    outStop(o);
  return h;
}
static void outsRefresh(void) {
  for (int i = 0; i < gOutCount; i++)
    gOuts[i]->seen = false;
  IMMDeviceCollection* list = NULL;
  UINT n = 0;
  if (FAILED(IMMDeviceEnumerator_EnumAudioEndpoints(gEnum, eRender, DEVICE_STATE_ACTIVE, &list)))
    return;
  IMMDeviceCollection_GetCount(list, &n);
  for (UINT i = 0; i < n; i++) {
    IMMDevice* d = NULL;
    IPropertyStore* ps = NULL;
    IMMDeviceCollection_Item(list, i, &d);
    char* uid = deviceId(d);
    if (!uid) {
      RELEASE(d);
      continue;
    }
    Output* o = outById(uid);
    if (o) {
      o->seen = true;
      free(uid);
      if (o->dead)
        outStop(o);
    } else if (gOutCount < MAXOUT) {
      o = gOuts[gOutCount++] = calloc(1, sizeof *o);
      o->uid = uid;
      o->seen = true;
      PROPVARIANT name = {0}, bus = {0}, form = {0}, box = {0};
      if (SUCCEEDED(IMMDevice_OpenPropertyStore(d, STGM_READ, &ps))) {
        IPropertyStore_GetValue(ps, &KeyName, &name);
        IPropertyStore_GetValue(ps, &KeyBus, &bus);
        IPropertyStore_GetValue(ps, &KeyForm, &form);
        IPropertyStore_GetValue(ps, &KeyContainer, &box);
      }
      if (box.vt == VT_CLSID && box.puuid)
        o->container = *box.puuid;
      o->kind =
          deviceKind(bus.vt == VT_LPWSTR ? bus.pwszVal : NULL, form.vt == VT_UI4 ? (int)form.ulVal : -1);
      o->name =
          shortName(toUtf8(name.vt == VT_LPWSTR ? name.pwszVal : L"Sortie audio"), !strcmp(o->kind, "bt"));
      PropVariantClear(&name);
      PropVariantClear(&bus);
      PropVariantClear(&form);
      PropVariantClear(&box);
      RELEASE(ps);
    } else
      free(uid);
    RELEASE(d);
  }
  RELEASE(list);
  for (int i = 0; i < gOutCount;) {
    Output* o = gOuts[i];
    if (o->seen) {
      i++;
      continue;
    }
    outStop(o);
    free(o->uid);
    free(o->name);
    free(o);
    gOuts[i] = gOuts[--gOutCount];
  }
}
static char* outsJson(void) {
  static const char* ORDER[] = {"bt", "autre", "interne", "virtuel"};
  Buf b = {0};
  bufStr(&b, "[");
  for (int k = 0; k < 4; k++)
    for (int i = 0; i < gOutCount; i++) {
      Output* o = gOuts[i];
      if (strcmp(o->kind, ORDER[k]))
        continue;
      bufStr(&b, b.n > 1 ? ",{\"uid\":" : "{\"uid\":");
      bufJson(&b, o->uid);
      bufStr(&b, ",\"name\":");
      bufJson(&b, o->name);
      bufFmt(&b, ",\"kind\":\"%s\",\"on\":%s}", o->kind, o->sp ? "true" : "false");
    }
  bufStr(&b, "]");
  return b.s;
}

// --- Réparation. La version 2.1.0 changeait la sortie par défaut et la coupait. Si elle s'est arrêtée
// brutalement, son fichier est resté : on remet tout comme avant, une fois.
typedef struct {
  struct PolicyVtbl* lpVtbl;
} Policy;
struct PolicyVtbl {
  HRESULT(WINAPI* QueryInterface)(Policy*, REFIID, void**);
  ULONG(WINAPI* AddRef)(Policy*);
  ULONG(WINAPI* Release)(Policy*);
  void* unused[10];
  HRESULT(WINAPI* SetDefaultEndpoint)(Policy*, const WCHAR*, ERole);
};
static char *gCarrier, *gOldDefault;
static WCHAR gRouteFile[MAX_PATH];

static bool setDefaultOut(const char* uid) {
  Policy* p = NULL;
  WCHAR* w = toWide(uid);
  HRESULT h = CoCreateInstance(&ClsPolicy, NULL, CLSCTX_ALL, &IidPolicy, (void**)&p);
  if (SUCCEEDED(h)) {
    h = p->lpVtbl->SetDefaultEndpoint(p, w, eConsole);
    p->lpVtbl->SetDefaultEndpoint(p, w, eMultimedia);
  }
  RELEASE(p);
  free(w);
  return SUCCEEDED(h);
}
static BOOL setMute(const char* uid, BOOL on) {  // renvoie l'état précédent
  BOOL old = FALSE;
  IMMDevice* d = deviceById(gEnum, uid);
  IAudioEndpointVolume* v = NULL;
  if (d && SUCCEEDED(IMMDevice_Activate(d, &IidEndpointVolume, CLSCTX_ALL, NULL, (void**)&v))) {
    IAudioEndpointVolume_GetMute(v, &old);
    if (old != on)
      IAudioEndpointVolume_SetMute(v, on, NULL);
  }
  RELEASE(v);
  RELEASE(d);
  return old;
}
static void routeOff(void) {
  if (!gCarrier)
    return;
  setMute(gCarrier, FALSE);
  if (gOldDefault && strcmp(gOldDefault, gCarrier)) {
    IMMDevice* d = deviceById(gEnum, gOldDefault);
    DWORD state = 0;
    if (d && SUCCEEDED(IMMDevice_GetState(d, &state)) && state == DEVICE_STATE_ACTIVE)
      setDefaultOut(gOldDefault);
    RELEASE(d);
  }
  free(gCarrier);
  free(gOldDefault);
  gCarrier = gOldDefault = NULL;
  DeleteFileW(gRouteFile);
}
static void routeRecover(void) {
  FILE* f = _wfopen(gRouteFile, L"rb");
  if (!f)
    return;
  char a[512] = "", m[16] = "", b[512] = "";
  if (fgets(a, sizeof a, f) && fgets(m, sizeof m, f)) {
    if (!fgets(b, sizeof b, f))
      b[0] = 0;
    a[strcspn(a, "\r\n")] = b[strcspn(b, "\r\n")] = 0;
    gCarrier = strdup(a);
    gOldDefault = *b ? strdup(b) : NULL;
  }
  fclose(f);
  routeOff();
}
// --- Apps qui jouent du son
typedef struct {
  DWORD pid, parent;
  WCHAR exe[64];
} Proc;
static int procList(Proc** out) {
  HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  PROCESSENTRY32W e = {.dwSize = sizeof e};
  int n = 0, cap = 512;
  Proc* p = malloc((size_t)cap * sizeof *p);
  for (BOOL ok = Process32FirstW(s, &e); ok; ok = Process32NextW(s, &e)) {
    if (n == cap)
      p = realloc(p, (size_t)(cap *= 2) * sizeof *p);
    p[n].pid = e.th32ProcessID;
    p[n].parent = e.th32ParentProcessID;
    lstrcpynW(p[n].exe, e.szExeFile, 64);
    n++;
  }
  CloseHandle(s);
  *out = p;
  return n;
}
static Proc* procFind(Proc* p, int n, DWORD pid) {
  for (int i = 0; i < n; i++)
    if (p[i].pid == pid)
      return &p[i];
  return NULL;
}
static Proc* procRoot(Proc* list, int n, Proc* p) {  // remonte tant que le parent est la même app
  for (int k = 0; k < 16 && p; k++) {
    Proc* q = procFind(list, n, p->parent);
    if (!q || q == p || _wcsicmp(q->exe, p->exe))
      break;
    p = q;
  }
  return p;
}
static bool inTree(Proc* list, int n, DWORD pid, DWORD root) {
  for (int k = 0; k < 16 && pid; k++) {
    if (pid == root)
      return true;
    Proc* p = procFind(list, n, pid);
    if (!p || p->parent == pid)
      break;
    pid = p->parent;
  }
  return false;
}
typedef void (*OnSession)(void* ctx, DWORD pid, AudioSessionState state, IAudioSessionControl2* c);
static void eachSession(OnSession f, void* ctx) {
  IMMDeviceCollection* list = NULL;
  UINT n = 0;
  if (FAILED(IMMDeviceEnumerator_EnumAudioEndpoints(gEnum, eRender, DEVICE_STATE_ACTIVE, &list)))
    return;
  IMMDeviceCollection_GetCount(list, &n);
  for (UINT i = 0; i < n; i++) {
    IMMDevice* d = NULL;
    IAudioSessionManager2* m = NULL;
    IAudioSessionEnumerator* en = NULL;
    int k = 0;
    IMMDeviceCollection_Item(list, i, &d);
    if (d && SUCCEEDED(IMMDevice_Activate(d, &IidSessionManager, CLSCTX_ALL, NULL, (void**)&m)) &&
        SUCCEEDED(IAudioSessionManager2_GetSessionEnumerator(m, &en)))
      IAudioSessionEnumerator_GetCount(en, &k);
    for (int j = 0; j < k; j++) {
      IAudioSessionControl* c = NULL;
      IAudioSessionControl2* c2 = NULL;
      AudioSessionState st = AudioSessionStateInactive;
      DWORD pid = 0;
      if (SUCCEEDED(IAudioSessionEnumerator_GetSession(en, j, &c)) &&
          SUCCEEDED(IAudioSessionControl_GetState(c, &st)) &&
          SUCCEEDED(IAudioSessionControl_QueryInterface(c, &IidSessionControl2, (void**)&c2)) &&
          SUCCEEDED(IAudioSessionControl2_GetProcessId(c2, &pid)) && pid && pid != GetCurrentProcessId())
        f(ctx, pid, st, c2);
      RELEASE(c2);
      RELEASE(c);
    }
    RELEASE(en);
    RELEASE(m);
    RELEASE(d);
  }
  RELEASE(list);
}
typedef struct {
  DWORD* pids;
  int count, max;
} PidList;
static void addActive(void* ctx, DWORD pid, AudioSessionState state, IAudioSessionControl2* c) {
  PidList* l = ctx;
  if (state == AudioSessionStateActive && l->count < l->max)
    l->pids[l->count++] = pid;
}
static int activeSessions(DWORD* pids, int max) {
  PidList l = {pids, 0, max};
  eachSession(addActive, &l);
  return l.count;
}

// --- Volume de l'app captée, voir duck.h
typedef struct {
  char* id;  // la session, telle que Windows la retient d'un démarrage à l'autre
  float vol;
  ISimpleAudioVolume* ref;  // garde la session en vie si l'app se ferme
} Ducked;
typedef struct {
  Proc* procs;
  int n;
  DWORD root;
  bool all, changed;
} DuckJob;
static Ducked gDucked[128];
static int gDuckedCount;
static WCHAR gDuckFile[MAX_PATH];

static void duckSave(void) {  // pour rendre son volume à l'app même si Patio s'arrête brutalement
  if (!gDuckedCount) {
    DeleteFileW(gDuckFile);
    return;
  }
  FILE* f = _wfopen(gDuckFile, L"wb");
  if (!f)
    return;
  for (int i = 0; i < gDuckedCount; i++)
    fprintf(f, "%.5f %s\n", gDucked[i].vol, gDucked[i].id);
  fclose(f);
}
static void duckLoad(void) {
  FILE* f = _wfopen(gDuckFile, L"rb");
  char line[2048];
  while (f && gDuckedCount < 128 && fgets(line, sizeof line, f)) {
    char* id = strchr(line, ' ');
    if (!id)
      continue;
    id[strcspn(id, "\r\n")] = 0;
    float v = (float)atof(line);
    if (v > 0 && v <= 1)
      gDucked[gDuckedCount++] = (Ducked){strdup(id + 1), v, NULL};
  }
  if (f)
    fclose(f);
}
static Ducked* duckFind(const char* id) {
  for (int i = 0; i < gDuckedCount; i++)
    if (!strcmp(gDucked[i].id, id))
      return &gDucked[i];
  return NULL;
}
static char* sessionId(IAudioSessionControl2* c) {
  WCHAR* w = NULL;
  if (FAILED(IAudioSessionControl2_GetSessionIdentifier(c, &w)) || !w)
    return NULL;
  char* s = toUtf8(w);
  CoTaskMemFree(w);
  return s;
}
static void duckOne(void* ctx, DWORD pid, AudioSessionState state, IAudioSessionControl2* c) {
  DuckJob* j = ctx;
  ISimpleAudioVolume* v = NULL;
  float now = 0;
  if (j->all ? inTree(j->procs, j->n, pid, GetCurrentProcessId()) : !inTree(j->procs, j->n, pid, j->root))
    return;
  char* id = sessionId(c);
  if (id && SUCCEEDED(IAudioSessionControl2_QueryInterface(c, &IidSimpleVolume, (void**)&v)) &&
      SUCCEEDED(ISimpleAudioVolume_GetMasterVolume(v, &now)) && now > 0) {
    Ducked* d = duckFind(id);
    if (!(d && now <= d->vol * DUCK * 2) && (d || gDuckedCount < 128)) {
      if (!d) {
        d = &gDucked[gDuckedCount++];
        d->id = strdup(id);
        d->ref = NULL;
      }
      RELEASE(d->ref);
      d->ref = v;
      ISimpleAudioVolume_AddRef(v);
      d->vol = now;
      duckSave();
      j->changed |= SUCCEEDED(ISimpleAudioVolume_SetMasterVolume(v, now * DUCK, NULL));
    }
  }
  RELEASE(v);
  free(id);
}
static void restoreOne(void* ctx, DWORD pid, AudioSessionState state, IAudioSessionControl2* c) {
  bool* done = ctx;
  char* id = sessionId(c);
  Ducked* d = id ? duckFind(id) : NULL;
  ISimpleAudioVolume* v = NULL;
  float now = 1;
  if (d && SUCCEEDED(IAudioSessionControl2_QueryInterface(c, &IidSimpleVolume, (void**)&v)) &&
      SUCCEEDED(ISimpleAudioVolume_GetMasterVolume(v, &now)) &&
      (now > d->vol * DUCK * 2 || SUCCEEDED(ISimpleAudioVolume_SetMasterVolume(v, d->vol, NULL))))
    done[d - gDucked] = true;
  RELEASE(v);
  free(id);
}
// Baisse l'app, et la rebaisse si elle a changé de volume. Renvoie true si quelque chose a bougé.
static bool duckOn(DWORD root, bool all) {
  DuckJob j = {.root = root, .all = all};
  j.n = procList(&j.procs);
  eachSession(duckOne, &j);
  free(j.procs);
  return j.changed;
}
// Rend les volumes. Une app fermée entre-temps retrouvera le sien quand elle rejouera.
static void duckOff(void) {
  bool done[128] = {0};
  int k = 0;
  if (!gDuckedCount)
    return;
  // D'abord par la référence gardée, qui marche encore si l'app vient de se fermer
  for (int i = 0; i < gDuckedCount; i++) {
    Ducked* d = &gDucked[i];
    float now = 1;
    if (d->ref && SUCCEEDED(ISimpleAudioVolume_GetMasterVolume(d->ref, &now)) && now <= d->vol * DUCK * 2)
      ISimpleAudioVolume_SetMasterVolume(d->ref, d->vol, NULL);
    RELEASE(d->ref);
  }
  eachSession(restoreOne, done);
  for (int i = 0; i < gDuckedCount; i++) {
    if (done[i])
      free(gDucked[i].id);
    else
      gDucked[k++] = gDucked[i];
  }
  if (k != gDuckedCount) {
    gDuckedCount = k;
    duckSave();
  }
}
static const WCHAR* appExe(const char* app, WCHAR* buf) {
  if (!strcmp(app, "com.apple.Music"))
    return L"AppleMusic.exe";
  if (!strcmp(app, "com.spotify.client"))
    return L"Spotify.exe";
  MultiByteToWideChar(CP_UTF8, 0, app, -1, buf, 64);
  buf[63] = 0;
  return buf;
}
static DWORD appPid(const char* app) {
  WCHAR buf[64];
  const WCHAR* exe = appExe(app, buf);
  DWORD playing[64], first = 0, found = 0;
  Proc* p;
  int n = procList(&p), k = activeSessions(playing, 64);
  for (int i = 0; i < k && !found; i++) {
    Proc* q = procFind(p, n, playing[i]);
    // Apple Music peut jouer depuis un second programme
    if (q && (!_wcsicmp(q->exe, exe) ||
              (!_wcsicmp(exe, L"AppleMusic.exe") && !_wcsicmp(q->exe, L"AMPLibraryAgent.exe"))))
      found = procRoot(p, n, q)->pid;
  }
  for (int i = 0; i < n && !first; i++)
    if (!_wcsicmp(p[i].exe, exe))
      first = procRoot(p, n, &p[i])->pid;
  free(p);
  return found ? found : first;
}
static char* exeTitle(DWORD pid, const WCHAR* exe) {  // « Google Chrome » plutôt que « chrome.exe »
  HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  WCHAR path[MAX_PATH];
  DWORD len = MAX_PATH, zero;
  char* r = NULL;
  if (h && QueryFullProcessImageNameW(h, 0, path, &len)) {
    DWORD size = GetFileVersionInfoSizeW(path, &zero);
    void* v = size ? malloc(size) : NULL;
    struct {
      WORD lang, page;
    }* tr;
    UINT n;
    WCHAR *name, q[64];
    if (v && GetFileVersionInfoW(path, 0, size, v) &&
        VerQueryValueW(v, L"\\VarFileInfo\\Translation", (void**)&tr, &n) && n >= 4) {
      wsprintfW(q, L"\\StringFileInfo\\%04x%04x\\FileDescription", tr->lang, tr->page);
      if (VerQueryValueW(v, q, (void**)&name, &n) && n > 1)
        r = toUtf8(name);
    }
    free(v);
  }
  if (h)
    CloseHandle(h);
  if (!r) {
    r = toUtf8(exe);
    char* dot = strrchr(r, '.');
    if (dot)
      *dot = 0;
  }
  return r;
}
static char* appsJson(void) {
  DWORD pids[64];
  WCHAR seen[64][64];
  int count = 0, k = activeSessions(pids, 64);
  Proc* p;
  int n = procList(&p);
  Buf b = {0};
  bufStr(&b, "[");
  for (int i = 0; i < k; i++) {
    Proc* q = procFind(p, n, pids[i]);
    bool skip = !q || !_wcsicmp(q->exe, L"AppleMusic.exe") || !_wcsicmp(q->exe, L"AMPLibraryAgent.exe") ||
                !_wcsicmp(q->exe, L"Spotify.exe");
    for (int j = 0; j < count && !skip; j++)
      skip = !_wcsicmp(seen[j], q->exe);
    if (skip)
      continue;
    lstrcpynW(seen[count++], q->exe, 64);
    char *id = toUtf8(q->exe), *name = exeTitle(q->pid, q->exe);
    bufStr(&b, b.n > 1 ? ",{\"id\":" : "{\"id\":");
    bufJson(&b, id);
    bufStr(&b, ",\"name\":");
    bufJson(&b, name);
    bufStr(&b, "}");
    free(id);
    free(name);
  }
  bufStr(&b, "]");
  free(p);
  return b.s;
}

// --- Capture du son d'une app (Windows 10 version 2004 ou plus récent)
typedef struct {
  int type;
  DWORD pid;
  int exclude;
} Activation;
typedef struct {
  IActivateAudioInterfaceCompletionHandler base;
  HANDLE done;
} Completion;
static HRESULT WINAPI cQuery(IActivateAudioInterfaceCompletionHandler* t, REFIID id, void** out) {
  bool ok = IsEqualIID(id, &IidUnknown) || IsEqualIID(id, &IidCompletion) || IsEqualIID(id, &IidAgile);
  *out = ok ? t : NULL;
  return ok ? S_OK : E_NOINTERFACE;
}
static ULONG WINAPI cRef(IActivateAudioInterfaceCompletionHandler* t) {
  return 2;
}
static HRESULT WINAPI cDone(IActivateAudioInterfaceCompletionHandler* t,
                            IActivateAudioInterfaceAsyncOperation* op) {
  SetEvent(((Completion*)t)->done);
  return S_OK;
}
static IActivateAudioInterfaceCompletionHandlerVtbl gCompletionVtbl = {cQuery, cRef, cRef, cDone};

typedef struct {
  char app[64];
  DWORD pid;
  Deck* deck;
  HANDLE thread, stop;
  _Atomic long result;
  _Atomic int duck;         // numéro du dernier changement de volume, 0 si l'app est normale
  _Atomic ULONGLONG heard;  // dernière fois que du son est arrivé
} Tap;
static IAudioClient* tapOpen(DWORD pid, bool exclude, HRESULT* result) {
  typedef HRESULT(WINAPI * Activate)(LPCWSTR, REFIID, PROPVARIANT*, IActivateAudioInterfaceCompletionHandler*,
                                     IActivateAudioInterfaceAsyncOperation**);
  Activate activate =
      (Activate)(void*)GetProcAddress(LoadLibraryW(L"mmdevapi.dll"), "ActivateAudioInterfaceAsync");
  Activation a = {1, pid, exclude ? 1 : 0};
  PROPVARIANT v = {.vt = VT_BLOB, .blob = {sizeof a, (BYTE*)&a}};
  // Alloué et jamais libéré : Windows peut encore y toucher après un délai dépassé
  Completion* c = calloc(1, sizeof *c);
  c->base.lpVtbl = &gCompletionVtbl;
  c->done = CreateEventW(NULL, TRUE, FALSE, NULL);
  IActivateAudioInterfaceAsyncOperation* op = NULL;
  IUnknown* u = NULL;
  HRESULT h = activate ? activate(L"VAD\\Process_Loopback", &IidAudioClient, &v, &c->base, &op) : E_NOTIMPL,
          r = E_FAIL;
  if (SUCCEEDED(h) && WaitForSingleObject(c->done, 5000) == WAIT_OBJECT_0) {
    h = IActivateAudioInterfaceAsyncOperation_GetActivateResult(op, &r, &u);
    if (SUCCEEDED(h))
      h = r;
  } else if (SUCCEEDED(h))
    h = E_FAIL;
  RELEASE(op);
  *result = h;
  return (IAudioClient*)u;
}
static DWORD WINAPI tapThread(void* arg) {
  Tap* t = arg;
  CoInitializeEx(NULL, COINIT_MULTITHREADED);
  HRESULT h;
  bool all = !strcmp(t->app, "*");
  HANDLE ev = CreateEventW(NULL, FALSE, FALSE, NULL);
  IAudioClient* c = NULL;
  IAudioCaptureClient* cap = NULL;
  WAVEFORMATEXTENSIBLE f = floatFormat(SR, 2);
  // D'abord sans conversion : avec elle, Windows passe par du 16 bits, et le son compensé souffle
  for (int k = 0; k < 2; k++) {
    c = tapOpen(t->pid, all, &h);
    if (SUCCEEDED(h))
      h = IAudioClient_Initialize(
          c, AUDCLNT_SHAREMODE_SHARED,
          AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK | (k ? CONVERT : 0), 400000, 0,
          &f.Format, NULL);
    if (SUCCEEDED(h) || k)
      break;
    RELEASE(c);
    c = NULL;
  }
  if (SUCCEEDED(h))
    h = IAudioClient_SetEventHandle(c, ev);
  if (SUCCEEDED(h))
    h = IAudioClient_GetService(c, &IidCaptureClient, (void**)&cap);
  if (SUCCEEDED(h))
    h = IAudioClient_Start(c);
  t->result = h;
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
  static const float zero[2] = {0};
  float x[1024];
  DuckGain gain = {0};
  HANDLE wait[2] = {t->stop, ev};
  while (SUCCEEDED(h) && WaitForMultipleObjects(2, wait, FALSE, 200) != WAIT_OBJECT_0) {
    UINT32 n = 0;
    while (SUCCEEDED(h = IAudioCaptureClient_GetNextPacketSize(cap, &n)) && n) {
      BYTE* p = NULL;
      DWORD flags = 0;
      h = IAudioCaptureClient_GetBuffer(cap, &p, &n, &flags, NULL, NULL);
      if (FAILED(h))
        break;
      if (n < RING / 2) {
        bool quiet = flags & AUDCLNT_BUFFERFLAGS_SILENT;
        if (quiet)
          streamPush(t->deck->live, zero, zero, 0, (int)n);
        for (UINT32 i = 0; i < n && !quiet; i += 512) {
          int k = (int)(n - i < 512 ? n - i : 512);
          memcpy(x, p + i * 8, (size_t)k * 8);
          duckStep(&gain, x, k, SR, t->duck);
          streamPush(t->deck->live, x, x + 1, 2, k);
          if (gain.loud > 0.0005f && fabsf(x[0]) + fabsf(x[k]) > 1e-5f)
            t->heard = GetTickCount64();
        }
      }
      h = IAudioCaptureClient_ReleaseBuffer(cap, n);
    }
  }
  if (c && SUCCEEDED(t->result))
    IAudioClient_Stop(c);
  if (FAILED(h))
    t->result = h;
  RELEASE(cap);
  RELEASE(c);
  CloseHandle(ev);
  CoUninitialize();
  return 0;
}
static void tapClose(Tap* t) {
  if (!t->thread)
    return;
  SetEvent(t->stop);
  WaitForSingleObject(t->thread, 7000);
  CloseHandle(t->thread);
  CloseHandle(t->stop);
  t->thread = NULL;
  t->pid = 0;
}
static void tapStart(Tap* t, DWORD pid) {
  tapClose(t);
  t->pid = pid;
  t->result = S_OK;
  t->duck = 0;
  t->heard = 0;
  t->deck->live->rate = SR;
  t->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
  t->thread = CreateThread(NULL, 0, tapThread, t, 0, NULL);
}

// --- Micro, ouvert seulement pendant la synchro
typedef struct {
  Mic mic;
  char* uid;
  HANDLE thread, stop, ready;
  HRESULT result;
} MicIn;
static DWORD WINAPI micThread(void* arg) {
  MicIn* m = arg;
  CoInitializeEx(NULL, COINIT_MULTITHREADED);
  IMMDeviceEnumerator* e = NULL;
  IMMDevice* d = NULL;
  IAudioClient* c = NULL;
  IAudioCaptureClient* cap = NULL;
  WAVEFORMATEXTENSIBLE f = floatFormat(SR, 1);
  HRESULT h = CoCreateInstance(&ClsEnumerator, NULL, CLSCTX_ALL, &IidEnumerator, (void**)&e);
  if (SUCCEEDED(h))
    h = (d = deviceById(e, m->uid)) ? S_OK : E_FAIL;
  if (SUCCEEDED(h))
    h = IMMDevice_Activate(d, &IidAudioClient, CLSCTX_ALL, NULL, (void**)&c);
  if (SUCCEEDED(h))
    h = IAudioClient_Initialize(c, AUDCLNT_SHAREMODE_SHARED, CONVERT, 2000000, 0, &f.Format, NULL);
  if (SUCCEEDED(h))
    h = IAudioClient_GetService(c, &IidCaptureClient, (void**)&cap);
  if (SUCCEEDED(h))
    h = IAudioClient_Start(c);
  m->result = h;
  SetEvent(m->ready);
  while (SUCCEEDED(h) && WaitForSingleObject(m->stop, 8) != WAIT_OBJECT_0) {
    UINT32 n = 0;
    while (SUCCEEDED(h = IAudioCaptureClient_GetNextPacketSize(cap, &n)) && n) {
      BYTE* p = NULL;
      DWORD flags = 0;
      UINT64 at = 0;
      h = IAudioCaptureClient_GetBuffer(cap, &p, &n, &flags, NULL, &at);
      if (FAILED(h))
        break;
      double t = (flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) || !at ? nowSec() - (double)n / SR
                                                                      : (double)at * 1e-7;
      micPush(&m->mic, (float*)p, 1, (int)n, t);
      h = IAudioCaptureClient_ReleaseBuffer(cap, n);
    }
  }
  if (c)
    IAudioClient_Stop(c);
  RELEASE(cap);
  RELEASE(c);
  RELEASE(d);
  RELEASE(e);
  CoUninitialize();
  return 0;
}
// Le micro du PC, jamais celui d'une enceinte Bluetooth : il dégraderait le son
static char* micFind(void) {
  IMMDeviceCollection* list = NULL;
  UINT n = 0;
  char *best = NULL, *def = NULL;
  int rank = 0;
  IMMDevice* dd = NULL;
  IMMDeviceEnumerator_GetDefaultAudioEndpoint(gEnum, eCapture, eConsole, &dd);
  def = deviceId(dd);
  RELEASE(dd);
  if (FAILED(IMMDeviceEnumerator_EnumAudioEndpoints(gEnum, eCapture, DEVICE_STATE_ACTIVE, &list))) {
    free(def);
    return NULL;
  }
  IMMDeviceCollection_GetCount(list, &n);
  for (UINT i = 0; i < n; i++) {
    IMMDevice* d = NULL;
    IPropertyStore* ps = NULL;
    PROPVARIANT bus = {0}, form = {0};
    IMMDeviceCollection_Item(list, i, &d);
    char* uid = deviceId(d);
    if (d && SUCCEEDED(IMMDevice_OpenPropertyStore(d, STGM_READ, &ps))) {
      IPropertyStore_GetValue(ps, &KeyBus, &bus);
      IPropertyStore_GetValue(ps, &KeyForm, &form);
    }
    const WCHAR* b = bus.vt == VT_LPWSTR ? bus.pwszVal : L"";
    bool mic = form.vt != VT_UI4 || form.ulVal == 4;  // 4 : microphone
    bool isDef = uid && def && !strcmp(uid, def);
    int r = !_wcsnicmp(b, L"BTH", 3)                        ? 0
            : !_wcsicmp(b, L"ROOT") || !_wcsicmp(b, L"SWD") ? 1
            : mic && isDef                                  ? 5
            : mic                                           ? 4
            : isDef                                         ? 3
                                                            : 2;
    if (uid && r > rank) {
      free(best);
      best = strdup(uid);
      rank = r;
    }
    free(uid);
    PropVariantClear(&bus);
    PropVariantClear(&form);
    RELEASE(ps);
    RELEASE(d);
  }
  RELEASE(list);
  free(def);
  return best;
}
static MicIn* micOpen(HRESULT* result) {
  MicIn* m = calloc(1, sizeof *m);
  m->uid = micFind();
  m->mic.rate = SR;
  m->mic.cap = SR * 3;
  m->mic.buf = calloc((size_t)m->mic.cap, sizeof(float));
  m->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
  m->ready = CreateEventW(NULL, TRUE, FALSE, NULL);
  m->result = m->uid ? E_PENDING : HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
  if (m->uid) {
    m->thread = CreateThread(NULL, 0, micThread, m, 0, NULL);
    WaitForSingleObject(m->ready, 5000);
  }
  *result = m->result;
  return m;
}
static void micClose(MicIn* m) {
  SetEvent(m->stop);
  if (m->thread && WaitForSingleObject(m->thread, 4000) != WAIT_OBJECT_0)
    return;
  if (m->thread)
    CloseHandle(m->thread);
  CloseHandle(m->stop);
  CloseHandle(m->ready);
  free(m->mic.buf);
  free(m->uid);
  free(m);
}

// --- Fichiers audio : tout ce que Windows sait lire (MP3, M4A, WAV, FLAC…)
// Chargé à la demande : les éditions « N » de Windows n'ont pas Media Foundation.
static int16_t* fileDecode(const WCHAR* path, int64_t* frames) {
  HMODULE plat = LoadLibraryExW(L"mfplat.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
  HMODULE rw = LoadLibraryExW(L"mfreadwrite.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
  HRESULT(WINAPI * startup)(ULONG, DWORD) = plat ? (void*)GetProcAddress(plat, "MFStartup") : NULL;
  HRESULT(WINAPI * shutdown)(void) = plat ? (void*)GetProcAddress(plat, "MFShutdown") : NULL;
  HRESULT(WINAPI * createType)(IMFMediaType**) =
      plat ? (void*)GetProcAddress(plat, "MFCreateMediaType") : NULL;
  HRESULT(WINAPI * createReader)(LPCWSTR, IMFAttributes*, IMFSourceReader**) =
      rw ? (void*)GetProcAddress(rw, "MFCreateSourceReaderFromURL") : NULL;
  IMFSourceReader* r = NULL;
  IMFMediaType* t = NULL;
  int16_t* pcm = NULL;
  int64_t n = 0, cap = SR * 60, max = (int64_t)SR * 3600;  // une heure au plus
  *frames = 0;
  if (!startup || !shutdown || !createType || !createReader || FAILED(startup(MF_VERSION, MFSTARTUP_LITE)))
    return NULL;
  HRESULT h = createReader(path, NULL, &r);
  if (SUCCEEDED(h))
    h = createType(&t);
  if (SUCCEEDED(h)) {
    IMFMediaType_SetGUID(t, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio);
    IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, &MFAudioFormat_PCM);
    IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_NUM_CHANNELS, 2);
    IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_SAMPLES_PER_SECOND, SR);
    IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
    IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, SR * 4);
    IMFSourceReader_SetStreamSelection(r, (DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    IMFSourceReader_SetStreamSelection(r, (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);
    h = IMFSourceReader_SetCurrentMediaType(r, (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, NULL, t);
  }
  if (SUCCEEDED(h))
    pcm = malloc((size_t)cap * 4);
  while (pcm && n < max) {
    DWORD flags = 0;
    IMFSample* s = NULL;
    if (FAILED(IMFSourceReader_ReadSample(r, (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, NULL, &flags,
                                          NULL, &s)) ||
        (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR))) {
      RELEASE(s);
      break;
    }
    IMFMediaBuffer* b = NULL;
    BYTE* p = NULL;
    DWORD len = 0;
    if (s && SUCCEEDED(IMFSample_ConvertToContiguousBuffer(s, &b)) &&
        SUCCEEDED(IMFMediaBuffer_Lock(b, &p, NULL, &len))) {
      int64_t k = len / 4;
      while (n + k > cap)
        cap *= 2;
      int16_t* q = realloc(pcm, (size_t)cap * 4);
      if (q) {
        pcm = q;
        memcpy(pcm + n * 2, p, (size_t)k * 4);
        n += k;
      }
      IMFMediaBuffer_Unlock(b);
      if (!q) {  // plus assez de mémoire : on garde le début
        RELEASE(b);
        RELEASE(s);
        break;
      }
    }
    RELEASE(b);
    RELEASE(s);
  }
  RELEASE(t);
  RELEASE(r);
  shutdown();
  *frames = n;
  return pcm;
}
#endif
