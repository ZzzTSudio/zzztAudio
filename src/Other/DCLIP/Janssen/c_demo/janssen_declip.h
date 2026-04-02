/*
 * Janssen declipping (mono s16le) — same numerics as MATLAB toolbox path.
 * 默认 theta / p / n_it / 标称 Fs 见 janssen_declip.c 顶部 JANSSEN_CFG_* 宏。
 */
#ifndef JANSSEN_DECLIP_H
#define JANSSEN_DECLIP_H

#include <stddef.h>
#include <stdint.h>

typedef struct JanssenWindows {
  int w, a;
  double *gana;
  double *gsyn;
} JanssenWindows;

int janssen_load_windows(const char *path, JanssenWindows *W);
void janssen_free_windows(JanssenWindows *W);

/*
 * Full-buffer declip. in/out are int16 mono; samples scaled as /32768 internally.
 * reliable: abs(sample/32768.0) < theta  => known-good (not clipped).
 * p, n_it: match main_janssen.m (default p=512, NIt=3).
 * verbose: non-zero => stderr progress (heavy clipping can take minutes per file).
 */
int janssen_declip_s16_mono(const int16_t *in, size_t n_samples, int16_t *out, double theta,
                            const JanssenWindows *W, int p, int n_it, int verbose);

#endif
