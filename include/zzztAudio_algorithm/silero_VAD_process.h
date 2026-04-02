#ifndef VAD_H
#define VAD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
	int sample_rate;
	int frame_ms;
	int channel_count;
	bool bypass;
	bool mute_non_speech;
	size_t frame_samples;
	size_t window_samples;
	int window_ms;
	float threshold;
	int min_silence_ms;
	int min_speech_ms;
	int speech_pad_ms;
	char model_path[256];
} VADConfig;

typedef struct VADRuntime VADRuntime;

typedef struct VADState {
	VADConfig config;
	VADRuntime *runtime;
} VADState;

void vad_config_reset(VADConfig *config, int sample_rate, int frame_ms);

int vad_config_load_from_file(VADConfig *config, const char *path);

int vad_init(VADState *state, const VADConfig *config);

int vad_process_frame(VADState *state, int16_t *buffer, size_t frame_samples, size_t channels);

void vad_uninit(VADState *state);

#endif /* VAD_H */
