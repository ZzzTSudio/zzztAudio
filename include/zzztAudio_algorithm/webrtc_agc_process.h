#ifndef AGC_H
#define AGC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
	AGC_MODE_UNCHANGED = 0,
	AGC_MODE_ADAPTIVE_ANALOG = 1,
	AGC_MODE_ADAPTIVE_DIGITAL = 2,
	AGC_MODE_FIXED_DIGITAL = 3
} AGCMode;

typedef struct {
	int sample_rate;
	int frame_ms;
	int channel_count;
	bool bypass;
	size_t frame_samples;
	AGCMode mode;
	int target_level_dbfs;
	int compression_gain_db;
	bool limiter_enable;
} AGCConfig;

struct AGCRuntime;

typedef struct AGCState {
	AGCConfig config;
	int16_t *pcm_frame;
	float *work_frame;
	struct AGCRuntime *runtime;
} AGCState;

void agc_config_reset(AGCConfig *config, int sample_rate, int frame_ms);

int agc_config_load_from_file(AGCConfig *config, const char *path);

int agc_init(AGCState *state,
		const AGCConfig *config);

size_t agc_process(AGCState *state, size_t samples_read);

void agc_uninit(AGCState *state);

#endif /* AGC_H */
