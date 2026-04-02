#ifndef NEBULA_DEESSER_H
#define NEBULA_DEESSER_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NebulaDeesserParams {
    double sample_rate_hz;
    /* Detection band [freq_min_hz, freq_max_hz] — sibilant region */
    double freq_min_hz;
    double freq_max_hz;
    /* Threshold in dB (see relative_threshold) */
    double threshold_db;
    /* Max reduction in dB (positive number, e.g. 12) */
    double max_reduction_db;
    int relative_threshold; /* 1: compare detection vs full-band envelope */
    int use_peak_detector;  /* 1: single bandpass peak; 0: 6th-order HP+LP */
    int wide_mode;          /* 1: bell cut on full signal; 0: hi-band multiply */
    /* 0..1 → wider notch at 0, narrower at 1 */
    double cut_width;
    /* 0..1 → scales effective cut depth vs max_reduction_db */
    double cut_depth;
    double stereo_link;     /* 0..1 */
    double lookahead_ms;    /* 0 = off */
    double env_attack_ms;
    double env_release_ms;
} NebulaDeesserParams;

typedef struct NebulaDeesser NebulaDeesser;

/* Allocates delay lines from sample_rate; call before set_params. */
NebulaDeesser *nebula_deesser_create(double sample_rate_hz);
void nebula_deesser_destroy(NebulaDeesser *d);

void nebula_deesser_reset(NebulaDeesser *d);

/* Rebuilds filters from params; safe to call when sample_rate matches create(). */
void nebula_deesser_set_params(NebulaDeesser *d, const NebulaDeesserParams *p);

/* One stereo sample in/out (streaming). */
void nebula_deesser_process_frame(NebulaDeesser *d, double *left, double *right);

/* n consecutive interleaved or separate — convenience over process_frame */
void nebula_deesser_process_block(NebulaDeesser *d,
                                  double *left, double *right, size_t n);

#ifdef __cplusplus
}
#endif
#endif
