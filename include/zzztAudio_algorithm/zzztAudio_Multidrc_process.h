#ifndef MULTI_DYN_H
#define MULTI_DYN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MULTI_DYN_BANDS 5
#define MULTI_DYN_CROSSOVERS 4

typedef struct {
	bool enabled;
	float threshold_db;
	float ratio;
	float gain_db;
} MultiDynBandConfig;

typedef struct {
	int sample_rate;
	int frame_ms;
	int channel_count;
	bool bypass;
	size_t frame_samples;
	float crossover_hz[MULTI_DYN_CROSSOVERS];
	float attack_ms;
	float release_ms;
	MultiDynBandConfig bands[MULTI_DYN_BANDS];
} MultiDynConfig;

typedef struct MultiDynRuntime MultiDynRuntime;

typedef struct MultiDynState {
	MultiDynConfig config;
	MultiDynRuntime *runtime;
	int16_t *pcm_frame;
} MultiDynState;

void multidyn_config_reset(MultiDynConfig *config, int sample_rate, int frame_ms);

int multidyn_prepare(MultiDynState *state, const MultiDynConfig *config);

int multidyn_basic_param_apply(const char *key, const char *value, void *user_data);

int multidyn_section_param_apply(const char *key, const char *value, void *user_data);

int multidyn_init(MultiDynState *state, const MultiDynConfig *config);

int multidyn_process_frame(MultiDynState *state, int16_t *buffer, size_t frame_samples, size_t channels);

size_t multidyn_process(MultiDynState *state, size_t samples_read);

void multidyn_uninit(MultiDynState *state);

#endif /* MULTI_DYN_H */
