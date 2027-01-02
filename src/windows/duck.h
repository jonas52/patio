// SPDX-License-Identifier: GPL-3.0-only
// Windows ne sait pas capter une app et la rendre muette. Patio la baisse donc presque à zéro dans le
// mélangeur de volume, et remonte d'autant ce qu'il capte. Selon les PC, la capture se fait avant ou
// après ce volume : on l'observe sur le signal au lieu de le supposer.
#ifndef DUCK_H
#define DUCK_H
#include <math.h>
#include <stdbool.h>

#define DUCK 0.01f  // -40 dB : plus bas, la compensation ferait entendre du souffle

typedef struct {
  float gain, loud, full;
  int seq;
  bool watching;
} DuckGain;

static void duckWatch(DuckGain* d) {
  d->watching = true;
  d->full = 0;
}
// seq vaut 0 quand l'app est à son volume normal, et change à chaque fois que Patio la baisse
static void duckStep(DuckGain* d, float* x, int frames, int rate, int seq) {
  float peak = 0, time = (float)frames / (float)rate;
  for (int i = 0; i < frames * 2; i++)
    peak = fmaxf(peak, fabsf(x[i]));
  if (d->gain < 1)
    d->gain = 1;
  if (seq != d->seq) {
    d->seq = seq;
    d->watching = false;
    if (seq)
      duckWatch(d);
  }
  if (!seq)
    d->gain = 1;
  // Trop fort pour un son baissé : l'app est revenue à son volume normal
  if (d->gain > 1 && peak * d->gain > 2) {
    d->gain = 1;
    duckWatch(d);
  }
  bool dropped = d->loud > 0.003f && peak < d->loud * 0.02f;
  if (d->gain == 1 && d->watching && peak > 0) {
    if (dropped)
      d->gain = 1 / DUCK;
    else if (peak > 0.003f && (d->full += time) > 2)
      d->watching = false;  // le volume ne change rien à la capture
  }
  float real = peak * d->gain;
  if (real > 0)
    d->loud = fmaxf(real, d->loud * expf(-time));
  if (d->gain != 1)
    for (int i = 0; i < frames * 2; i++)
      x[i] = fmaxf(-1, fminf(1, x[i] * d->gain));
}
#endif
