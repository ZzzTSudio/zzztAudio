#ifndef WEBRTC_NS_H
#define WEBRTC_NS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
	WEBRTC_NS_POLICY_LOW = 0,
	WEBRTC_NS_POLICY_MODERATE = 1,
	WEBRTC_NS_POLICY_HIGH = 2,
	WEBRTC_NS_POLICY_VERY_HIGH = 3
} WebRTCNSPolicy;

typedef struct {
	int sample_rate;
	int frame_ms;
	int channel_count;
	bool bypass;
	size_t frame_samples;
	WebRTCNSPolicy policy;
} WebRTCNSConfig;

struct WebRTCNSRuntime;

typedef struct WebRTCNSState {
	WebRTCNSConfig config;
	int16_t *pcm_frame;
	float *work_frame;
	struct WebRTCNSRuntime *runtime;
} WebRTCNSState;

void webrtc_ns_config_reset(WebRTCNSConfig *config, int sample_rate, int frame_ms);

int webrtc_ns_config_load_from_file(WebRTCNSConfig *config, const char *path);

int webrtc_ns_init(WebRTCNSState *state,
		const WebRTCNSConfig *config);

size_t webrtc_ns_process(WebRTCNSState *state, size_t samples_read);

void webrtc_ns_uninit(WebRTCNSState *state);

#endif /* WEBRTC_NS_H */
