#ifndef AFC_H
#define AFC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
	int sample_rate;
	int channel_count;
	size_t frame_samples;
	bool bypass;
} AFCConfig;

typedef struct AFCRuntime AFCRuntime;

typedef struct AFCState {
	AFCConfig config;
	AFCRuntime *runtime;
} AFCState;

void afc_config_reset(AFCConfig *config, int sample_rate, int channel_count);

int afc_prepare(AFCState *state, const AFCConfig *config);

int afc_config_load_from_file(AFCConfig *config, const char *path);

int afc_init(AFCState *state,
		const AFCConfig *config);

int afc_process_frame(AFCState *state, int16_t *buffer, size_t frame_samples, size_t channels);

size_t afc_process(AFCState *state, size_t samples_read);

void afc_uninit(AFCState *state);

#endif /* AFC_H */
