#ifndef ZZZT_AUDIO_DES_PROCESS_H
#define ZZZT_AUDIO_DES_PROCESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
	int sample_rate_hz;
	int channel_count;
	bool bypass;
	double freq_min_hz;
	double freq_max_hz;
	double threshold_db;
	double max_reduction_db;
	int relative_threshold;
	int use_peak_detector;
	int wide_mode;
	double cut_width;
	double cut_depth;
	double stereo_link;
	double lookahead_ms;
	double env_attack_ms;
	double env_release_ms;
} DESConfig;

typedef struct DESState {
	DESConfig config;
	size_t frame_samples;
	int16_t *pcm_frame;
	void *impl;
} DESState;

/** frame 固定 10 ms；sample_rate_hz 仅作加载前占位，通常由 [Basic] SampleRate 覆盖 */
void des_config_reset(DESConfig *config, int sample_rate_hz);

int des_config_load_from_file(DESConfig *config, const char *path);

size_t des_frame_total_samples(const DESConfig *config);

int des_init(DESState *state, const DESConfig *config);

size_t des_process(DESState *state, size_t samples_read);

void des_uninit(DESState *state);

#endif /* ZZZT_AUDIO_DES_PROCESS_H */
