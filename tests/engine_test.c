// Teste le moteur audio avec des horloges décalées, puis avec des enceintes et un micro simulés.
#include "../src/engine.h"
#include <stdio.h>
static int fails;
#define OK(c, ...)                        \
  do {                                    \
    int k = (c);                          \
    printf("%s ", k ? "OK   " : "ECHEC"); \
    printf(__VA_ARGS__);                  \
    puts("");                             \
    if (!k)                               \
      fails++;                            \
  } while (0)
// ---- 1. horloges décalées
static void drift(double d, double srcRate) {
  Stream* s = streamNew(.2, srcRate);
  double w = PI2 * 440 / srcRate, wo = PI2 * 440 / 48000;
  int64_t sent = 0;
  double due = 0;
  int N = 48000 * 120;
  float* out = malloc(N * 4);
  srand(1);
  for (int b = 0; b + 512 <= N; b += 512) {
    while (due <= b) {
      float x[512];
      for (int i = 0; i < 512; i++)
        x[i] = .5 * sin(w * (double)(sent + i));
      streamPush(s, x, x, 1, 512);
      sent += 512;
      due = sent / srcRate * 48000 / d + rand() / (double)RAND_MAX * 48000 * .05;
    }
    float r[512];
    streamPull(s, out + b, r, 512, 48000);
  }
  double k = 2 * cos(wo);
  int bad = 0;
  for (int i = 96000; i < N - 600; i++)
    if (fabs(out[i + 1] + out[i - 1] - k * out[i]) > .001)
      bad++;
  OK(!bad && !s->cuts, "horloge x%.4f, source %.0f Hz, 2 min : %u coupure, %d clic", d, srcRate, s->cuts,
     bad);
  free(out);
  free(s);
}
// ---- 2. égaliseur
static double resp(int band, float db, double f) {
  Speaker* s = speakerNew(48000);
  s->gain = .5;
  s->eq[band] = db;
  double pk = 0;
  int64_t t = 0;
  for (int b = 0; b < 300; b++) {
    float x[512], L[512], R[512];
    for (int i = 0; i < 512; i++)
      x[i] = .1 * sin(PI2 * f * (t + i) / 48000);
    t += 512;
    streamPush(s->st, x, x, 1, 512);
    speakerRender(s, L, R, 512);
    if (b > 150)
      for (int i = 0; i < 512; i++)
        pk = fmax(pk, fabs(L[i]));
  }
  speakerFree(s);
  return 20 * log10(pk / .05);
}
// ---- 3. scène : enceintes virtuelles + micro
typedef struct {
  Speaker* s;
  double lat, vol, ppm;
  float* air;
  _Atomic bool* run;
} Sim;
#define AIR (48000 * 120)
static float* air;
static double T0;
static pthread_mutex_t am = PTHREAD_MUTEX_INITIALIZER;
static _Atomic bool run = true;
static Mic mic;
static void* spk(void* p) {
  Sim* v = p;
  int64_t n = 0;
  double rate = v->s->rate * (1 + v->ppm * 1e-6);
  float L[512], R[512];
  while (run) {
    while (n < (nowSec() - T0) * rate) {
      speakerRender(v->s, L, R, 512);
      pthread_mutex_lock(&am);
      for (int i = 0; i < 512; i++) {
        double t = ((n + i) / rate + v->lat) * 48000;
        int64_t q = t;
        if (q >= 0 && q < AIR)
          air[q] += L[i] * v->vol * (48000 / v->s->rate);
        if (q + (int64_t)(.013 * 48000) < AIR && q >= 0)
          air[q + (int64_t)(.013 * 48000)] += L[i] * v->vol * .5 * (48000 / v->s->rate);
      }
      pthread_mutex_unlock(&am);
      n += 512;
    }
    usleep(3000);
  }
  return 0;
}
static void* micT(void* p) {
  int64_t n = 0;
  while (run) {
    while (n + 512 < (nowSec() - T0 - .03) * 48000 && n + 512 < AIR) {
      float x[512];
      pthread_mutex_lock(&am);
      for (int i = 0; i < 512; i++)
        x[i] = air[n + i] + .002 * (rand() / (double)RAND_MAX - .5);
      pthread_mutex_unlock(&am);
      micPush(&mic, x, 1, 512, T0 + n / 48000.);
      n += 512;
    }
    usleep(3000);
  }
  return 0;
}
static void stepf(void* c, int i) {}
int main(void) {
  initSinc();
  drift(1.001, 48000);
  drift(.999, 48000);
  drift(1.0001, 44100);
  drift(1.0001, 96000);
  double a = resp(0, 9, 50), b = resp(0, 9, 7919), c = resp(1, -9, 1100), d = resp(2, 9, 12000),
         e0 = resp(2, 9, 80);
  OK(fabs(a - 9) < 1 && fabs(b) < .6, "graves +9 : %.1f dB à 50 Hz, %.1f dB à 8 kHz", a, b);
  OK(fabs(c + 9) < .5, "médiums -9 : %.1f dB à 1100 Hz", c);
  OK(fabs(d - 9) < 1 && fabs(e0) < .6, "aigus +9 : %.1f dB à 12 kHz, %.1f dB à 80 Hz", d, e0);
  // volume max + graves a fond : pas de dépassement
  {
    Speaker* s = speakerNew(44100);
    s->gain = 1;
    s->eq[0] = 12;
    s->channel = LEFT;
    float pk = 0, df = 0;
    int64_t t = 0;
    for (int k = 0; k < 400; k++) {
      float x[512], z[512] = {0}, L[512], R[512];
      for (int i = 0; i < 512; i++)
        x[i] = sin(PI2 * 60 * (t + i) / 48000);
      t += 512;
      streamPush(s->st, x, z, 1, 512);
      speakerRender(s, L, R, 470);
      for (int i = 0; i < 470; i++) {
        pk = fmaxf(pk, fabsf(L[i]));
        df = fmaxf(df, fabsf(L[i] - R[i]));
      }
    }
    OK(pk <= 1 && pk > .5 && df < 1e-6, "saturation maîtrisée (crête %.2f) et mode gauche seule", pk);
    speakerFree(s);
  }
  // platines
  Engine* e = engineNew();
  Deck* D = e->deck;
  for (int k = 0; k < 2; k++) {
    int64_t F = 48000 * 20;
    int16_t* p = malloc(F * 4);
    for (int64_t i = 0; i < F; i++)
      p[2 * i] = p[2 * i + 1] = 9000 * sin(PI2 * (k ? 660 : 440) * i / 48000);
    pthread_mutex_lock(&e->mu);
    D[k].pcm = p;
    D[k].frames = F;
    D[k].mode = D_FILE;
    D[k].playing = true;
    pthread_mutex_unlock(&e->mu);
  }
  Speaker* o = speakerNew(48000);
  o->gain = 1;
  engineAdd(e, o);
  float xs[3] = {-1, 1, 0};
  double A[3], B[3];
  for (int k = 0; k < 3; k++) {
    e->cross = xs[k];
    double t = nowSec();
    int64_t n = 0;
    double ca = 0, sa = 0, cb = 0, sb = 0;
    int64_t cn = 0;
    while (nowSec() - t < 1.6) {
      while (n < (nowSec() - t) * 48000) {
        float L[256], R[256];
        speakerRender(o, L, R, 256);
        if (nowSec() - t > .8)
          for (int i = 0; i < 256; i++) {
            double q = (n + i) / 48000.;
            ca += L[i] * cos(PI2 * 440 * q);
            sa += L[i] * sin(PI2 * 440 * q);
            cb += L[i] * cos(PI2 * 660 * q);
            sb += L[i] * sin(PI2 * 660 * q);
            cn++;
          }
        n += 256;
      }
      usleep(2000);
    }
    A[k] = 2 * hypot(ca, sa) / cn;
    B[k] = 2 * hypot(cb, sb) / cn;
  }
  OK(A[0] > .2 && B[0] < .01 && A[1] < .01 && B[1] > .2 && A[2] > .2 && B[2] > .2,
     "crossfader : A seul %.2f/%.2f, B seul %.2f/%.2f, milieu %.2f/%.2f", A[0], B[0], A[1], B[1], A[2], B[2]);
  D[0].tempo = 1.08f;
  usleep(100000);
  double p0 = D[0].pos, t1 = nowSec();
  usleep(1000000);
  OK(fabs((D[0].pos - p0) / ((nowSec() - t1) * 48000) - 1.08) < .02, "tempo +8 %% : x%.3f",
     (D[0].pos - p0) / ((nowSec() - t1) * 48000));
  D[0].playing = false;
  usleep(100000);
  p0 = D[0].pos;
  usleep(200000);
  OK(D[0].pos == p0, "pause");
  D[1].playing = false;
  engineRemove(e, o);
  speakerFree(o);
  // cadence réelle d'une app capturee mal annoncée
  {
    Deck q = {0};
    q.live = streamNew(.12, 48000);
    double t = 1;
    float z[512] = {0};
    for (int i = 0; i < 200; i++) {
      deckPushLive(&q, z, z, 1, 512, t);
      t += 512 / 44100.;
    }
    OK(q.live->rate == 44100, "cadence du son capté retrouvée : %.0f Hz", (double)q.live->rate);
    free(q.live);
  }
  // synchro
  air = calloc(AIR, 4);
  mic.cap = 48000 * 3;
  mic.buf = malloc(mic.cap * 4);
  mic.rate = 48000;
  T0 = nowSec();
  Speaker* S[3];
  Sim v[3] = {{0, .150, .30, 30}, {0, .312, .15, -40}, {0, .205, .60, 10}};
  double rr[3] = {48000, 44100, 48000};
  pthread_t th[4];
  for (int i = 0; i < 3; i++) {
    S[i] = speakerNew(rr[i]);
    S[i]->gain = .3;
    v[i].s = S[i];
    engineAdd(e, S[i]);
    pthread_create(&th[i], 0, spk, &v[i]);
  }
  pthread_create(&th[3], 0, micT, 0);
  double lag[3], lv[3];
  double t = nowSec();
  int r = engineSync(e, S, 3, &mic, lag, lv, stepf, 0);
  double mx = fmax(lag[0], fmax(lag[1], lag[2]));
  OK(r == -1, "synchro de 3 enceintes en %.0f s", nowSec() - t);
  printf("      retards trouvés %.1f / %.1f / %.1f ms (attendu 162 / 0 / 107)\n", mx - lag[0], mx - lag[1],
         mx - lag[2]);
  OK(fabs(mx - lag[0] - 162) < 8 && fabs(mx - lag[1]) < 8 && fabs(mx - lag[2] - 107) < 8, "précision < 8 ms");
  OK(fabs(lv[0] / lv[1] - 2) < .3 && fabs(lv[2] / lv[0] - 2) < .3,
     "volumes perçus : rapports %.2f et %.2f (attendu 2 et 2)", lv[0] / lv[1], lv[2] / lv[0]);
  OK(S[0]->gain == .3f && e->music == 1, "réglages remis en place");
  v[1].vol = 0;
  r = engineSync(e, S, 3, &mic, lag, lv, stepf, 0);
  OK(r == 1, "enceinte muette signalée (numéro %d)", r + 1);
  unsigned cuts = 0;
  for (int i = 0; i < 3; i++)
    cuts += S[i]->st->cuts;
  OK(cuts == 0, "aucune coupure pendant la scène : %u", cuts);
  run = false;
  for (int i = 0; i < 4; i++)
    pthread_join(th[i], 0);
  e->run = false;
  pthread_join(e->th, 0);
  puts(fails ? "Des tests ont échoué" : "Tous les tests passent");
  return fails;
}
