/*
 * Janssen declipping — batch + chunked I/O (stream-friendly).
 * Matches Methods/Janssen/janssen_2.m + inpaintFrame_janssenInterpolation_2.m
 * (double precision, same window chain as gen_windows.py / LTFAT).
 */
#include "janssen_declip.h"

#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* 默认参数写死在代码里（16 kHz 单声道场景）；算法按采样点工作，Fs 仅用于日志说明 */
#define JANSSEN_CFG_SAMPLE_RATE_HZ 16000
#define JANSSEN_CFG_CLIP_THETA 0.70 /* 可靠样本: fabs(sample/32768.0) < theta - eps */
#define JANSSEN_CFG_LPC_ORDER 512
#define JANSSEN_CFG_N_ITER 3

static void *xmalloc(size_t n) {
  void *p = malloc(n);
  if (!p) {
    perror("malloc");
    exit(1);
  }
  return p;
}

int janssen_load_windows(const char *path, JanssenWindows *W) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return -1;
  int32_t w32, a32;
  if (fread(&w32, 4, 1, f) != 1 || fread(&a32, 4, 1, f) != 1) {
    fclose(f);
    return -1;
  }
  W->w = (int)w32;
  W->a = (int)a32;
  size_t nw = (size_t)W->w * sizeof(double);
  W->gana = (double *)xmalloc(nw);
  W->gsyn = (double *)xmalloc(nw);
  if (fread(W->gana, nw, 1, f) != 1 || fread(W->gsyn, nw, 1, f) != 1) {
    fclose(f);
    return -1;
  }
  fclose(f);
  return 0;
}

void janssen_free_windows(JanssenWindows *W) {
  free(W->gana);
  free(W->gsyn);
  W->gana = W->gsyn = NULL;
}

/* --- Levinson / LPC (biased autocorr), returns a[0..p], a[0]=1 --- */
static void lpc_levinson(const double *x, int n, int p, double *a) {
  double *r = (double *)xmalloc((size_t)(p + 1) * sizeof(double));
  int k, m, i;
  for (k = 0; k <= p; k++) {
    double s = 0.0;
    for (i = 0; i < n - k; i++)
      s += x[i] * x[i + k];
    r[k] = s / (double)n;
  }
  memset(a, 0, (size_t)(p + 1) * sizeof(double));
  a[0] = 1.0;
  double e = r[0];
  double *prev = (double *)xmalloc((size_t)(p + 1) * sizeof(double));
  for (m = 1; m <= p; m++) {
    double acc = r[m];
    for (i = 1; i < m; i++)
      acc += a[i] * r[m - i];
    double kappa = -acc / e;
    memcpy(prev, a, (size_t)(p + 1) * sizeof(double));
    for (i = 1; i < m; i++)
      a[i] = prev[i] + kappa * prev[m - i];
    a[m] = kappa;
    e *= 1.0 - kappa * kappa;
  }
  free(prev);
  free(r);
}

/* Cholesky A = L L^T, A symmetric stored full row-major n*n; L lower overwrites lower part */
static int cholesky_decompose_lower(int n, double *A) {
  int i, j, k;
  for (j = 0; j < n; j++) {
    for (i = j; i < n; i++) {
      double s = A[i * n + j];
      for (k = 0; k < j; k++)
        s -= A[i * n + k] * A[j * n + k];
      if (i == j) {
        if (s <= 1e-30)
          return -1;
        A[j * n + j] = sqrt(s);
      } else
        A[i * n + j] = s / A[j * n + j];
    }
  }
  return 0;
}

static void cholesky_solve_lower(int n, const double *L, const double *b, double *x) {
  int i, k;
  double *y = (double *)xmalloc((size_t)n * sizeof(double));
  for (i = 0; i < n; i++) {
    double s = b[i];
    for (k = 0; k < i; k++)
      s -= L[i * n + k] * y[k];
    y[i] = s / L[i * n + i];
  }
  for (i = n - 1; i >= 0; i--) {
    double s = y[i];
    for (k = i + 1; k < n; k++)
      s -= L[k * n + i] * x[k];
    x[i] = s / L[i * n + i];
  }
  free(y);
}

static void solve_dense(int n, double *A /* row-major n*n, destroyed */, const double *b, double *x) {
  /* Gaussian elimination with partial pivot (fallback) */
  int i, j, k;
  double *aug = (double *)xmalloc((size_t)n * (size_t)(n + 1) * sizeof(double));
  for (i = 0; i < n; i++) {
    memcpy(aug + i * (n + 1), A + i * n, (size_t)n * sizeof(double));
    aug[i * (n + 1) + n] = b[i];
  }
  for (k = 0; k < n; k++) {
    int piv = k;
    double maxv = fabs(aug[k * (n + 1) + k]);
    for (i = k + 1; i < n; i++) {
      double v = fabs(aug[i * (n + 1) + k]);
      if (v > maxv) {
        maxv = v;
        piv = i;
      }
    }
    if (maxv < 1e-18) {
      free(aug);
      memset(x, 0, (size_t)n * sizeof(double));
      return;
    }
    if (piv != k) {
      for (j = 0; j <= n; j++) {
        double t = aug[k * (n + 1) + j];
        aug[k * (n + 1) + j] = aug[piv * (n + 1) + j];
        aug[piv * (n + 1) + j] = t;
      }
    }
    double akk = aug[k * (n + 1) + k];
    for (j = k; j <= n; j++)
      aug[k * (n + 1) + j] /= akk;
    for (i = 0; i < n; i++) {
      if (i == k)
        continue;
      double f = aug[i * (n + 1) + k];
      if (f == 0.0)
        continue;
      for (j = k; j <= n; j++)
        aug[i * (n + 1) + j] -= f * aug[k * (n + 1) + j];
    }
  }
  for (i = 0; i < n; i++)
    x[i] = aug[i * (n + 1) + n];
  free(aug);
}

static void build_bvec(const double *a_est, int p, double *bvec /* len p+1 */) {
  /* b = a_est^T * hankel(c,r) with scipy layout: vals=[c; r[1:]], H[i,j]=vals[i+j] */
  int m = p + 1;
  int vlen = 2 * p + 1;
  double *vals = (double *)xmalloc((size_t)vlen * sizeof(double));
  int t, i, j;
  for (t = 0; t < m; t++)
    vals[t] = a_est[t];
  for (t = 1; t <= p; t++)
    vals[p + t] = 0.0; /* r[1]..r[p] of [a_est[p], 0, ...] */
  for (i = 0; i < m; i++) {
    double s = 0.0;
    for (j = 0; j < m; j++)
      s += a_est[j] * vals[j + i];
    bvec[i] = s;
  }
  free(vals);
}

static void inpaint_frame(double *s, const unsigned char *reliable, int N, int p, int n_it) {
  int *im = (int *)xmalloc((size_t)N * sizeof(int));
  int *iobs = (int *)xmalloc((size_t)N * sizeof(int));
  int mm = 0, mo = 0, t;
  for (t = 0; t < N; t++) {
    if (!reliable[t])
      im[mm++] = t;
    else
      iobs[mo++] = t;
  }
  for (t = 0; t < mm; t++)
    s[im[t]] = 0.0;

  double *a_est = (double *)xmalloc((size_t)(p + 1) * sizeof(double));
  double *bvec = (double *)xmalloc((size_t)(p + 1) * sizeof(double));
  double *rhs = (double *)xmalloc((size_t)N * sizeof(double));
  double *work_x = (double *)xmalloc((size_t)N * sizeof(double));

  int it;
  for (it = 0; it < n_it; it++) {
    lpc_levinson(s, N, p, a_est);
    build_bvec(a_est, p, bvec);
    if (mm == 0)
      break;
    double *AI = (double *)xmalloc((size_t)mm * (size_t)mm * sizeof(double));
    int r, c, k;
    for (r = 0; r < mm; r++) {
      rhs[r] = 0.0;
      for (c = 0; c < mm; c++) {
        int d = abs(im[r] - im[c]);
        AI[r * mm + c] = (d <= p) ? bvec[d] : 0.0;
      }
      for (k = 0; k < mo; k++) {
        int d = abs(im[r] - iobs[k]);
        if (d <= p)
          rhs[r] += bvec[d] * s[iobs[k]];
      }
      rhs[r] = -rhs[r];
    }
    double *AIcopy = (double *)xmalloc((size_t)mm * (size_t)mm * sizeof(double));
    memcpy(AIcopy, AI, (size_t)mm * (size_t)mm * sizeof(double));
    if (cholesky_decompose_lower(mm, AIcopy) == 0)
      cholesky_solve_lower(mm, AIcopy, rhs, work_x);
    else
      solve_dense(mm, AIcopy, rhs, work_x);
    free(AIcopy);
    free(AI);
    for (r = 0; r < mm; r++)
      s[im[r]] = work_x[r];
  }
  free(work_x);
  free(rhs);
  free(bvec);
  free(a_est);
  free(iobs);
  free(im);
}

static void janssen2_batch(const double *in, const unsigned char *reliable, int Ls, const JanssenWindows *W,
                           int p, int n_it, double *out, int verbose) {
  int w = W->w, a = W->a;
  int L = (int)(ceil((double)Ls / a) * a + (ceil((double)w / a) - 1.0) * a);
  int N = L / a;
  double *x = (double *)xmalloc((size_t)L * sizeof(double));
  unsigned char *m = (unsigned char *)xmalloc((size_t)L);
  int i;
  for (i = 0; i < Ls; i++) {
    x[i] = in[i];
    m[i] = reliable[i];
  }
  for (; i < L; i++) {
    x[i] = 0.0;
    m[i] = 1;
  }
  double *acc = (double *)calloc((size_t)L, sizeof(double));
  double *block = (double *)xmalloc((size_t)w * sizeof(double));
  unsigned char *relb = (unsigned char *)xmalloc((size_t)w);

  if (verbose) {
    fprintf(stderr,
            "Janssen: %d samples, %d OLA frames (w=%d hop=%d). "
            "Many clipped samples/frame => very slow (Cholesky O(m³)).\n",
            Ls, N, w, a);
    fflush(stderr);
  }
  int prog_step = (N > 200) ? (N / 40 + 1) : 1;
  int heavy_warned = 0;

  int n;
  for (n = 0; n < N; n++) {
    int k;
    int any_miss = 0;
    int mm = 0;
    for (k = 0; k < w; k++) {
      int idx = (n * a + k) % L;
      block[k] = x[idx] * W->gana[k];
      relb[k] = m[idx];
      if (!relb[k]) {
        any_miss = 1;
        mm++;
      }
    }
    if (verbose && mm > 2000 && !heavy_warned) {
      fprintf(stderr,
              "  (warn) frames with ~%d+ missing samples take minutes in plain C; "
              "raise --theta or use shorter audio / LAPACK.\n",
              mm);
      fflush(stderr);
      heavy_warned = 1;
    }
    if (verbose && (n % prog_step == 0 || n == N - 1)) {
      fprintf(stderr, "\r  frame %d / %d  (missing in this frame: %d)    ", n + 1, N, mm);
      fflush(stderr);
    }
    if (any_miss)
      inpaint_frame(block, relb, w, p, n_it);
    for (k = 0; k < w; k++) {
      int idx = (n * a + k) % L;
      acc[idx] += block[k] * W->gsyn[k];
    }
  }
  if (verbose)
    fprintf(stderr, "\n");
  for (i = 0; i < Ls; i++)
    out[i] = acc[i];
  free(block);
  free(relb);
  free(acc);
  free(m);
  free(x);
}

int janssen_declip_s16_mono(const int16_t *in, size_t n_samples, int16_t *out, double theta,
                            const JanssenWindows *W, int p, int n_it, int verbose) {
  double *xf = (double *)xmalloc(n_samples * sizeof(double));
  unsigned char *rel = (unsigned char *)xmalloc(n_samples);
  double eps = 1e-9;
  size_t j;
  for (j = 0; j < n_samples; j++) {
    xf[j] = (double)in[j] / 32768.0;
    rel[j] = (fabs(xf[j]) < theta - eps) ? 1 : 0;
  }
  double *y = (double *)xmalloc(n_samples * sizeof(double));
  janssen2_batch(xf, rel, (int)n_samples, W, p, n_it, y, verbose);
  free(rel);
  free(xf);
  for (j = 0; j < n_samples; j++) {
    double v = y[j];
    if (v > 1.0)
      v = 1.0;
    if (v < -1.0)
      v = -1.0;
    long q = lround(v * 32767.0);
    if (q > 32767)
      q = 32767;
    if (q < -32768)
      q = -32768;
    out[j] = (int16_t)q;
  }
  free(y);
  return 0;
}

int main(int argc, char **argv) {
  const char *in_pcm = NULL, *out_pcm = NULL, *win_path = "janssen_windows.bin";
  int p = JANSSEN_CFG_LPC_ORDER, n_it = JANSSEN_CFG_N_ITER;
  double theta_user = -1.0; /* <0 => 使用 JANSSEN_CFG_CLIP_THETA */
  size_t chunk = 65536;
  int quiet = 0;
  int i;
  for (i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--quiet") || !strcmp(argv[i], "-q"))
      quiet = 1;
    else if (!strcmp(argv[i], "-w") && i + 1 < argc)
      win_path = argv[++i];
    else if (!strcmp(argv[i], "--theta") && i + 1 < argc)
      theta_user = atof(argv[++i]);
    else if (!strcmp(argv[i], "--p") && i + 1 < argc)
      p = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--n_it") && i + 1 < argc)
      n_it = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--chunk") && i + 1 < argc)
      chunk = (size_t)atol(argv[++i]);
    else if (!in_pcm)
      in_pcm = argv[i];
    else if (!out_pcm)
      out_pcm = argv[i];
  }
  if (!in_pcm || !out_pcm) {
    fprintf(stderr,
            "Usage: %s [options] input.pcm output.pcm\n"
            "  Default: theta=%g, p=%d, n_it=%d, Fs=%d Hz (see #define in source)\n"
            "  -w path   windows binary (default janssen_windows.bin)\n"
            "  --theta t  clip threshold |x|/32768 (overrides default)\n"
            "  --quiet|-q no progress on stderr\n"
            "  --p order  --n_it   --chunk bytes (stream read size)\n",
            argv[0], JANSSEN_CFG_CLIP_THETA, JANSSEN_CFG_LPC_ORDER, JANSSEN_CFG_N_ITER,
            JANSSEN_CFG_SAMPLE_RATE_HZ);
    return 1;
  }

  JanssenWindows W;
  if (janssen_load_windows(win_path, &W) != 0) {
    fprintf(stderr, "Cannot load windows '%s'. Run: python3 gen_windows.py\n", win_path);
    return 1;
  }

  double theta = (theta_user > 0.0) ? theta_user : JANSSEN_CFG_CLIP_THETA;
  const int sr = JANSSEN_CFG_SAMPLE_RATE_HZ;

  FILE *fi = fopen(in_pcm, "rb");
  if (!fi) {
    perror(in_pcm);
    janssen_free_windows(&W);
    return 1;
  }
  int16_t *buf = NULL;
  size_t cap = 0, nsm = 0;
  for (;;) {
    if (nsm + chunk > cap) {
      cap = cap ? cap * 2 : chunk;
      buf = (int16_t *)realloc(buf, cap * sizeof(int16_t));
      if (!buf) {
        perror("realloc");
        fclose(fi);
        janssen_free_windows(&W);
        return 1;
      }
    }
    size_t rd = fread(buf + nsm, sizeof(int16_t), chunk, fi);
    nsm += rd;
    if (rd < chunk)
      break;
  }
  fclose(fi);

  if (!quiet) {
    fprintf(stderr, "Loaded %zu samples from %s, declipping...\n", nsm, in_pcm);
    fflush(stderr);
  }

  int16_t *outi = (int16_t *)xmalloc(nsm * sizeof(int16_t));
  janssen_declip_s16_mono(buf, nsm, outi, theta, &W, p, n_it, !quiet);

  FILE *fo = fopen(out_pcm, "wb");
  if (!fo) {
    perror(out_pcm);
    free(outi);
    free(buf);
    janssen_free_windows(&W);
    return 1;
  }
  fwrite(outi, sizeof(int16_t), nsm, fo);
  fclose(fo);
  free(outi);
  free(buf);
  janssen_free_windows(&W);
  fprintf(stderr, "Janssen declip ok: %zu samples, theta=%.6f, Fs=%d Hz (nominal)\n", nsm, theta, sr);
  return 0;
}
