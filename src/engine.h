// SPDX-License-Identifier: GPL-3.0-only
// Moteur audio de Patio, commun à macOS et Windows.
#ifndef ENGINE_H
#define ENGINE_H
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef _WIN32
#include <windows.h>
#endif

#define SR 48000
#define RING (1u << 17)
#define RMASK (RING - 1)
#define TAPS 16
#define PHASES 256
#define MAXSP 16
#define PI2 6.283185307179586

typedef _Atomic float AF;
static float gSinc[(PHASES + 1) * TAPS];

static double nowSec(void) {
#if defined(__APPLE__)
  return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) * 1e-9;  // même horloge que Core Audio
#elif defined(_WIN32)
  LARGE_INTEGER t, f;  // même horloge que WASAPI
  QueryPerformanceCounter(&t);
  QueryPerformanceFrequency(&f);
  return (double)t.QuadPart / (double)f.QuadPart;
#else
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec * 1e-9;
#endif
}
static void initSinc(void) {
  for (int p = 0; p <= PHASES; p++) {
    double s = 0;
    for (int k = 0; k < TAPS; k++) {
      double x = k - (TAPS / 2 - 1) - (double)p / PHASES;
      double w = fabs(x) < TAPS / 2 ? .5 + .5 * cos(PI2 * x / TAPS) : 0;
      double v = (fabs(x) < 1e-9 ? 1 : sin(M_PI * x) / (M_PI * x)) * w;
      gSinc[p * TAPS + k] = (float)v;
      s += v;
    }
    for (int k = 0; k < TAPS; k++)
      gSinc[p * TAPS + k] /= (float)s;
  }
}

// --- Flux : tampon entre deux horloges, qui rattrape l'écart en douceur
typedef struct {
  float l[RING], r[RING];
  _Atomic uint64_t w;
  double rd, avg, target;
  AF rate;
  bool on;
  float g;
  _Atomic unsigned cuts;
} Stream;

static Stream* streamNew(double target, float rate) {
  Stream* s = calloc(1, sizeof *s);
  s->target = target;
  s->rate = rate;
  return s;
}
static void streamPush(Stream* s, const float* l, const float* r, int stride, int n) {
  uint64_t w = atomic_load_explicit(&s->w, memory_order_relaxed);
  for (int i = 0; i < n; i++) {
    s->l[(w + i) & RMASK] = l[i * stride];
    s->r[(w + i) & RMASK] = r[i * stride];
  }
  atomic_store_explicit(&s->w, w + n, memory_order_release);
}
static void streamPull(Stream* s, float* L, float* R, int n, double outRate) {
  double w = (double)atomic_load_explicit(&s->w, memory_order_acquire);
  double rate = s->rate, want = s->target * rate, fill = w - s->rd;
  memset(L, 0, n * sizeof *L);
  memset(R, 0, n * sizeof *R);
  if (!s->on) {
    if (w < want || fill < want)
      return;
    s->rd = w - want;
    fill = want;
    s->avg = want;
    s->on = true;
    s->g = 0;
  }
  if (fill > want * 4 || fill > RING - 16384) {
    s->rd = w - want;
    s->avg = fill = want;
    s->g = 0;
  }
  s->avg += (fill - s->avg) * fmin(1, .002 * n / 128.0);
  double adj = (s->avg - want) / want * .03;
  adj = fmax(-.004, fmin(.004, adj));
  double step = rate / outRate * (1 + adj);
  for (int i = 0; i < n; i++) {
    if (w - s->rd < TAPS + 2) {
      s->on = false;
      atomic_fetch_add(&s->cuts, 1);
      return;
    }
    int64_t b = (int64_t)floor(s->rd);
    double f = (s->rd - b) * PHASES;
    int p = (int)f;
    float t = (float)(f - p), l = 0, r = 0;
    const float* c0 = gSinc + p * TAPS;
    for (int k = 0; k < TAPS; k++) {
      float c = c0[k] + (c0[TAPS + k] - c0[k]) * t;
      uint64_t q = (uint64_t)(b + k - (TAPS / 2 - 1)) & RMASK;
      l += s->l[q] * c;
      r += s->r[q] * c;
    }
    if (s->g < 1)
      s->g = fminf(1, s->g + .002f);
    L[i] = l * s->g;
    R[i] = r * s->g;
    s->rd += step;
  }
}

// --- Égaliseur 3 bandes
typedef struct {
  float b0, b1, b2, a1, a2, z[2][2];
} Biquad;
static void biquadSet(Biquad* q, int kind, double f, double db, double rate) {
  double A = pow(10, db / 40), w = PI2 * f / rate, c = cos(w), sn = sin(w), a0, a1, a2, b0, b1, b2;
  if (kind == 1) {
    double al = sn / (2 * .8);
    b0 = 1 + al * A;
    b1 = -2 * c;
    b2 = 1 - al * A;
    a0 = 1 + al / A;
    a1 = -2 * c;
    a2 = 1 - al / A;
  } else {
    double al = sn / 2 * sqrt(2), k = 2 * sqrt(A) * al, s = kind == 0 ? 1 : -1;
    b0 = A * ((A + 1) - s * (A - 1) * c + k);
    b1 = s * 2 * A * ((A - 1) - s * (A + 1) * c);
    b2 = A * ((A + 1) - s * (A - 1) * c - k);
    a0 = (A + 1) + s * (A - 1) * c + k;
    a1 = -s * 2 * ((A - 1) + s * (A + 1) * c);
    a2 = (A + 1) + s * (A - 1) * c - k;
  }
  q->b0 = (float)(b0 / a0);
  q->b1 = (float)(b1 / a0);
  q->b2 = (float)(b2 / a0);
  q->a1 = (float)(a1 / a0);
  q->a2 = (float)(a2 / a0);
}
static inline float biquadRun(Biquad* q, int ch, float x) {
  float y = q->b0 * x + q->z[ch][0];
  q->z[ch][0] = q->b1 * x - q->a1 * y + q->z[ch][1];
  q->z[ch][1] = q->b2 * x - q->a2 * y;
  return y;
}
static inline float softClip(float x) {
  float a = fabsf(x);
  return a <= .8f ? x : copysignf(.8f + .2f * tanhf((a - .8f) / .2f), x);
}

// --- Enceinte
enum { STEREO, LEFT, RIGHT, MONO };
#define DLEN (1 << 18)
typedef struct {
  Stream* st;
  AF gain, delayMs, eq[3], rate, peak;
  _Atomic int channel;
  _Atomic bool beep;
  float g, eqNow[3], dl[DLEN], dr[DLEN], tl[8192], tr[8192];
  double eqRate, delayNow, delayNext, fade, beepPos;
  uint32_t dw;
  Biquad q[3];
} Speaker;

static Speaker* speakerNew(double rate) {
  Speaker* s = calloc(1, sizeof *s);
  s->st = streamNew(.2, SR);
  s->rate = (float)rate;
  s->fade = 1;
  s->beepPos = -1;
  return s;
}
static void speakerFree(Speaker* s) {
  free(s->st);
  free(s);
}

static void speakerRender(Speaker* s, float* L, float* R, int n) {
  double rate = s->rate;
  streamPull(s->st, L, R, n, rate);
  static const double F[3] = {180, 1100, 4500};
  bool dirty = s->eqRate != rate;
  for (int k = 0; k < 3; k++) {
    float want = s->eq[k], d = want - s->eqNow[k];
    if (d != 0) {
      s->eqNow[k] = fabsf(d) < .05f ? want : s->eqNow[k] + d * .25f;
      dirty = true;
    }
  }
  if (dirty)
    for (int k = 0; k < 3; k++)
      biquadSet(&s->q[k], k, F[k], s->eqNow[k], rate);
  s->eqRate = rate;
  double want = fmin(s->delayMs, 1200) * rate / 1000;
  want = fmin(want, DLEN - 8192);
  if (s->fade >= 1 && want != s->delayNow) {
    s->delayNext = want;
    s->fade = 0;
  }
  float gw = s->gain, pk = s->peak;
  int ch = s->channel;
  if (atomic_exchange(&s->beep, false))
    s->beepPos = 0;
  for (int i = 0; i < n; i++) {
    float l = L[i], r = R[i];
    if (ch == LEFT)
      r = l;
    else if (ch == RIGHT)
      l = r;
    else if (ch == MONO)
      l = r = (l + r) * .5f;
    for (int k = 0; k < 3; k++) {
      l = biquadRun(&s->q[k], 0, l);
      r = biquadRun(&s->q[k], 1, r);
    }
    s->dl[s->dw & (DLEN - 1)] = l;
    s->dr[s->dw & (DLEN - 1)] = r;
    uint32_t a = (s->dw - (uint32_t)s->delayNow) & (DLEN - 1);
    l = s->dl[a];
    r = s->dr[a];
    if (s->fade < 1) {
      uint32_t b = (s->dw - (uint32_t)s->delayNext) & (DLEN - 1);
      float f = (float)s->fade;
      l += (s->dl[b] - l) * f;
      r += (s->dr[b] - r) * f;
      s->fade += 1 / (rate * .02);
      if (s->fade >= 1)
        s->delayNow = s->delayNext;
    }
    s->dw++;
    s->g += (gw - s->g) * .002f;
    l *= s->g;
    r *= s->g;
    if (s->beepPos >= 0) {
      double t = s->beepPos / rate;
      float b = (float)(sin(PI2 * 520 * t) * sin(M_PI * fmin(1, t / .5)) * .12);
      l += b;
      r += b;
      s->beepPos = t >= .5 ? -1 : s->beepPos + 1;
    }
    L[i] = l = softClip(l);
    R[i] = r = softClip(r);
    pk = fmaxf(pk, fmaxf(fabsf(l), fabsf(r)));
  }
  s->peak = pk;
}

// --- Platine : son capté dans une app, ou fichier chargé en mémoire.
// Le moteur en gère deux avec un crossfader ; l'interface n'en utilise qu'une.
enum { D_NONE, D_LIVE, D_FILE };
typedef struct {
  int mode;
  Stream* live;
  AF gain, tempo, peak;
  float g, xg;
  int16_t* pcm;
  int64_t frames;
  double pos;
  bool playing, loop;
  float pg;
  // mesure de la vraie cadence du son capté
  double t0;
  int64_t got;
} Deck;

static void deckPushLive(Deck* d, const float* l, const float* r, int stride, int n, double t) {
  if (d->t0 == 0 || t - d->t0 > 3) {
    d->t0 = t;
    d->got = 0;
  } else if (t - d->t0 > .8) {
    double m = d->got / (t - d->t0), best = 0;
    static const double S[] = {16000, 24000, 32000, 44100, 48000, 88200, 96000, 176400, 192000};
    for (int i = 0; i < 9; i++)
      if (fabs(S[i] - m) < fabs(best - m))
        best = S[i];
    if (fabs(best - m) < best * .02 && d->live->rate != (float)best)
      d->live->rate = (float)best;
    d->t0 = t;
    d->got = 0;
  }
  d->got += n;
  streamPush(d->live, l, r, stride, n);
}

typedef struct Engine {
  pthread_mutex_t mu;
  pthread_t th;
  _Atomic bool run, clicks;
  Deck deck[2];
  Speaker* sp[MAXSP];
  int nsp;
  AF cross, music, peak;
  float mg, pkA;
  double t0;
  int64_t done;
  float* chirp;
  int chirpLen, chirpPos;
  double chirpAt;
  int64_t nextClick;
} Engine;

static void deckMix(Deck* d, float xg, float* L, float* R, int n) {
  float a[512], b[512], pk = d->peak;
  memset(a, 0, sizeof a);
  memset(b, 0, sizeof b);
  if (d->mode == D_LIVE)
    streamPull(d->live, a, b, n, SR);
  else if (d->mode == D_FILE && d->pcm) {
    double step = d->tempo > 0 ? d->tempo : 1;
    for (int i = 0; i < n; i++) {
      d->pg += ((d->playing ? 1.f : 0.f) - d->pg) * .01f;
      if (!d->playing && d->pg < .0005f) {
        d->pg = 0;
        break;
      }
      int64_t p = (int64_t)floor(d->pos);
      if (p + TAPS / 2 + 1 >= d->frames) {
        d->playing = false;
        d->pg = 0;
        d->pos = 0;
        break;
      }
      if (step == 1 && d->pos == p) {
        a[i] = d->pcm[p * 2] / 32768.f;
        b[i] = d->pcm[p * 2 + 1] / 32768.f;
      } else {
        const float* c = gSinc + (int)((d->pos - p) * PHASES + .5) * TAPS;
        for (int k = 0; k < TAPS; k++) {
          int64_t q = p + k - (TAPS / 2 - 1);
          if (q < 0)
            continue;
          a[i] += d->pcm[q * 2] / 32768.f * c[k];
          b[i] += d->pcm[q * 2 + 1] / 32768.f * c[k];
        }
      }
      a[i] *= d->pg;
      b[i] *= d->pg;
      d->pos += step;
    }
  }
  float gw = d->gain;
  for (int i = 0; i < n; i++) {
    d->g += (gw - d->g) * .002f;
    d->xg += (xg - d->xg) * .002f;
    a[i] *= d->g;
    b[i] *= d->g;
    pk = fmaxf(pk, fmaxf(fabsf(a[i]), fabsf(b[i])));
    L[i] += a[i] * d->xg;
    R[i] += b[i] * d->xg;
  }
  d->peak = pk;
}

static void engineBlock(Engine* e, int n) {
  float L[512] = {0}, R[512] = {0};
  pthread_mutex_lock(&e->mu);
  float x = e->cross;  // -1 : platine A, +1 : platine B ; plein volume des deux au centre
  deckMix(&e->deck[0], x <= 0 ? 1 : cosf(x * (float)M_PI_2), L, R, n);
  deckMix(&e->deck[1], x >= 0 ? 1 : cosf(x * (float)M_PI_2), L, R, n);
  float pk = e->peak;
  for (int i = 0; i < n; i++) {
    e->mg += (e->music - e->mg) * .002f;
    L[i] *= e->mg;
    R[i] *= e->mg;
    if (e->clicks) {
      int64_t c = (e->done + i) % (SR * 3 / 2);
      if (c < 1900) {
        float v = .6f * sinf((float)(PI2 * 1200 * c / SR)) * expf(-c / 300.f);
        L[i] += v;
        R[i] += v;
      }
    }
    if (e->chirpPos >= 0) {
      if (e->chirpPos == 0)
        e->chirpAt = e->t0 + (double)(e->done + i) / SR;
      float v = e->chirp[e->chirpPos++];
      L[i] += v;
      R[i] += v;
      if (e->chirpPos >= e->chirpLen)
        e->chirpPos = -1;
    }
    pk = fmaxf(pk, fmaxf(fabsf(L[i]), fabsf(R[i])));
  }
  e->peak = pk;
  for (int k = 0; k < e->nsp; k++)
    streamPush(e->sp[k]->st, L, R, 1, n);
  e->done += n;
  pthread_mutex_unlock(&e->mu);
}
static void* engineLoop(void* p) {
  Engine* e = p;
#ifdef __APPLE__
  pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#elif defined(_WIN32)
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
#endif
  e->t0 = nowSec();
  while (e->run) {
    int64_t due = (int64_t)((nowSec() - e->t0) * SR) - e->done;
    if (due > SR / 2) {  // sortie de veille : on repart de maintenant
      e->t0 += (double)due / SR;
      due = 0;
    }
    while (due >= 256) {
      engineBlock(e, 256);
      due -= 256;
    }
    usleep(2500);
  }
  return NULL;
}
static Engine* engineNew(void) {
  Engine* e = calloc(1, sizeof *e);
  initSinc();
  pthread_mutex_init(&e->mu, NULL);
  e->music = 1;
  e->mg = 1;
  e->chirpPos = -1;
  for (int i = 0; i < 2; i++) {
    e->deck[i].live = streamNew(.12, SR);
    e->deck[i].gain = 1;
    e->deck[i].tempo = 1;
  }
  e->chirpLen = SR * 8 / 100;
  e->chirp = malloc(e->chirpLen * sizeof(float));
  for (int i = 0; i < e->chirpLen; i++) {
    double t = (double)i / SR, s = sin(M_PI * i / e->chirpLen);
    e->chirp[i] = (float)(.8 * sin(PI2 * (700 * t + 4300 * t * t / .16)) * s * s);
  }
  e->run = true;
  pthread_create(&e->th, NULL, engineLoop, e);
  return e;
}
static void engineAdd(Engine* e, Speaker* s) {
  pthread_mutex_lock(&e->mu);
  if (e->nsp < MAXSP)
    e->sp[e->nsp++] = s;
  pthread_mutex_unlock(&e->mu);
}
static void engineRemove(Engine* e, Speaker* s) {
  pthread_mutex_lock(&e->mu);
  for (int i = 0; i < e->nsp; i++)
    if (e->sp[i] == s) {
      e->sp[i] = e->sp[--e->nsp];
      break;
    }
  pthread_mutex_unlock(&e->mu);
}

// --- Synchro automatique
typedef struct {
  float* buf;
  int cap;
  _Atomic int n;
  _Atomic bool rec;
  double t0;  // heure du premier échantillon
  double rate;
} Mic;
static void micPush(Mic* m, const float* x, int stride, int n, double t) {
  if (!m->rec)
    return;
  int k = m->n;
  if (k == 0)
    m->t0 = t;
  for (int i = 0; i < n && k < m->cap; i++)
    m->buf[k++] = x[i * stride];
  m->n = k;
}
// position (échantillons à 48 kHz) du sifflement, ou -1 ; level = niveau reçu
static double findChirp(const float* x, int nx, const float* c, int nc, float* level) {
  int n = nx - nc;
  if (n <= 0)
    return -1;
  float *o = malloc(n * sizeof *o), best = 0, cc = 0;
  double sum = 0;
  for (int k = 0; k < nc; k += 2)
    cc += c[k] * c[k];
  for (int i = 0; i < n; i++) {
    float a = 0;
    for (int k = 0; k < nc; k += 2)
      a += x[i + k] * c[k];
    o[i] = a = fabsf(a);
    sum += a;
    if (a > best)
      best = a;
  }
  double pos = -1;
  if (best > 0 && best > 10 * sum / n) {
    int i = 0;
    while (o[i] <= best * .6f)
      i++;
    int m = i;
    for (int j = i; j < i + 48 && j < n; j++)
      if (o[j] > o[m])
        m = j;
    pos = m;
    *level = best / cc;
  }
  free(o);
  return pos;
}
static int cmpD(const void* a, const void* b) {
  double d = *(double*)a - *(double*)b;
  return (d > 0) - (d < 0);
}

// Fait siffler chaque enceinte seule. Retour : -1 si tout va bien, sinon l'indice de l'inaudible.
static int engineSync(Engine* e, Speaker** sp, int n, Mic* m, double* lag, double* level,
                      void (*step)(void*, int), void* ctx) {
  float gains[MAXSP], delays[MAXSP], eqs[MAXSP][3];
  int bad = -1, chans[MAXSP];
  e->music = 0;
  e->clicks = false;
  for (int i = 0; i < n; i++) {
    gains[i] = sp[i]->gain;
    delays[i] = sp[i]->delayMs;
    chans[i] = sp[i]->channel;
    for (int k = 0; k < 3; k++) {
      eqs[i][k] = sp[i]->eq[k];
      sp[i]->eq[k] = 0;
    }
    sp[i]->gain = 0;
    sp[i]->delayMs = 0;
    sp[i]->channel = STEREO;
  }
  float* tmp = malloc(SR * 3 * sizeof *tmp);
  for (int i = 0; i < n && bad < 0; i++) {
    if (step)
      step(ctx, i);
    static const float LOUD[3] = {.05f, .15f, .35f};
    bool ok = false;
    for (int v = 0; v < 3 && !ok; v++) {
      double got[3];
      float lv[3];
      int ng = 0;
      sp[i]->gain = LOUD[v];
      usleep(v || i ? 700000 : 1100000);
      for (int k = 0; k < 3; k++) {
        m->n = 0;
        m->rec = true;
        usleep(60000);
        pthread_mutex_lock(&e->mu);
        e->chirpPos = 0;
        pthread_mutex_unlock(&e->mu);
        usleep(1500000);
        m->rec = false;
        usleep(30000);
        int nx = (int)(m->n * (SR / m->rate));
        if (nx > SR * 3)
          nx = SR * 3;
        for (int j = 0; j < nx; j++) {
          double p = j * (m->rate / SR);
          int q = (int)p;
          tmp[j] = q + 1 < m->n ? (float)(m->buf[q] + (m->buf[q + 1] - m->buf[q]) * (p - q)) : 0;
        }
        float l = 0;
        double f = findChirp(tmp, nx, e->chirp, e->chirpLen, &l);
        if (f >= 0) {
          got[ng] = (m->t0 + f / SR - e->chirpAt) * 1000;
          lv[ng++] = l / LOUD[v];
        }
      }
      if (ng >= 2) {
        double s[3];
        memcpy(s, got, sizeof(double) * ng);
        qsort(s, ng, sizeof *s, cmpD);
        if (s[ng - 1] - s[0] <= 25) {
          ok = true;
          lag[i] = ng == 3 ? s[1] : (s[0] + s[1]) / 2;
          level[i] = 0;
          for (int k = 0; k < ng; k++)
            level[i] += lv[k] / ng;
        }
      }
    }
    sp[i]->gain = 0;
    if (!ok)
      bad = i;
  }
  free(tmp);
  for (int i = 0; i < n; i++) {
    sp[i]->gain = gains[i];
    sp[i]->delayMs = delays[i];
    sp[i]->channel = chans[i];
    for (int k = 0; k < 3; k++)
      sp[i]->eq[k] = eqs[i][k];
  }
  usleep(200000);
  e->music = 1;
  return bad;
}
#endif
