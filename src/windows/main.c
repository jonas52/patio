// SPDX-License-Identifier: GPL-3.0-only
// Patio pour Windows 10 (version 2004 ou plus récente) et Windows 11.
// Réseau : rien par défaut, seulement la télécommande quand on l'active (Wi-Fi local, code secret).
#define COBJMACROS
#define INITGUID
#include "../remote.h"
#include "../engine.h"
// (l'ordre compte : winsock2 avant windows.h)
#include <bcrypt.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <iphlpapi.h>
#include <shellapi.h>
#include <shlobj.h>

#include "WebView2.h"
#include "media.h"

enum { DATA_ICON = 1, DATA_MIXER = 10, DATA_REMOTE, DATA_PHONE_ICON, DATA_LOADER };
enum { TIMER_TICK = 1, TIMER_SLOW, TIMER_DEVICES, TIMER_TEST };
enum { MENU_SHOW = 100, MENU_TOGGLE, MENU_NEXT, MENU_PREV, MENU_QUIT };
enum { KEY_UP = 1, KEY_DOWN, KEY_MUTE };

static ICoreWebView2Controller* gController;
static ICoreWebView2* gWeb;
static WCHAR gDir[MAX_PATH], gLocalDir[MAX_PATH];
static Tap gTap;
static bool gReady, gSyncing, gPendingDevices, gKeys, gMute, gTest, gTestState, gTapWarned, gSilentWarned;
static int gMaster = 70, gBatteryIn = 4;
static char *gApps, *gTitle, gRemoteIp[16];
static bool gPlaying, gControls;
static NOTIFYICONDATAW gTray;

// --- Petits outils
static const void* resource(int id, DWORD* size) {
  HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(id), (LPCWSTR)RT_RCDATA);
  if (!r)
    return NULL;
  *size = SizeofResource(NULL, r);
  return LockResource(LoadResource(NULL, r));
}
static char* resourceText(int id) {
  DWORD n = 0;
  const void* p = resource(id, &n);
  char* s = calloc(1, (size_t)n + 1);
  if (p)
    memcpy(s, p, n);
  return s;
}
static char* fileRead(const WCHAR* dir, const WCHAR* name) {
  WCHAR path[MAX_PATH];
  wsprintfW(path, L"%s\\%s", dir, name);
  FILE* f = _wfopen(path, L"rb");
  if (!f)
    return NULL;
  char* s = calloc(1, 400001);
  size_t n = fread(s, 1, 400000, f);
  s[n] = 0;
  fclose(f);
  return s;
}
static void fileWrite(const WCHAR* dir, const WCHAR* name, const void* p, size_t n) {
  WCHAR path[MAX_PATH], temp[MAX_PATH];
  wsprintfW(path, L"%s\\%s", dir, name);
  wsprintfW(temp, L"%s\\%s.tmp", dir, name);
  FILE* f = _wfopen(temp, L"wb");
  if (!f)
    return;
  bool ok = fwrite(p, 1, n, f) == n;
  ok = !fclose(f) && ok;
  if (ok)
    MoveFileExW(temp, path, MOVEFILE_REPLACE_EXISTING);
}
static void sendOuts(void) {
  Buf b = {0};
  char* o = outsJson();
  bufStr(&b, "{\"outs\":");
  bufStr(&b, o);
  bufStr(&b, "}");
  free(o);
  uiSend("outs", b.s);
}
static void sendCommand(const char* what, double v, int i) {
  Buf b = {0};
  bufFmt(&b, "{\"do\":\"%s\",\"v\":%g,\"i\":%d}", what, v, i);
  uiSend("cmd", b.s);
}
static void sendKeys(bool on, const char* why) {
  Buf b = {0};
  bufFmt(&b, "{\"on\":%s", on ? "true" : "false");
  if (why) {
    bufStr(&b, ",\"why\":");
    bufJson(&b, why);
  }
  bufStr(&b, "}");
  uiSend("keys", b.s);
}

// --- Source de la musique
static void setDeck(int mode, int16_t* pcm, int64_t frames) {
  Deck* k = &gEngine->deck[0];
  pthread_mutex_lock(&gEngine->mu);
  int16_t* old = k->pcm;
  k->mode = mode;
  k->pcm = pcm;
  k->frames = frames;
  k->pos = 0;
  k->playing = false;
  k->pg = 0;
  k->live->on = false;
  k->live->rd = (double)k->live->w;
  pthread_mutex_unlock(&gEngine->mu);
  free(old);
}
static bool anySpeaker(void) {
  for (int i = 0; i < gOutCount; i++)
    if (gOuts[i]->sp)
      return true;
  return false;
}
static void duckEnd(void) {
  if (gTap.duck)
    uiSend("duck", "{\"on\":false}");
  duckOff();
  gTap.duck = 0;
}
static void updateSource(void) {
  static int seq, silent;
  if (gEngine->deck[0].mode != D_LIVE) {
    duckEnd();
    return;
  }
  bool all = !strcmp(gTap.app, "*");
  DWORD pid = all ? GetCurrentProcessId() : appPid(gTap.app), playing[64];
  if (gTap.thread && FAILED(gTap.result)) {
    if (!gTapWarned) {
      char t[200];
      snprintf(t, sizeof t,
               "Patio a besoin de Windows 11, ou de Windows 10 version 2004 ou plus récente. (code %08lx)",
               (unsigned long)gTap.result);
      uiError("Je ne peux pas capter cette app", t);
      gTapWarned = true;
    }
    duckEnd();
    tapClose(&gTap);
    gTap.pid = pid;  // on ne réessaie que si l'app redémarre
  }
  if (pid != gTap.pid) {
    duckEnd();
    if (pid)
      tapStart(&gTap, pid);
    else
      tapClose(&gTap);
  }
  bool hears = gTap.thread && gTap.heard && GetTickCount64() - gTap.heard < 2000;
  if (gTest || !anySpeaker() || !gTap.thread) {
    duckEnd();
    silent = 0;
    return;
  }
  if (!gTap.duck)
    duckOff();  // l'app a pu se rouvrir avec le volume baissé la dernière fois
  // On ne touche au volume de l'app qu'une fois sa musique bien reçue
  if ((hears || gTap.duck) && duckOn(gTap.pid, all)) {
    if (!gTap.duck)
      uiSend("duck", "{\"on\":true}");
    gTap.duck = ++seq;
  }
  silent = hears || gTap.duck || !activeSessions(playing, 64) ? 0 : silent + 1;
  if (silent == 6 && !gSilentWarned) {
    gSilentWarned = true;
    uiError("Patio n'entend pas cette app",
            "Une autre app joue peut-être la musique. Choisis-la dans la liste, ou choisis « Tout le son de "
            "l'ordinateur ».");
  }
}
static void setSource(const char* app) {
  duckEnd();
  tapClose(&gTap);
  setDeck(*app ? D_LIVE : D_NONE, NULL, 0);
  snprintf(gTap.app, sizeof gTap.app, "%s", app);
  gTap.deck = &gEngine->deck[0];
  gTapWarned = gSilentWarned = false;
  mediaFollow(app);
  updateSource();
  Buf b = {0};
  bufFmt(&b, "{\"d\":0,\"mode\":\"%s\"}", *app ? "live" : "none");
  uiSend("deck", b.s);
}

// --- Fichiers
typedef struct {
  WCHAR path[1024];
  int16_t* pcm;
  int64_t frames;
} FileJob;
static DWORD WINAPI fileThread(void* arg) {
  FileJob* j = arg;
  CoInitializeEx(NULL, COINIT_MULTITHREADED);
  j->pcm = fileDecode(j->path, &j->frames);
  CoUninitialize();
  PostMessageW(gWin, WM_FILE_READY, 0, (LPARAM)j);
  return 0;
}
static void openFile(void) {
  FileJob* j = calloc(1, sizeof *j);
  OPENFILENAMEW o = {
      .lStructSize = sizeof o,
      .hwndOwner = gWin,
      .lpstrFilter = L"Musique\0*.mp3;*.m4a;*.aac;*.wav;*.flac;*.wma\0Tous les fichiers\0*.*\0",
      .lpstrFile = j->path,
      .nMaxFile = 1024,
      .Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY};
  HANDLE t = GetOpenFileNameW(&o) ? CreateThread(NULL, 0, fileThread, j, 0, NULL) : NULL;
  if (t)
    CloseHandle(t);
  else
    free(j);
}
static void fileReady(FileJob* j) {
  if (!j->pcm || j->frames < SR / 2) {
    free(j->pcm);
    uiError("Je ne peux pas lire ce fichier",
            "Les titres Apple Music protégés se jouent depuis l'app, pas en fichier.");
    free(j);
    return;
  }
  Buf b = {0};
  bufStr(&b, "{\"d\":0,\"mode\":\"file\",\"title\":");
  WCHAR *name = wcsrchr(j->path, L'\\'), *dot = wcsrchr(j->path, L'.');
  if (dot && (!name || dot > name))
    *dot = 0;
  char* t = toUtf8(name ? name + 1 : j->path);
  bufJson(&b, t);
  free(t);
  bufFmt(&b, ",\"dur\":%.3f,\"peaks\":[", (double)j->frames / SR);
  for (int i = 0; i < 300; i++) {
    int top = 0;
    for (int64_t k = j->frames * i / 300; k < j->frames * (i + 1) / 300; k += 7) {
      int v = abs(j->pcm[k * 2]);
      if (v > top)
        top = v;
    }
    bufFmt(&b, i ? ",%.3f" : "%.3f", top / 32768.0);
  }
  bufStr(&b, "]}");
  duckEnd();
  tapClose(&gTap);
  mediaFollow("");
  setDeck(D_FILE, j->pcm, j->frames);
  uiSend("deck", b.s);
  free(j);
}

// --- Synchro automatique
typedef struct {
  int n;
  Speaker* sp[MAXSP];
} SyncJob;
static void syncStep(void* ctx, int i) {
  Buf b = {0};
  bufFmt(&b, "{\"i\":%d}", i);
  uiSend("step", b.s);
}
static void syncError(const char* text) {
  Buf b = {0};
  bufStr(&b, "{\"error\":");
  bufJson(&b, text);
  bufStr(&b, "}");
  uiSend("synced", b.s);
}
static DWORD WINAPI syncThread(void* arg) {
  SyncJob* j = arg;
  HRESULT h;
  CoInitializeEx(NULL, COINIT_MULTITHREADED);
  MicIn* m = micOpen(&h);
  if (FAILED(h))
    syncError(h == E_ACCESSDENIED
                  ? "Autorise le micro dans Paramètres > Confidentialité et sécurité > Microphone, pour les "
                    "applications "
                    "de bureau."
                  : "Je ne trouve pas de micro sur cet ordinateur. Branche-en un, ou règle les décalages à "
                    "la main.");
  else {
    double lag[MAXSP] = {0}, level[MAXSP] = {0};
    int bad = engineSync(gEngine, j->sp, j->n, &m->mic, lag, level, syncStep, NULL);
    Buf b = {0};
    bufFmt(&b, "{\"bad\":%d,\"lag\":[", bad);
    for (int i = 0; i < j->n; i++)
      bufFmt(&b, i ? ",%.3f" : "%.3f", isfinite(lag[i]) ? lag[i] : 0);
    bufStr(&b, "],\"level\":[");
    for (int i = 0; i < j->n; i++)
      bufFmt(&b, i ? ",%.8f" : "%.8f", isfinite(level[i]) ? fmax(1e-6, level[i]) : 1e-6);
    bufStr(&b, "]}");
    uiSend("synced", b.s);
  }
  micClose(m);
  free(j);
  PostMessageW(gWin, WM_SYNC_DONE, 0, 0);
  CoUninitialize();
  return 0;
}
static void startSync(const char* list) {
  if (gSyncing)
    return;
  SyncJob* j = calloc(1, sizeof *j);
  bool missing = false;
  for (const char* p = list ? list + 1 : ""; *p && *p != ']';) {
    if (*p != '"') {
      p++;
      continue;
    }
    char* uid = jsonText(p);
    Output* o = outById(uid);
    if (o && o->sp && j->n < MAXSP)
      j->sp[j->n++] = o->sp;
    else
      missing = true;
    free(uid);
    p = jsonSkip(p);
  }
  if (j->n < 2 || missing) {
    free(j);
    syncError("Une enceinte n'est plus active. Réessaie.");
    return;
  }
  gSyncing = true;
  CloseHandle(CreateThread(NULL, 0, syncThread, j, 0, NULL));
}

// --- Télécommande
typedef struct {
  char what[8];
  double v;
  int i;
} PhoneCommand;
static void phoneCommand(void* ctx, const char* what, double v, int i) {
  PhoneCommand* c = calloc(1, sizeof *c);
  snprintf(c->what, sizeof c->what, "%s", what);
  c->v = v;
  c->i = i;
  if (!PostMessageW(gWin, WM_COMMAND_FROM_PHONE, 0, (LPARAM)c))
    free(c);
}
static bool localAddress(char* out) {  // adresse privée de la carte reliée à la box
  ULONG size = 40000;
  IP_ADAPTER_ADDRESSES* a = malloc(size);
  ULONG e =
      GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_DNS_SERVER, NULL, a, &size);
  if (e == ERROR_BUFFER_OVERFLOW) {
    a = realloc(a, size);
    e = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_DNS_SERVER, NULL, a, &size);
  }
  int best = 0;
  for (IP_ADAPTER_ADDRESSES* i = a; e == NO_ERROR && i; i = i->Next) {
    int rank = i->IfType == IF_TYPE_IEEE80211 ? 2 : i->IfType == IF_TYPE_ETHERNET_CSMACD ? 1 : 0;
    if (i->OperStatus != IfOperStatusUp || !i->FirstGatewayAddress || rank <= best)
      continue;
    for (IP_ADAPTER_UNICAST_ADDRESS* u = i->FirstUnicastAddress; u; u = u->Next) {
      struct sockaddr_in* s = (struct sockaddr_in*)u->Address.lpSockaddr;
      uint32_t ip = ntohl(s->sin_addr.s_addr);
      if (remoteLocal(ip) && (ip >> 16) != 0xA9FE) {
        snprintf(out, 16, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
        best = rank;
      }
    }
  }
  free(a);
  return best > 0;
}
static void remoteReplyUi(bool on, const char* why) {
  Buf b = {0};
  bufFmt(&b, "{\"on\":%s", on ? "true" : "false");
  if (why) {
    bufStr(&b, ",\"why\":");
    bufJson(&b, why);
  }
  if (on)
    bufFmt(&b, ",\"url\":\"http://%s:%d/%s/\"", gRemoteIp, gRemote->port, gRemote->token);
  bufStr(&b, "}");
  uiSend("remote", b.s);
}
static void remoteAction(const char* what) {
  if (!strcmp(what, "stop")) {
    remoteStop(gRemote);
    remoteReplyUi(false, NULL);
    return;
  }
  char* code = fileRead(gDir, L"telecommande.txt");
  bool valid = code && strlen(code) == 32 && strspn(code, "0123456789abcdef") == 32;
  char token[33];
  if (valid && strcmp(what, "new"))
    strcpy(token, code);
  else {
    BYTE r[16];
    if (BCryptGenRandom(NULL, r, sizeof r, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
      free(code);
      return;
    }
    for (int i = 0; i < 16; i++)
      sprintf(token + i * 2, "%02x", r[i]);
    fileWrite(gDir, L"telecommande.txt", token, 32);
  }
  free(code);
  remoteSetToken(gRemote, token);
  if ((!gRemote->run && !localAddress(gRemoteIp)) || !remoteStart(gRemote, gRemoteIp)) {
    remoteReplyUi(false, "Connecte l'ordinateur au même réseau que ton téléphone, puis réessaie.");
    return;
  }
  remoteReplyUi(true, NULL);
}

// --- Touches de volume du clavier
static void keysOn(void) {
  if (gKeys)
    return;
  bool a = RegisterHotKey(gWin, KEY_UP, 0, VK_VOLUME_UP),
       b = RegisterHotKey(gWin, KEY_DOWN, 0, VK_VOLUME_DOWN);
  RegisterHotKey(gWin, KEY_MUTE, 0, VK_VOLUME_MUTE);
  gKeys = a && b;
  if (!gKeys)
    for (int i = KEY_UP; i <= KEY_MUTE; i++)
      UnregisterHotKey(gWin, i);
  sendKeys(gKeys, gKeys ? NULL : "Une autre app les utilise déjà. Règle le volume dans la table.");
}
static void keysOff(void) {
  for (int i = KEY_UP; gKeys && i <= KEY_MUTE; i++)
    UnregisterHotKey(gWin, i);
  gKeys = gMute = false;
  sendKeys(false, NULL);
}

// --- Messages de l'interface
static void onMessage(const char* j) {
  char *c = jsonStr(j, "c"), *uid = jsonStr(j, "uid");
  Output* o = outById(uid);
  Deck* k = &gEngine->deck[0];
  bool on = jsonBool(j, "on");
#define IS(x) (!strcmp(c, x))
  if (IS("ready")) {
    gReady = true;
    char *state = fileRead(gDir, L"reglages.json"), *outs = outsJson();
    free(gApps);
    gApps = appsJson();
    Buf b = {0};
    bufStr(&b, "{\"state\":");
    bufJson(&b, state ? state : "");
    bufStr(&b, ",\"outs\":");
    bufStr(&b, outs);
    bufStr(&b, ",\"apps\":");
    bufStr(&b, gApps);
    bufStr(&b, "}");
    uiSend("init", b.s);
    free(state);
    free(outs);
    if (gTest)
      SetTimer(gWin, TIMER_TEST, 2500, NULL);
  } else if (IS("on")) {
    if (o && !gSyncing) {
      if (on) {
        HRESULT h = outStart(o);
        if (FAILED(h)) {
          char big[300], small[120];
          snprintf(big, sizeof big, "Impossible d'ouvrir « %.200s »", o->name);
          snprintf(small, sizeof small, "Éteins-la, rallume-la, puis réessaie. (code %08lx)",
                   (unsigned long)h);
          uiError(big, small);
        }
      } else
        outStop(o);
      updateSource();
    }
    sendOuts();
  } else if (IS("set")) {
    if (o && o->sp && !gSyncing) {
      o->sp->gain = (float)jsonNum(j, "gain", 0, 1);
      o->sp->delayMs = (float)jsonNum(j, "delay", 0, 1000);
      o->sp->eq[0] = (float)jsonNum(j, "low", -12, 12);
      o->sp->eq[1] = (float)jsonNum(j, "mid", -12, 12);
      o->sp->eq[2] = (float)jsonNum(j, "high", -12, 12);
      o->sp->channel = (int)jsonNum(j, "ch", 0, 3);
    }
  } else if (IS("beep")) {
    if (o && o->sp)
      o->sp->beep = true;
  } else if (IS("sync"))
    startSync(jsonGet(j, "uids"));
  else if (IS("source")) {
    char* app = jsonStr(j, "app");
    setSource(app);
    free(app);
  } else if (IS("open"))
    openFile();
  else if (IS("play")) {
    pthread_mutex_lock(&gEngine->mu);
    k->playing = on && k->mode == D_FILE;
    pthread_mutex_unlock(&gEngine->mu);
  } else if (IS("seek")) {
    pthread_mutex_lock(&gEngine->mu);
    k->pos = fmin(jsonNum(j, "t", 0, 1e6) * SR, (double)k->frames);
    k->pg = 0;
    pthread_mutex_unlock(&gEngine->mu);
  } else if (IS("tempo"))
    k->tempo = (float)jsonNum(j, "v", .5, 2);
  else if (IS("dgain"))
    k->gain = (float)jsonNum(j, "v", 0, 2);
  else if (IS("cross"))
    gEngine->cross = (float)jsonNum(j, "v", -1, 1);
  else if (IS("clicks"))
    gEngine->clicks = on;
  else if (IS("master"))
    gMaster = (int)jsonNum(j, "v", 0, 100);
  else if (IS("keys")) {
    if (on && !gTest)
      keysOn();
    else
      keysOff();
  } else if (IS("media")) {
    char* what = jsonStr(j, "do");
    int slot = !strcmp(what, "next")     ? SESSION_NEXT
               : !strcmp(what, "prev")   ? SESSION_PREV
               : !strcmp(what, "toggle") ? SESSION_TOGGLE
               : !strcmp(what, "seek")   ? SESSION_SEEK
                                         : 0;
    if (slot)
      mediaCommand(slot, jsonNum(j, "t", 0, 86400));
    free(what);
  } else if (IS("remote")) {
    char* what = jsonStr(j, "do");
    remoteAction(what);
    free(what);
  } else if (IS("state")) {
    gTestState = true;
    char *json = jsonStr(j, "json"), *warn = jsonStr(j, "warn");
    remoteSetState(gRemote, json);
    free(json);
    free(gTitle);
    gTitle = jsonStr(j, "title");
    gPlaying = jsonBool(j, "playing");
    gControls = jsonBool(j, "ctl");
    gMaster = (int)jsonNum(j, "master", 0, 100);
    WCHAR *w = toWide(*warn ? warn : *gTitle ? gTitle : "Patio"), old[128];
    lstrcpynW(old, gTray.szTip, 128);
    lstrcpynW(gTray.szTip, w, 128);
    if (gTray.cbSize && lstrcmpW(old, gTray.szTip)) {
      gTray.uFlags = NIF_TIP;
      Shell_NotifyIconW(NIM_MODIFY, &gTray);
    }
    free(w);
    free(warn);
  } else if (IS("save")) {
    char* json = jsonStr(j, "json");
    if (*json && strlen(json) < 200000 && !gTest)
      fileWrite(gDir, L"reglages.json", json, strlen(json));
    free(json);
  }
#undef IS
  free(c);
  free(uid);
}
static void tick(void) {
  if (!gReady || !IsWindowVisible(gWin) || IsIconic(gWin))
    return;
  Deck* d = &gEngine->deck[0];
  pthread_mutex_lock(&gEngine->mu);
  double pos = d->pos / SR;
  bool play = d->playing;
  pthread_mutex_unlock(&gEngine->mu);
  Buf b = {0};
  bufFmt(&b, "{\"p\":[%.3f,0],\"pl\":[%s,false],\"dk\":[%.4f,0],\"m\":%.4f,\"sp\":{", pos,
         play ? "true" : "false", (double)atomic_exchange(&d->peak, 0),
         (double)atomic_exchange(&gEngine->peak, 0));
  bool first = true;
  for (int i = 0; i < gOutCount; i++) {
    if (!gOuts[i]->sp)
      continue;
    if (!first)
      bufStr(&b, ",");
    first = false;
    bufJson(&b, gOuts[i]->uid);
    bufFmt(&b, ":%.4f", (double)atomic_exchange(&gOuts[i]->sp->peak, 0));
  }
  bufStr(&b, "}}");
  uiSend("tick", b.s);
}
static void slow(void) {
  if (!gReady)
    return;
  if (!gSyncing)
    updateSource();
  char* a = appsJson();
  if (!gApps || strcmp(a, gApps)) {
    Buf b = {0};
    bufStr(&b, "{\"apps\":");
    bufStr(&b, a);
    bufStr(&b, "}");
    uiSend("apps", b.s);
  }
  free(gApps);
  gApps = a;
  if (--gBatteryIn <= 0) {
    gBatteryIn = 120;
    batteryPoll();
  }
  char ip[16] = "";
  if (gRemote->run && (!localAddress(ip) || strcmp(ip, gRemoteIp))) {
    remoteStop(gRemote);
    remoteReplyUi(false, "Le réseau a changé : rouvre la télécommande et scanne le nouveau code.");
  }
}

// --- Appareils branchés ou débranchés
static HRESULT WINAPI nQuery(IMMNotificationClient* t, REFIID id, void** out) {
  bool ok = IsEqualIID(id, &IidUnknown) || IsEqualIID(id, &IidNotification);
  *out = ok ? t : NULL;
  return ok ? S_OK : E_NOINTERFACE;
}
static ULONG WINAPI nRef(IMMNotificationClient* t) {
  return 2;
}
static HRESULT WINAPI nState(IMMNotificationClient* t, LPCWSTR id, DWORD s) {
  return PostMessageW(gWin, WM_DEVICES, 0, 0), S_OK;
}
static HRESULT WINAPI nAdd(IMMNotificationClient* t, LPCWSTR id) {
  return PostMessageW(gWin, WM_DEVICES, 0, 0), S_OK;
}
static HRESULT WINAPI nDefault(IMMNotificationClient* t, EDataFlow f, ERole r, LPCWSTR id) {
  return S_OK;
}
static HRESULT WINAPI nProp(IMMNotificationClient* t, LPCWSTR id, const PROPERTYKEY k) {
  return S_OK;
}
static IMMNotificationClientVtbl gNotifyVtbl = {nQuery, nRef, nRef, nState, nAdd, nAdd, nDefault, nProp};
static IMMNotificationClient gNotify = {&gNotifyVtbl};

// --- Fenêtre web
#define HANDLER(Name, Iid, Arg1, Arg2)                                              \
  static HRESULT WINAPI Name##Query(Name* t, REFIID id, void** out) {               \
    bool ok = IsEqualIID(id, &IidUnknown) || IsEqualIID(id, &Iid);                  \
    *out = ok ? t : NULL;                                                           \
    return ok ? S_OK : E_NOINTERFACE;                                               \
  }                                                                                 \
  static ULONG WINAPI Name##Ref(Name* t) {                                          \
    return 2;                                                                       \
  }                                                                                 \
  static HRESULT WINAPI Name##Run(Name* t, Arg1 a, Arg2 b);                         \
  static Name##Vtbl g##Name##Vtbl = {Name##Query, Name##Ref, Name##Ref, Name##Run}; \
  static Name g##Name = {&g##Name##Vtbl};                                           \
  static HRESULT WINAPI Name##Run(Name* t, Arg1 a, Arg2 b)

// Fin de --self-test : la cause d'un échec apparaît dans le journal de GitHub
static void testEnd(UINT code, const char* text) {
  DWORD n;
  HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
  WriteFile(out, text, (DWORD)strlen(text), &n, NULL);
  WriteFile(out, "\n", 1, &n, NULL);
  ExitProcess(code);
}
static void fatal(const WCHAR* text) {
  if (gTest) {
    char line[400];
    char* s = toUtf8(text);
    snprintf(line, sizeof line, "ECHEC %s (erreur Windows %lu)", s, GetLastError());
    testEnd(3, line);
  }
  MessageBoxW(gWin, text, L"Patio", MB_ICONERROR);
  PostQuitMessage(1);
}
HANDLER(ICoreWebView2WebMessageReceivedEventHandler, IID_ICoreWebView2WebMessageReceivedEventHandler,
        ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs*) {
  WCHAR* w = NULL;
  if (SUCCEEDED(ICoreWebView2WebMessageReceivedEventArgs_get_WebMessageAsJson(b, &w))) {
    char* s = toUtf8(w);
    CoTaskMemFree(w);
    onMessage(s);
    free(s);
  }
  return S_OK;
}
HANDLER(ICoreWebView2NavigationStartingEventHandler, IID_ICoreWebView2NavigationStartingEventHandler,
        ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs*) {
  static bool loaded;  // une seule page, la nôtre
  if (loaded)
    ICoreWebView2NavigationStartingEventArgs_put_Cancel(b, TRUE);
  loaded = true;
  return S_OK;
}
HANDLER(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,
        IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, HRESULT, ICoreWebView2Controller*) {
  if (FAILED(a) || !b) {
    fatal(L"L'affichage n'a pas pu démarrer. Redémarre l'ordinateur, puis réessaie.");
    return S_OK;
  }
  gController = b;
  ICoreWebView2Controller_AddRef(b);
  ICoreWebView2Controller_get_CoreWebView2(b, &gWeb);
  ICoreWebView2Settings* s = NULL;
  EventRegistrationToken token;
  if (SUCCEEDED(ICoreWebView2_get_Settings(gWeb, &s))) {
    ICoreWebView2Settings_put_AreDevToolsEnabled(s, FALSE);
    ICoreWebView2Settings_put_AreDefaultContextMenusEnabled(s, FALSE);
    ICoreWebView2Settings_put_IsStatusBarEnabled(s, FALSE);
    ICoreWebView2Settings_put_IsZoomControlEnabled(s, FALSE);
    ICoreWebView2Settings_put_AreHostObjectsAllowed(s, FALSE);
    ICoreWebView2Settings3* s3 = NULL;
    if (SUCCEEDED(ICoreWebView2Settings_QueryInterface(s, &IID_ICoreWebView2Settings3, (void**)&s3)))
      ICoreWebView2Settings3_put_AreBrowserAcceleratorKeysEnabled(s3, FALSE);
    RELEASE(s3);
  }
  RELEASE(s);
  ICoreWebView2_add_WebMessageReceived(gWeb, &gICoreWebView2WebMessageReceivedEventHandler, &token);
  ICoreWebView2_add_NavigationStarting(gWeb, &gICoreWebView2NavigationStartingEventHandler, &token);
  RECT r;
  GetClientRect(gWin, &r);
  ICoreWebView2Controller_put_Bounds(b, r);
  char* html = resourceText(DATA_MIXER);
  WCHAR* w = toWide(html);
  ICoreWebView2_NavigateToString(gWeb, w);
  free(w);
  free(html);
  return S_OK;
}
HANDLER(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,
        IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, HRESULT, ICoreWebView2Environment*) {
  if (FAILED(a) || !b ||
      FAILED(ICoreWebView2Environment_CreateCoreWebView2Controller(
          b, gWin, &gICoreWebView2CreateCoreWebView2ControllerCompletedHandler)))
    fatal(L"L'affichage n'a pas pu démarrer. Redémarre l'ordinateur, puis réessaie.");
  return S_OK;
}
static void webStart(void) {
  typedef HRESULT(WINAPI * Create)(PCWSTR, PCWSTR, void*,
                                   ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);
  DWORD n = 0;
  const void* dll = resource(DATA_LOADER, &n);
  WCHAR path[MAX_PATH], data[MAX_PATH];
  wsprintfW(path, L"%s\\WebView2Loader.dll", gLocalDir);
  wsprintfW(data, L"%s\\WebView2", gLocalDir);
  if (dll)
    fileWrite(gLocalDir, L"WebView2Loader.dll", dll, n);
  // Sans cela, l'interface ralentit quand la fenêtre est cachée et la télécommande avec elle
  SetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS",
                          L"--disable-background-timer-throttling --disable-renderer-backgrounding "
                          L"--disable-backgrounding-occluded-windows");
  SetEnvironmentVariableW(L"WEBVIEW2_DEFAULT_BACKGROUND_COLOR", L"FF141315");
  HMODULE m = LoadLibraryW(path);
  Create create = m ? (Create)(void*)GetProcAddress(m, "CreateCoreWebView2EnvironmentWithOptions") : NULL;
  if (!create ||
      FAILED(create(NULL, data, NULL, &gICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler)))
    fatal(
        L"Il manque WebView2, un composant de Windows. Installe « Microsoft Edge WebView2 Runtime » depuis "
        L"le site de "
        L"Microsoft, puis relance Patio.");
}

// --- Fenêtre et zone de notification
static void showWindow(void) {
  ShowWindow(gWin, IsIconic(gWin) ? SW_RESTORE : SW_SHOW);
  SetForegroundWindow(gWin);
  if (gController)
    ICoreWebView2Controller_put_IsVisible(gController, TRUE);
}
static void trayMenu(void) {
  HMENU m = CreatePopupMenu();
  WCHAR* t = toWide(gTitle && *gTitle ? gTitle : "Aucune musique");
  if (wcslen(t) > 48)
    t[48] = 0;
  UINT ctl = gControls ? MF_ENABLED : MF_GRAYED;
  AppendMenuW(m, MF_GRAYED, 0, t);
  AppendMenuW(m, ctl, MENU_TOGGLE, gPlaying ? L"Pause" : L"Lecture");
  AppendMenuW(m, ctl, MENU_NEXT, L"Morceau suivant");
  AppendMenuW(m, ctl, MENU_PREV, L"Morceau précédent");
  AppendMenuW(m, MF_SEPARATOR, 0, NULL);
  AppendMenuW(m, MF_STRING, MENU_SHOW, L"Afficher la table de mixage");
  AppendMenuW(m, MF_STRING, MENU_QUIT, L"Quitter Patio");
  SetMenuDefaultItem(m, MENU_SHOW, FALSE);
  POINT p;
  GetCursorPos(&p);
  SetForegroundWindow(gWin);
  TrackPopupMenu(m, TPM_RIGHTBUTTON, p.x, p.y, 0, gWin, NULL);
  PostMessageW(gWin, WM_NULL, 0, 0);
  DestroyMenu(m);
  free(t);
}
static void shutdownAll(void) {
  static bool done;
  if (done)
    return;
  done = true;
  for (int i = KEY_UP; i <= KEY_MUTE; i++)
    UnregisterHotKey(gWin, i);
  duckEnd();
  tapClose(&gTap);
  for (int i = 0; i < gOutCount; i++)
    outStop(gOuts[i]);
  remoteStop(gRemote);
  if (gTray.cbSize)
    Shell_NotifyIconW(NIM_DELETE, &gTray);
}
static UINT gTaskbar;
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
  switch (m) {
    case WM_SEND: {
      WCHAR* s = gWeb ? toWide((char*)b) : NULL;
      if (s)
        ICoreWebView2_ExecuteScript(gWeb, s, NULL);
      free(s);
      free((char*)b);
      return 0;
    }
    case WM_DEVICES:
      SetTimer(w, TIMER_DEVICES, 500, NULL);
      return 0;
    case WM_COMMAND_FROM_PHONE: {
      PhoneCommand* c = (PhoneCommand*)b;
      sendCommand(c->what, c->v, c->i);
      free(c);
      return 0;
    }
    case WM_FILE_READY:
      fileReady((FileJob*)b);
      return 0;
    case WM_SYNC_DONE:
      gSyncing = false;
      if (gPendingDevices)
        SetTimer(w, TIMER_DEVICES, 50, NULL);
      return 0;
    case WM_SHOW:
      showWindow();
      return 0;
    case WM_TRAY:
      if (LOWORD(b) == WM_LBUTTONUP)
        showWindow();
      else if (LOWORD(b) == WM_RBUTTONUP)
        trayMenu();
      return 0;
    case WM_TIMER:
      if (a == TIMER_TICK)
        tick();
      else if (a == TIMER_SLOW)
        slow();
      else if (a == TIMER_DEVICES) {
        KillTimer(w, TIMER_DEVICES);
        gPendingDevices = gSyncing;
        if (!gSyncing) {
          outsRefresh();
          gBatteryIn = 5;
          updateSource();
          sendOuts();
        }
      } else if (a == TIMER_TEST) {
        shutdownAll();
        if (gTestState)
          testEnd(0, "OK    interface chargée, état reçu");
        testEnd(2, "ECHEC l'interface s'affiche mais n'envoie pas son état");
      }
      return 0;
    case WM_HOTKEY:
      if (a == KEY_MUTE) {
        gMute = !gMute;
        sendCommand("mute", gMute, -1);
      } else {
        if (gMute) {
          gMute = false;
          sendCommand("mute", 0, -1);
        }
        int v = gMaster + (a == KEY_UP ? 2 : -2);
        gMaster = v < 0 ? 0 : v > 100 ? 100 : v;
        sendCommand("vol", gMaster, -1);
      }
      return 0;
    case WM_COMMAND:
      switch (LOWORD(a)) {
        case MENU_SHOW:
          showWindow();
          break;
        case MENU_TOGGLE:
          sendCommand("toggle", 0, -1);
          break;
        case MENU_NEXT:
          sendCommand("next", 0, -1);
          break;
        case MENU_PREV:
          sendCommand("prev", 0, -1);
          break;
        case MENU_QUIT:
          DestroyWindow(w);
          break;
      }
      return 0;
    case WM_SIZE:
      if (gController) {
        RECT r;
        GetClientRect(w, &r);
        ICoreWebView2Controller_put_Bounds(gController, r);
        ICoreWebView2Controller_put_IsVisible(gController, a != SIZE_MINIMIZED);
      }
      return 0;
    case WM_MOVE:
      if (gController)
        ICoreWebView2Controller_NotifyParentWindowPositionChanged(gController);
      return 0;
    case WM_GETMINMAXINFO: {
      int d = (int)GetDpiForWindow(w);
      ((MINMAXINFO*)b)->ptMinTrackSize = (POINT){MulDiv(900, d, 96), MulDiv(560, d, 96)};
      return 0;
    }
    case WM_DPICHANGED: {
      RECT* r = (RECT*)b;
      SetWindowPos(w, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                   SWP_NOZORDER | SWP_NOACTIVATE);
      return 0;
    }
    case WM_CLOSE:
      DestroyWindow(w);  // la croix quitte vraiment ; réduire la fenêtre garde la musique
      return 0;
    case WM_ENDSESSION:
      if (a)
        shutdownAll();
      return 0;
    case WM_DESTROY:
      shutdownAll();
      PostQuitMessage(0);
      return 0;
  }
  if (m == gTaskbar && m && gTray.cbSize) {  // l'Explorateur a redémarré
    gTray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    Shell_NotifyIconW(NIM_ADD, &gTray);
  }
  return DefWindowProcW(w, m, a, b);
}
static DWORD WINAPI testTimeout(void* arg) {
  Sleep(60000);
  testEnd(1, "ECHEC l'interface n'a pas répondu en une minute");
  return 0;
}
// Identifie ce fichier : une autre version de Patio, restée ouverte, doit laisser la place
static HANDLE buildId(void) {
  IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)GetModuleHandleW(NULL);
  IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)((BYTE*)dos + dos->e_lfanew);
  return (HANDLE)(ULONG_PTR)(nt->FileHeader.TimeDateStamp | 1);
}
static void replaceOther(HWND w) {
  DWORD pid = 0;
  GetWindowThreadProcessId(w, &pid);
  HANDLE h = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pid);
  // La 2.1.0 pouvait laisser le son coupé en partant : on l'arrête net, et routeRecover répare
  bool first = !GetPropW(w, L"Patio.build");
  if (!first)
    PostMessageW(w, WM_COMMAND, MENU_QUIT, 0);
  if (h && WaitForSingleObject(h, first ? 0 : 10000) != WAIT_OBJECT_0) {
    TerminateProcess(h, 0);
    WaitForSingleObject(h, 2000);
  }
  if (h)
    CloseHandle(h);
}
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR args, int show) {
  gTest = args && wcsstr(args, L"--self-test");  // vérifie que l'interface se charge, puis quitte
  if (!gTest) {
    CreateMutexW(NULL, FALSE, L"Patio.instance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
      HWND w = FindWindowW(L"Patio", NULL);
      if (w && GetPropW(w, L"Patio.build") == buildId()) {
        AllowSetForegroundWindow(ASFW_ANY);
        PostMessageW(w, WM_SHOW, 0, 0);
        return 0;
      }
      if (w)
        replaceOther(w);
    }
  } else
    CloseHandle(CreateThread(NULL, 0, testTimeout, NULL, 0, NULL));

  CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
  timeBeginPeriod(1);
  SHGetFolderPathW(NULL, CSIDL_APPDATA | CSIDL_FLAG_CREATE, NULL, 0, gDir);
  SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE, NULL, 0, gLocalDir);
  lstrcatW(gDir, L"\\Patio");
  lstrcatW(gLocalDir, L"\\Patio");
  CreateDirectoryW(gDir, NULL);
  CreateDirectoryW(gLocalDir, NULL);
  wsprintfW(gRouteFile, L"%s\\sortie.txt", gDir);
  wsprintfW(gDuckFile, L"%s\\volumes.txt", gDir);

  HICON icon = LoadIconW(inst, MAKEINTRESOURCEW(DATA_ICON));
  WNDCLASSEXW c = {.cbSize = sizeof c,
                   .lpfnWndProc = proc,
                   .hInstance = inst,
                   .hIcon = icon,
                   .hIconSm = icon,
                   .hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW),
                   .hbrBackground = CreateSolidBrush(RGB(20, 19, 21)),
                   .lpszClassName = L"Patio"};
  RegisterClassExW(&c);
  gTaskbar = RegisterWindowMessageW(L"TaskbarCreated");
  int dpi = (int)GetDpiForSystem(), sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
  int w = MulDiv(1260, dpi, 96), h = MulDiv(890, dpi, 96);
  w = w > sw * 95 / 100 ? sw * 95 / 100 : w;
  h = h > sh * 90 / 100 ? sh * 90 / 100 : h;
  gWin = CreateWindowExW(0, L"Patio", L"Patio", WS_OVERLAPPEDWINDOW, (sw - w) / 2, (sh - h) / 2, w, h, NULL,
                         NULL, inst, NULL);
  SetPropW(gWin, L"Patio.build", buildId());
  BOOL dark = TRUE;
  DwmSetWindowAttribute(gWin, 20, &dark, sizeof dark);

  gEngine = engineNew();
  char* page = resourceText(DATA_REMOTE);
  DWORD n = 0;
  gRemote = remoteNew(page, phoneCommand, NULL);
  free(page);
  gRemote->icon = resource(DATA_PHONE_ICON, &n);
  gRemote->iconLen = n;
  InitializeCriticalSection(&gMediaLock);
  gMediaWake = CreateEventW(NULL, FALSE, FALSE, NULL);
  gTap.deck = &gEngine->deck[0];
  if (SUCCEEDED(CoCreateInstance(&ClsEnumerator, NULL, CLSCTX_ALL, &IidEnumerator, (void**)&gEnum))) {
    if (!gTest) {
      routeRecover();
      duckLoad();
      duckOff();
    }
    outsRefresh();
    IMMDeviceEnumerator_RegisterEndpointNotificationCallback(gEnum, &gNotify);
  } else if (!gTest) {
    fatal(L"Le service audio de Windows ne répond pas.");
    return 1;
  }
  CloseHandle(CreateThread(NULL, 0, mediaThread, NULL, 0, NULL));
  if (!gTest) {
    gTray = (NOTIFYICONDATAW){.cbSize = sizeof gTray,
                              .hWnd = gWin,
                              .uID = 1,
                              .uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP,
                              .uCallbackMessage = WM_TRAY,
                              .hIcon = icon,
                              .szTip = L"Patio"};
    Shell_NotifyIconW(NIM_ADD, &gTray);
  }
  ShowWindow(gWin, SW_SHOW);
  webStart();
  SetTimer(gWin, TIMER_TICK, 50, NULL);
  SetTimer(gWin, TIMER_SLOW, 1000, NULL);
  // Empêche la mise en veille tant que Patio tourne, comme un lecteur de musique
  SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);

  MSG m;
  while (GetMessageW(&m, NULL, 0, 0) > 0) {
    TranslateMessage(&m);
    DispatchMessageW(&m);
  }
  shutdownAll();
  ExitProcess((UINT)m.wParam);
}
