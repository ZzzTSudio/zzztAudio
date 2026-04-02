#ifndef DYN_EQ_H
#define DYN_EQ_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DYN_EQ_MAX_STATIC_SECTIONS 8
#define DYN_EQ_MAX_DYNAMIC_BANDS 8

typedef enum {
	DYN_EQ_FILTER_HIGH_PASS = 0,
	DYN_EQ_FILTER_LOW_PASS,
	DYN_EQ_FILTER_LOW_SHELF,
	DYN_EQ_FILTER_HIGH_SHELF
} DynEQStaticFilterType;

typedef enum {
	DYN_EQ_ORDER_2 = 2,
	DYN_EQ_ORDER_4 = 4,
	DYN_EQ_ORDER_6 = 6
} DynEQOrder;

typedef struct {
	bool enabled;
	DynEQStaticFilterType type;
	float freq_hz;
	float gain_db;
	int order;
} DynEQStaticSection;

typedef struct {
	bool enabled;
	float freq_hz;
	float q;
	float gain_db;
	bool dynamic_enable;
	float dynamic_range_db;
} DynEQDynamicBand;

typedef struct {
	int sample_rate;
	int frame_ms;
	int channel_count;
	size_t frame_samples;
	size_t static_count;
	size_t dynamic_count;
	DynEQStaticSection static_sections[DYN_EQ_MAX_STATIC_SECTIONS];
	DynEQDynamicBand dynamic_bands[DYN_EQ_MAX_DYNAMIC_BANDS];
} DynEQConfig;

struct DynEQRuntime;

typedef struct DynEQState {
	DynEQConfig config;
	int16_t *pcm_frame;
	float *work_frame;
	struct DynEQRuntime *runtime;
} DynEQState;

void dyn_eq_config_reset(DynEQConfig *config, int sample_rate, int frame_ms);

int dyn_eq_config_load_from_file(DynEQConfig *config, const char *path);

int dyn_eq_init(DynEQState *state,
		const DynEQConfig *config);

size_t dyn_eq_process(DynEQState *state, size_t samples_read);

void dyn_eq_uninit(DynEQState *state);

#endif /* DYN_EQ_H */
