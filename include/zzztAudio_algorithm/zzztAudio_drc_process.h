#ifndef DRC_H
#define DRC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
	DRC_DETECT_PEAK = 0,
	DRC_DETECT_RMS
} DRCDetectorMode;

typedef struct {
	bool enabled;
	float threshold_db;
} DRCGateConfig;

typedef struct {
	bool enabled;
	float threshold_db;
	float ratio;
	float attack_ms;
	float release_ms;
	float knee_db;
	float range_db;
} DRCStageConfig;

typedef struct {
	bool enabled;
	float threshold_db;
	float attack_ms;
	float release_ms;
} DRCLimiterConfig;

typedef struct {
	int sample_rate;
	int frame_ms;
	int channel_count;
	bool bypass;
	size_t frame_samples;
	DRCDetectorMode detector_mode;
	bool stereo_link;
	DRCGateConfig gate;
	DRCStageConfig expander;
	DRCStageConfig compressor;
	DRCLimiterConfig limiter;
	bool makeup_enable;
	float makeup_gain_db;
} DRCConfig;

struct DRCRuntime;

typedef struct DRCState {
	DRCConfig config;
	int16_t *pcm_frame;
	float *work_frame;
	struct DRCRuntime *runtime;
} DRCState;

void drc_config_reset(DRCConfig *config, int sample_rate, int frame_ms);

int drc_config_load_from_file(DRCConfig *config, const char *path);

int drc_init(DRCState *state,
		const DRCConfig *config);

size_t drc_process(DRCState *state, size_t samples_read);

void drc_uninit(DRCState *state);

#endif /* DRC_H */
