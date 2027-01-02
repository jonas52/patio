// Teste la partie Windows : messages JSON, sorties WASAPI, fichiers audio et serveur de la télécommande.
// Argument facultatif : un fichier WAV de 440 Hz. Se lance sous Windows ou avec Wine.
#define COBJMACROS
#define INITGUID
#include "../src/remote.h"
#include "../src/engine.h"

#include "../src/windows/audio.h"

static int fails;
static void check(bool ok, const char* text) {
  printf("%s %s\n", ok ? "OK   " : "ECHEC", text);
  fflush(stdout);
  if (!ok)
    fails++;
}
static void checkText(const char* json, const char* key, const char* want) {
  char *s = jsonStr(json, key), t[300];
  snprintf(t, sizeof t, "json %s = %s", key, want);
  check(!strcmp(s, want), t);
  free(s);
}

static void testJson(void) {
  const char* j =
      "{\"c\":\"set\",\"uid\":\"{0.0.1}.{ab}\",\"gain\":0.25,\"on\":true,\"list\":[\"c\",{\"c\":1}],\"vide\":"
      "\"\","
      "\"t\":\"a\\\"b\\\\c \\u00e9 \\ud83d\\ude00\\n\",\"obj\":{\"c\":\"non\"},\"off\":false,\"neg\":-3e1}";
  checkText(j, "c", "set");
  checkText(j, "uid", "{0.0.1}.{ab}");
  checkText(j, "t", "a\"b\\c \xC3\xA9 \xF0\x9F\x98\x80\n");
  checkText(j, "vide", "");
  checkText(j, "absent", "");
  check(
      jsonNum(j, "gain", 0, 1) == .25 && jsonNum(j, "neg", -12, 12) == -12 && jsonNum(j, "absent", 3, 9) == 3,
      "nombres bornés");
  check(jsonBool(j, "on") && !jsonBool(j, "off") && !jsonBool(j, "absent"), "booléens");
  const char* broken[] = {"",
                          "{",
                          "{\"c\"",
                          "{\"c\":",
                          "{\"c\":\"",
                          "{\"c\":\"\\",
                          "{\"c\":\"\\u12",
                          "[[[",
                          "}",
                          "{\"a\":{\"b\":[",
                          "{,,,",
                          "{\"c\":\"\\ud83d\\u\"}"};
  for (size_t i = 0; i < sizeof broken / sizeof *broken; i++) {
    free(jsonStr(broken[i], "c"));
    jsonNum(broken[i], "zz", 0, 1);
  }
  check(true, "messages abîmés ignorés");
  Buf b = {0};
  bufStr(&b, "{\"x\":");
  bufJson(&b, "L'été \"n°1\" \\ \t fin");
  bufStr(&b, "}");
  checkText(b.s, "x", "L'été \"n°1\" \\ \t fin");
  free(b.s);
}

static void testKinds(void) {
  check(!strcmp(deviceKind(L"BTHENUM", 1), "bt") && !strcmp(deviceKind(L"BTHHFENUM", 1), "virtuel") &&
            !strcmp(deviceKind(L"HDAUDIO", 1), "interne") && !strcmp(deviceKind(L"USB", 1), "autre") &&
            !strcmp(deviceKind(L"ROOT", 1), "virtuel") && !strcmp(deviceKind(NULL, 1), "autre"),
        "types de sorties");
  char *a = shortName(strdup("Haut-parleurs (Ma Flip Stereo)"), true),
       *c = shortName(strdup("Casque (X (2) Stereo)"), true),
       *d = shortName(strdup("Haut-parleurs (Realtek)"), false);
  check(!strcmp(a, "Ma Flip") && !strcmp(c, "X (2)") && !strcmp(d, "Haut-parleurs (Realtek)"),
        "noms raccourcis");
}

static void testOutputs(void) {
  if (FAILED(CoCreateInstance(&ClsEnumerator, NULL, CLSCTX_ALL, &IidEnumerator, (void**)&gEnum))) {
    puts("----- pas de service audio, sorties non testées");
    return;
  }
  gEngine = engineNew();
  outsRefresh();
  char* j = outsJson();
  printf("      sorties : %s\n", j);
  free(j);
  if (gOutCount < 2) {
    puts("----- moins de deux sorties, lecture non testée");
    return;
  }
  Deck* k = &gEngine->deck[0];
  int64_t n = SR * 30;
  int16_t* pcm = malloc((size_t)n * 4);
  for (int64_t i = 0; i < n; i++)
    pcm[2 * i] = pcm[2 * i + 1] = (int16_t)(12000 * sin(PI2 * 440 * (double)i / SR));
  pthread_mutex_lock(&gEngine->mu);
  k->pcm = pcm;
  k->frames = n;
  k->mode = D_FILE;
  k->playing = true;
  pthread_mutex_unlock(&gEngine->mu);
  bool ok = true;
  for (int i = 0; i < 2; i++) {
    HRESULT h = outStart(gOuts[i]);
    if (FAILED(h))
      printf("      %s : code %08lx\n", gOuts[i]->name, (unsigned long)h);
    ok = ok && SUCCEEDED(h);
    if (gOuts[i]->sp)
      gOuts[i]->sp->gain = i ? .25f : 1;
  }
  // Les deux sorties de la carte virtuelle de GitHub sont le même appareil, qui n'en ouvre qu'une
  if (!ok && gOuts[0]->sp && IsEqualGUID(&gOuts[0]->container, &gOuts[1]->container)) {
    puts("----- deux sorties d'un même appareil, lecture testée sur une seule");
    Sleep(4000);
    printf("      niveau %.3f, coupures %u\n", gOuts[0]->sp->peak, gOuts[0]->sp->st->cuts);
    check(gOuts[0]->sp->peak > .3 && gOuts[0]->sp->st->cuts == 0, "une sortie joue sans coupure");
    outStop(gOuts[0]);
    return;
  }
  check(ok, "deux sorties ouvertes");
  puts("LECTURE");
  fflush(stdout);
  Sleep(8000);
  unsigned cuts = 0;
  float p0 = gOuts[0]->sp ? gOuts[0]->sp->peak : 0, p1 = gOuts[1]->sp ? gOuts[1]->sp->peak : 0;
  for (int i = 0; i < 2; i++)
    cuts += gOuts[i]->sp ? gOuts[i]->sp->st->cuts : 99;
  printf("      niveaux %.3f et %.3f, coupures %u\n", p0, p1, cuts);
  check(p0 > .3 && fabs(p0 / p1 - 4) < .4, "volumes indépendants");
  check(cuts == 0, "aucune coupure");
  outsRefresh();
  check(gOuts[0]->sp && gOuts[1]->sp, "actualiser la liste ne coupe pas la musique");
  for (int i = 0; i < 2; i++)
    outStop(gOuts[i]);
  check(!gOuts[0]->sp && SUCCEEDED(outStart(gOuts[0])), "arrêt puis relance");
  outStop(gOuts[0]);
}

// --- Baisse de l'original (duck.h), sur un signal fabriqué
typedef struct {
  DuckGain d;
  double phase;
  float out;  // crête après compensation
} Sim;
static void simRun(Sim* s, float level, int seq, double seconds) {
  float x[960], top = 0;
  for (int k = 0; k < (int)(seconds * 100); k++) {
    for (int i = 0; i < 480; i++, s->phase += 2 * M_PI * 440 / SR)
      x[i * 2] = x[i * 2 + 1] = level * (float)sin(s->phase);
    duckStep(&s->d, x, 480, SR, seq);
    for (int i = 0; i < 960; i++)
      top = fmaxf(top, fabsf(x[i]));
  }
  s->out = top;
}
static bool about(float a, float b) {
  return fabsf(a - b) < .05f * b;
}
static void testDuck(void) {
  Sim s = {0};
  simRun(&s, .5f, 0, 1);
  check(about(s.out, .5f), "volume normal : rien ne change");
  simRun(&s, .5f, 1, .1);
  check(about(s.out, .5f), "pas de coup de volume avant que la baisse arrive");
  simRun(&s, .5f * DUCK, 1, 1);
  check(about(s.out, .5f), "app baissée : même volume dans les enceintes");
  simRun(&s, 0, 1, 20);
  simRun(&s, .2f * DUCK, 1, 1);
  check(about(s.out, .2f), "pause puis reprise");
  simRun(&s, .5f, 1, .3);
  check(s.out <= .51f, "app remontée d'un coup : pas de son énorme");
  simRun(&s, .5f * DUCK, 2, .5);
  check(about(s.out, .5f), "rebaissée : compensée à nouveau");
  simRun(&s, .5f, 0, .5);
  check(about(s.out, .5f), "volume rendu à la fin");
  Sim p = {0};  // PC où la capture se fait avant le volume
  simRun(&p, .5f, 0, 1);
  simRun(&p, .5f, 1, 3);
  simRun(&p, .004f, 1, 2);
  check(about(p.out, .004f), "capture avant le volume : aucun ajout");
}

// --- De bout en bout : un autre programme joue une note, Patio la capte et le rend muet
static void playTone(void) {
  outsRefresh();
  char* def = defaultOut();
  Output* o = outById(def);
  if (!o || FAILED(outStart(o)))
    ExitProcess(9);
  o->sp->gain = 1;
  int64_t n = SR * 60;
  int16_t* pcm = malloc((size_t)n * 4);
  for (int64_t i = 0; i < n; i++)
    pcm[i * 2] = pcm[i * 2 + 1] = (int16_t)(12000 * sin(2 * M_PI * 440 * (double)i / SR));
  Deck* k = &gEngine->deck[0];
  pthread_mutex_lock(&gEngine->mu);
  k->pcm = pcm;
  k->frames = n;
  k->mode = D_FILE;
  k->playing = true;
  pthread_mutex_unlock(&gEngine->mu);
  Sleep(50000);
  ExitProcess(0);
}
static HANDLE runSelf(const WCHAR* arg, DWORD* pid) {
  WCHAR exe[MAX_PATH], cmd[MAX_PATH + 20];
  STARTUPINFOW si = {.cb = sizeof si};
  PROCESS_INFORMATION pi = {0};
  GetModuleFileNameW(NULL, exe, MAX_PATH);
  wsprintfW(cmd, L"\"%s\" %s", exe, arg);
  if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
    return NULL;
  CloseHandle(pi.hThread);
  *pid = pi.dwProcessId;
  return pi.hProcess;
}
static HANDLE toneStart(DWORD* pid) {
  HANDLE h = runSelf(L"--note", pid);
  Sleep(4000);
  return h;
}
GUID_(IidMeter, 0xC02216F6, 0x8C67, 0x4B5B, 0x9D, 0x00, 0xD0, 0x08, 0xE7, 0x3E, 0x00, 0x64);
// Certains MinGW ne déclarent pas IAudioMeterInformation en C
typedef struct Meter {
  struct {
    HRESULT(WINAPI* QueryInterface)(struct Meter*, REFIID, void**);
    ULONG(WINAPI* AddRef)(struct Meter*);
    ULONG(WINAPI* Release)(struct Meter*);
    HRESULT(WINAPI* GetPeakValue)(struct Meter*, float*);
  }* lpVtbl;
} Meter;
typedef struct {
  DWORD pid;
  float vol, peak;
} VolumeOf;
static void readVolume(void* ctx, DWORD pid, AudioSessionState state, IAudioSessionControl2* c) {
  VolumeOf* q = ctx;
  ISimpleAudioVolume* v = NULL;
  if (pid == q->pid && SUCCEEDED(IAudioSessionControl2_QueryInterface(c, &IidSimpleVolume, (void**)&v)))
    ISimpleAudioVolume_GetMasterVolume(v, &q->vol);
  RELEASE(v);
  Meter* m = NULL;
  if (pid == q->pid && SUCCEEDED(IAudioSessionControl2_QueryInterface(c, &IidMeter, (void**)&m)))
    m->lpVtbl->GetPeakValue(m, &q->peak);
  RELEASE(m);
}
static float peakOf(DWORD pid) {
  VolumeOf q = {pid, -1, 0};
  eachSession(readVolume, &q);
  return q.peak;
}
static float volumeOf(DWORD pid) {
  VolumeOf q = {pid, -1, 0};
  eachSession(readVolume, &q);
  return q.vol;
}
// Niveau de la note sur la dernière demi-seconde captée, et part de bruit
static double heardTone(Stream* st, double* noise) {
  uint64_t w = st->w;
  int n = SR / 2;
  double a = 0, b = 0;
  for (int i = 0; i < n; i++) {
    double x = st->l[(w - (uint64_t)n + (uint64_t)i) & RMASK], t = 2 * M_PI * 440 * i / SR;
    a += x * sin(t) * 2 / n;
    b += x * cos(t) * 2 / n;
  }
  double tone = hypot(a, b), rest = 0;
  // Une note pure vérifie x[i-1] + x[i+1] = c x[i], quelle que soit sa fréquence : le reste est du bruit
  for (int s = 0; s + 482 <= n; s += 480) {
    double up = 0, down = 1e-30;
#define AT(i) ((double)st->l[(w - (uint64_t)n + (uint64_t)(s + (i))) & RMASK])
    for (int i = 1; i <= 480; i++) {
      up += (AT(i - 1) + AT(i + 1)) * AT(i);
      down += AT(i) * AT(i);
    }
    double c = up / down;
    for (int i = 1; i <= 480; i++) {
      double e = AT(i - 1) + AT(i + 1) - c * AT(i);
      rest += e * e / (2 + c * c);
    }
#undef AT
  }
  *noise = sqrt(rest / n) / fmax(1e-9, tone);
  return tone;
}
// Compare les façons de demander le son, app baissée : pour choisir sur des mesures
static void tryCapture(DWORD pid, bool pcm16, DWORD flags) {
  HRESULT h;
  IAudioClient* c = tapOpen(pid, false, &h);
  IAudioCaptureClient* cap = NULL;
  Stream* st = streamNew(.12, SR);
  WAVEFORMATEXTENSIBLE f = floatFormat(SR, 2);
  WAVEFORMATEX i16 = {WAVE_FORMAT_PCM, 2, SR, SR * 4, 4, 16, 0};
  HANDLE ev = CreateEventW(NULL, FALSE, FALSE, NULL);
  flags |= AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
  if (SUCCEEDED(h))
    h = IAudioClient_Initialize(c, AUDCLNT_SHAREMODE_SHARED, flags, 400000, 0, pcm16 ? &i16 : &f.Format,
                                NULL);
  if (SUCCEEDED(h))
    h = IAudioClient_SetEventHandle(c, ev);
  if (SUCCEEDED(h))
    h = IAudioClient_GetService(c, &IidCaptureClient, (void**)&cap);
  if (SUCCEEDED(h))
    h = IAudioClient_Start(c);
  for (int k = 0; SUCCEEDED(h) && k < 150; k++) {
    Sleep(10);
    UINT32 n = 0;
    BYTE* p = NULL;
    DWORD fl = 0;
    while (SUCCEEDED(IAudioCaptureClient_GetNextPacketSize(cap, &n)) && n &&
           SUCCEEDED(IAudioCaptureClient_GetBuffer(cap, &p, &n, &fl, NULL, NULL))) {
      for (UINT32 i = 0; i < n; i++) {
        float x[2] = {0};
        for (int q = 0; q < 2 && !(fl & AUDCLNT_BUFFERFLAGS_SILENT); q++)
          x[q] = pcm16 ? ((int16_t*)p)[i * 2 + (UINT32)q] / 32768.f : ((float*)p)[i * 2 + (UINT32)q];
        streamPush(st, x, x + 1, 2, 1);
      }
      IAudioCaptureClient_ReleaseBuffer(cap, n);
    }
  }
  double noise, tone = heardTone(st, &noise);
  printf("      essai %-8s conversion %d : code %08lx, niveau %.5f, bruit %.5f\n",
         pcm16 ? "16 bits" : "flottant", !!(flags & CONVERT), (unsigned long)h, tone, noise);
  if (c)
    IAudioClient_Stop(c);
  RELEASE(cap);
  RELEASE(c);
  CloseHandle(ev);
  free(st);
}
// La mesure elle-même : une note propre, puis la même passée en 16 bits à bas volume
static void testNoise(void) {
  Stream* st = streamNew(.12, SR);
  double noise[2];
  for (int k = 0; k < 2; k++) {
    for (int i = 0; i < SR; i++) {
      float x = .366f * (float)sin(2 * M_PI * 440.09 * i / SR);
      if (k)
        x = roundf(x * .003f * 32768) / 32768 / .003f;
      streamPush(st, &x, &x, 1, 1);
    }
    heardTone(st, &noise[k]);
  }
  printf("      bruit mesure : %.5f propre, %.5f en 16 bits\n", noise[0], noise[1]);
  check(noise[0] < .0005 && noise[1] > .005 && noise[1] < .01, "mesure du bruit fiable");
  free(st);
}
static void testCapture(void) {
  static Tap tap;
  DWORD pid = 0;
  char* before = gEnum ? defaultOut() : NULL;
  if (!before) {
    puts("----- aucune sortie audio, capture non testée");
    return;
  }
  GetTempPathW(MAX_PATH, gDuckFile);
  lstrcatW(gDuckFile, L"patio-volumes.txt");
  HANDLE child = toneStart(&pid);
  tap.deck = &gEngine->deck[0];
  tapStart(&tap, pid);
  Sleep(2500);
  if (FAILED(tap.result)) {
    printf("----- capture refusée par ce Windows (%08lx), non testée\n", (unsigned long)tap.result);
    TerminateProcess(child, 0);
    tapClose(&tap);
    return;
  }
  double noise, l0 = heardTone(tap.deck->live, &noise);
  printf("      capte : niveau %.4f, bruit %.4f, volume %.4f\n", l0, noise, volumeOf(pid));
  float played = peakOf(pid);
  printf("      la note sort a %.4f, %llu echantillons captes\n", played,
         (unsigned long long)tap.deck->live->w);
  check(played > .05f, "la note d'essai est bien jouée");
  check(tap.heard && l0 > .05, "musique d'une autre app captée");
  check(duckOn(pid, false), "app baissée");
  tap.duck = 1;
  Sleep(2000);
  double l1 = heardTone(tap.deck->live, &noise);
  printf("      baissee : niveau %.4f, bruit %.5f, volume %.4f\n", l1, noise, volumeOf(pid));
  check(volumeOf(pid) > 0 && volumeOf(pid) < .02, "original presque muet");
  check(fabs(l1 / l0 - 1) < .1, "même niveau dans les enceintes");
  for (int k = 0; k < 4; k++)
    tryCapture(pid, k & 1, k & 2 ? CONVERT : 0);
  check(noise < .006, "son intact malgré la compensation");
  check(!duckOn(pid, false), "aucun réglage répété inutilement");
  check(GetFileAttributesW(gDuckFile) != INVALID_FILE_ATTRIBUTES, "volume noté en cas de plantage");
  duckOff();
  tap.duck = 0;
  Sleep(1500);
  double l2 = heardTone(tap.deck->live, &noise);
  printf("      rendue : niveau %.4f, volume %.4f\n", l2, volumeOf(pid));
  check(volumeOf(pid) > .99f, "volume rendu à l'app");
  check(fabs(l2 / l0 - 1) < .1, "même niveau après");
  check(GetFileAttributesW(gDuckFile) == INVALID_FILE_ATTRIBUTES, "rien ne reste noté");

  // « Tout le son de l'ordinateur » : tout sauf un programme, ici un qui dort
  DWORD other = 0;
  HANDLE sleeper = runSelf(L"--dort", &other);
  strcpy(tap.app, "*");
  tapStart(&tap, other);
  Sleep(2500);
  double l3 = heardTone(tap.deck->live, &noise);
  printf("      tout le son : niveau %.4f, code %08lx\n", l3, (unsigned long)tap.result);
  check(tap.heard && fabs(l3 / l0 - 1) < .1, "tout le son de l'ordinateur capté");
  TerminateProcess(sleeper, 0);

  duckOn(pid, false);
  TerminateProcess(child, 0);
  Sleep(1000);
  duckOff();
  tapClose(&tap);
  child = toneStart(&pid);
  printf("      app fermee puis rouverte : volume %.4f\n", volumeOf(pid));
  check(volumeOf(pid) > .99f, "une app fermée retrouve son volume toute seule");
  TerminateProcess(child, 0);
  char* after = defaultOut();
  check(after && !strcmp(before, after), "sortie de Windows inchangée");
}

// Une seconde et demie de la 440 Hz en mono 44,1 kHz : il faut donc aussi la convertir
static void writeWav(WCHAR* path) {
  enum { RATE = 44100, N = RATE * 3 / 2 };
  static int16_t pcm[N];
  for (int i = 0; i < N; i++)
    pcm[i] = (int16_t)(12000 * sin(2 * M_PI * 440 * i / RATE));
  struct {
    char riff[4];
    uint32_t size;
    char wave[8];
    uint32_t fmtSize;
    uint16_t format, channels;
    uint32_t rate, bytes;
    uint16_t align, bits;
    char data[4];
    uint32_t dataSize;
  } h = {"RIFF", 36 + sizeof pcm, "WAVEfmt ", 16, 1, 1, RATE, RATE * 2, 2, 16, "data", sizeof pcm};
  GetTempPathW(MAX_PATH - 20, path);
  wcscat(path, L"patio-test.wav");
  FILE* f = _wfopen(path, L"wb");
  fwrite(&h, sizeof h, 1, f);
  fwrite(pcm, sizeof pcm, 1, f);
  fclose(f);
}

int wmain(int argc, WCHAR** argv) {
  initSinc();
  if (argc > 1 && !wcscmp(argv[1], L"--dort")) {
    Sleep(60000);
    return 0;
  }
  if (argc > 1 && !wcscmp(argv[1], L"--note")) {
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    CoCreateInstance(&ClsEnumerator, NULL, CLSCTX_ALL, &IidEnumerator, (void**)&gEnum);
    gEngine = engineNew();
    playTone();
  }
  testJson();
  testKinds();
  CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
  // Le lecteur de fichiers de Wine est incomplet : ce test ne vaut que sous un vrai Windows
  if (GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") && argc < 2)
    puts("----- Wine : lecture de fichier non testée");
  else if (!LoadLibraryW(L"mfreadwrite.dll"))
    puts("----- Media Foundation absent, lecture de fichier non testée");
  else {
    WCHAR path[MAX_PATH];
    int64_t n;
    writeWav(path);
    int16_t* p = fileDecode(argc > 1 ? argv[1] : path, &n);
    DeleteFileW(path);
    int top = 0;
    for (int64_t i = 0; p && i < n; i++)
      top = abs(p[i * 2]) > top ? abs(p[i * 2]) : top;
    printf("      %lld échantillons, crête %d\n", (long long)n, top);
    check(p && n > SR, "fichier audio lu");
    free(p);
  }
  check(!fileDecode(L"absent.mp3", &(int64_t){0}), "fichier absent refusé");
  testDuck();
  testNoise();
  testOutputs();
  testCapture();
  puts(fails ? "Des tests ont échoué" : "Tous les tests passent");
  fflush(stdout);
  ExitProcess((UINT)fails);
}
