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
    ok = ok && SUCCEEDED(outStart(gOuts[i]));
    if (gOuts[i]->sp)
      gOuts[i]->sp->gain = i ? .25f : 1;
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

  GetTempPathW(MAX_PATH, gRouteFile);
  lstrcatW(gRouteFile, L"patio-sortie.txt");
  outStart(gOuts[0]);
  bool on = routeOn();
  check(on && gCarrier && strcmp(gCarrier, gOuts[0]->uid), "l'original part vers une sortie libre");
  check(GetFileAttributesW(gRouteFile) != INVALID_FILE_ATTRIBUTES, "sortie notée en cas de plantage");
  free(gCarrier);
  free(gOldDefault);
  gCarrier = gOldDefault = NULL;
  routeRecover();
  check(!gCarrier && GetFileAttributesW(gRouteFile) == INVALID_FILE_ATTRIBUTES,
        "son remis après un plantage");
  outStop(gOuts[0]);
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
  testOutputs();
  puts(fails ? "Des tests ont échoué" : "Tous les tests passent");
  fflush(stdout);
  ExitProcess((UINT)fails);
}
