#ifndef TD_H
#define TD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
	TD_MODE_SINGLE = 0,
	TD_MODE_DUAL = 1,
} TDMode;

typedef struct {
	int sample_rate;
	int frame_ms;
	int channel_count;
	bool bypass;
	TDMode mode;
	float tone1_hz;
	float tone2_hz;
	float threshold_dbfs;
	int confirm_frames;
	int release_frames;
} TDConfig;

typedef struct TDRuntime TDRuntime;

typedef struct TDState {
	TDConfig config;
	TDRuntime *runtime;
	int16_t *frame_buffer;
} TDState;

void td_config_reset(TDConfig *config, int sample_rate, int frame_ms);

int td_prepare(TDState *state, const TDConfig *config);

int td_basic_param_apply(const char *key, const char *value, void *user_data);

int td_section_param_apply(const char *key, const char *value, void *user_data);

int td_config_load_from_file(TDConfig *config, const char *path);

int td_init(TDState *state,
		const TDConfig *config);

int td_process_frame(TDState *state, int16_t *buffer, size_t frame_samples, size_t channels);

size_t td_process(TDState *state, size_t samples_read);

void td_uninit(TDState *state);

#endif /* TD_H */
