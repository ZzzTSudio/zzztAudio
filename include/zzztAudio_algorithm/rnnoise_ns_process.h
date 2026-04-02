#ifndef NS_H
#define NS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
	int sample_rate;
	int frame_ms;
	int channel_count;
	bool bypass;
	size_t frame_samples;
} NSConfig;

struct NSRuntime;

typedef struct NSState {
	NSConfig config;
	int16_t *pcm_frame;
	float *work_frame;
	struct NSRuntime *runtime;
} NSState;

void ns_config_reset(NSConfig *config, int sample_rate, int frame_ms);

int ns_config_load_from_file(NSConfig *config, const char *path);

int ns_init(NSState *state,
		const NSConfig *config);

size_t ns_process(NSState *state, size_t samples_read);

void ns_uninit(NSState *state);

#endif /* NS_H */
