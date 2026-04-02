#ifndef RS_H
#define RS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
	int source_sample_rate;
	int source_channel_count;
	int target_sample_rate;
	int target_channel_count;
	bool bypass;
} RSConfig;

typedef struct RSState {
	RSConfig config;
	int16_t *input_pcm;
	int16_t *channel_pcm;
	int16_t *output_pcm;
	size_t input_sample_count;
	size_t channel_sample_count;
	size_t output_sample_count;
} RSState;

void rs_config_reset(RSConfig *config,
		int source_sample_rate,
		int source_channel_count,
		int target_sample_rate,
		int target_channel_count);

int rs_param_apply(const char *key, const char *value, void *user_data);

int rs_init(RSState *state,
		const RSConfig *config);

size_t rs_process(RSState *state);

/** Interleaved samples per source-side frame: (sample_rate * frame_ms / 1000) * channel_count */
size_t rs_stream_source_samples_per_frame(const RSConfig *config, int frame_ms);

/**
 * Streaming: one frame_ms chunk of source audio (input_samples <= per-frame count; short reads zero-padded).
 * Output in state->output_pcm; returns interleaved output sample count, or 0 on error.
 */
size_t rs_process_stream_frame(RSState *state, const int16_t *input, size_t input_samples, int frame_ms);

int rs_config_load_from_file(RSConfig *config, const char *path);

void rs_uninit(RSState *state);

#endif /* RS_H */
