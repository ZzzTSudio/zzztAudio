#include "../../../include/zzztAudio_algorithm/webrtc_ns_process.h"
#include "../../../include/zzztAudio_param_load.h"

#include "WebRTC_NS-master/noise_suppression.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WEBRTC_NS_DEFAULT_SAMPLE_RATE 16000
#define WEBRTC_NS_DEFAULT_FRAME_MS 10
#define WEBRTC_NS_FRAME_SAMPLES_8K 80
#define WEBRTC_NS_FRAME_SAMPLES_16K 160

struct WebRTCNSRuntime {
	size_t channel_count;
	NsHandle **handles;
};

static int equals_ignore_case(const char *a, const char *b)
{
	unsigned char ca;
	unsigned char cb;

	if (!a || !b) {
		return 0;
	}

	while (*a && *b) {
		ca = (unsigned char)tolower((unsigned char)*a);
		cb = (unsigned char)tolower((unsigned char)*b);
		if (ca != cb) {
			return 0;
		}
		++a;
		++b;
	}

	return *a == '\0' && *b == '\0';
}

static bool parse_bool_text(const char *text, bool *out)
{
	long value;
	char *end = NULL;

	if (!text || !out) {
		return false;
	}

	value = strtol(text, &end, 10);
	if (end != text) {
		while (end && *end && isspace((unsigned char)*end)) {
			++end;
		}
		if (end && *end == '\0') {
			*out = (value != 0);
			return true;
		}
	}

	if (equals_ignore_case(text, "true") || equals_ignore_case(text, "on") || equals_ignore_case(text, "yes")) {
		*out = true;
		return true;
	}

	if (equals_ignore_case(text, "false") || equals_ignore_case(text, "off") || equals_ignore_case(text, "no")) {
		*out = false;
		return true;
	}

	return false;
}

static bool parse_int_text(const char *text, int *out)
{
	char *end = NULL;
	long value;

	if (!text || !out) {
		return false;
	}

	value = strtol(text, &end, 10);
	if (end == text) {
		return false;
	}

	while (end && *end && isspace((unsigned char)*end)) {
		++end;
	}

	if (end && *end != '\0') {
		return false;
	}

	*out = (int)value;
	return true;
}

static void webrtc_ns_config_normalize(WebRTCNSConfig *config)
{
	if (!config) {
		return;
	}

	if (config->sample_rate <= 0) {
		config->sample_rate = WEBRTC_NS_DEFAULT_SAMPLE_RATE;
	}

	if (config->frame_ms <= 0) {
		config->frame_ms = WEBRTC_NS_DEFAULT_FRAME_MS;
	}

	if (config->channel_count <= 0) {
		config->channel_count = 1;
	}

	config->frame_samples = (size_t)((config->sample_rate * config->frame_ms) / 1000);
}

void webrtc_ns_config_reset(WebRTCNSConfig *config, int sample_rate, int frame_ms)
{
	if (!config) {
		return;
	}

	memset(config, 0, sizeof(*config));
	config->sample_rate = sample_rate;
	config->frame_ms = frame_ms;
	config->channel_count = 1;
		config->bypass = false;
	config->policy = WEBRTC_NS_POLICY_MODERATE;
	webrtc_ns_config_normalize(config);
}

static int webrtc_ns_basic_param_apply(const char *key, const char *value, void *user_data)
{
	WebRTCNSConfig *config;
	int int_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	config = (WebRTCNSConfig *)user_data;
	if (equals_ignore_case(key, "SampleRate")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->sample_rate = int_value;
		webrtc_ns_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "Channel")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->channel_count = int_value;
		webrtc_ns_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "FrameMs")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->frame_ms = int_value;
		webrtc_ns_config_normalize(config);
		return 0;
	}

	return 0;
}

static bool webrtc_ns_policy_from_text(const char *text, WebRTCNSPolicy *policy)
{
	int int_value;

	if (!text || !policy) {
		return false;
	}

	if (parse_int_text(text, &int_value)) {
		if (int_value < WEBRTC_NS_POLICY_LOW || int_value > WEBRTC_NS_POLICY_VERY_HIGH) {
			return false;
		}
		*policy = (WebRTCNSPolicy)int_value;
		return true;
	}

	if (equals_ignore_case(text, "low")) {
		*policy = WEBRTC_NS_POLICY_LOW;
		return true;
	}

	if (equals_ignore_case(text, "moderate") || equals_ignore_case(text, "medium")) {
		*policy = WEBRTC_NS_POLICY_MODERATE;
		return true;
	}

	if (equals_ignore_case(text, "high")) {
		*policy = WEBRTC_NS_POLICY_HIGH;
		return true;
	}

	if (equals_ignore_case(text, "veryhigh") || equals_ignore_case(text, "very_high")) {
		*policy = WEBRTC_NS_POLICY_VERY_HIGH;
		return true;
	}

	return false;
}

static int webrtc_ns_param_apply(const char *key, const char *value, void *user_data)
{
	WebRTCNSConfig *config;
	bool bool_value;
	WebRTCNSPolicy policy;

	if (!key || !value || !user_data) {
		return -1;
	}

	config = (WebRTCNSConfig *)user_data;
	if (equals_ignore_case(key, "webrtc_ns_enable")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
				return 0;
	}

	if (equals_ignore_case(key, "webrtc_ns_bypass")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->bypass = bool_value;
		return 0;
	}

	if (equals_ignore_case(key, "webrtc_ns_policy")) {
		if (!webrtc_ns_policy_from_text(value, &policy)) {
			return -1;
		}
		config->policy = policy;
		return 0;
	}

	return 0;
}

static struct WebRTCNSRuntime *webrtc_ns_runtime_create(const WebRTCNSConfig *config)
{
	struct WebRTCNSRuntime *runtime;
	size_t channel_count;
	size_t i;

	if (!config) {
		return NULL;
	}

	channel_count = (config->channel_count > 0) ? (size_t)config->channel_count : 1;
	runtime = (struct WebRTCNSRuntime *)calloc(1, sizeof(*runtime));
	if (!runtime) {
		return NULL;
	}

	runtime->channel_count = channel_count;
	runtime->handles = (NsHandle **)calloc(channel_count, sizeof(NsHandle *));
	if (!runtime->handles) {
		free(runtime);
		return NULL;
	}

	for (i = 0; i < channel_count; ++i) {
		runtime->handles[i] = WebRtcNs_Create();
		if (!runtime->handles[i]) {
			size_t j;
			for (j = 0; j < i; ++j) {
				WebRtcNs_Free(runtime->handles[j]);
			}
			free(runtime->handles);
			free(runtime);
			return NULL;
		}

		if (WebRtcNs_Init(runtime->handles[i], (uint32_t)config->sample_rate) != 0) {
			size_t j;
			WebRtcNs_Free(runtime->handles[i]);
			for (j = 0; j < i; ++j) {
				WebRtcNs_Free(runtime->handles[j]);
			}
			free(runtime->handles);
			free(runtime);
			return NULL;
		}

		if (WebRtcNs_set_policy(runtime->handles[i], (int)config->policy) != 0) {
			size_t j;
			WebRtcNs_Free(runtime->handles[i]);
			for (j = 0; j < i; ++j) {
				WebRtcNs_Free(runtime->handles[j]);
			}
			free(runtime->handles);
			free(runtime);
			return NULL;
		}
	}

	return runtime;
}

int webrtc_ns_config_load_from_file(WebRTCNSConfig *config, const char *path)
{
	const zzzt_audio_param_binding_t bindings[] = {
		{"Basic", webrtc_ns_basic_param_apply, config},
		{"WebRTCNS", webrtc_ns_param_apply, config},
	};

	if (!config || !path) {
		return -1;
	}

	return zzzt_audio_param_load_file(path, bindings, sizeof(bindings) / sizeof(bindings[0]));
}

int webrtc_ns_init(WebRTCNSState *state,
		const WebRTCNSConfig *config)
{
	if (!state || !config) {
		return -1;
	}

	memset(state, 0, sizeof(*state));
	state->config = *config;
	webrtc_ns_config_normalize(&state->config);

	if (state->config.frame_ms != WEBRTC_NS_DEFAULT_FRAME_MS) {
		fprintf(stderr, "Error: WebRTC NS demo only supports 10 ms frames.\n");
		return -1;
	}

	if (state->config.sample_rate != 8000 && state->config.sample_rate != 16000) {
		fprintf(stderr, "Error: WebRTC NS demo only supports 8 kHz or 16 kHz.\n");
		return -1;
	}

	if (state->config.frame_samples != WEBRTC_NS_FRAME_SAMPLES_8K &&
		state->config.frame_samples != WEBRTC_NS_FRAME_SAMPLES_16K) {
		fprintf(stderr, "Error: WebRTC NS frame size is invalid.\n");
		return -1;
	}

	state->pcm_frame = (int16_t *)malloc(state->config.frame_samples * (size_t)state->config.channel_count * sizeof(int16_t));
	state->work_frame = (float *)malloc(state->config.frame_samples * sizeof(float));
	if (!state->pcm_frame || !state->work_frame) {
		webrtc_ns_uninit(state);
		return -1;
	}

	state->runtime = webrtc_ns_runtime_create(&state->config);
	if (!state->runtime) {
		webrtc_ns_uninit(state);
		return -1;
	}

	return 0;
}

void webrtc_ns_uninit(WebRTCNSState *state)
{
	size_t i;

	if (!state) {
		return;
	}

	free(state->pcm_frame);
	free(state->work_frame);
	state->pcm_frame = NULL;
	state->work_frame = NULL;

	if (state->runtime && state->runtime->handles) {
		for (i = 0; i < state->runtime->channel_count; ++i) {
			if (state->runtime->handles[i]) {
				WebRtcNs_Free(state->runtime->handles[i]);
			}
		}
	}
	if (state->runtime) {
		free(state->runtime->handles);
		free(state->runtime);
	}
	state->runtime = NULL;
}

size_t webrtc_ns_process(WebRTCNSState *state, size_t samples_read)
{
	size_t ch;
	size_t i;

	if (!state || !state->runtime || !state->pcm_frame || !state->work_frame) {
		return 0;
	}

	if (samples_read == 0) {
		return 0;
	}

	if (state->config.bypass) {
		return samples_read;
	}

	if (samples_read < state->config.frame_samples * (size_t)state->config.channel_count) {
		size_t total_frame_samples = state->config.frame_samples * (size_t)state->config.channel_count;
		memset(state->pcm_frame + samples_read, 0, (total_frame_samples - samples_read) * sizeof(int16_t));
	}

	for (ch = 0; ch < (size_t)state->config.channel_count; ++ch) {
		int16_t *frame_buffer = (int16_t *)malloc(state->config.frame_samples * sizeof(int16_t));
		if (!frame_buffer) {
			return 0;
		}

		for (i = 0; i < state->config.frame_samples; ++i) {
			size_t src_index = i * (size_t)state->config.channel_count + ch;
			frame_buffer[i] = state->pcm_frame[src_index];
		}

		WebRtcNs_Analyze(state->runtime->handles[ch], frame_buffer);
		WebRtcNs_Process(state->runtime->handles[ch], (const int16_t *const *)&frame_buffer, 1, &frame_buffer);

		for (i = 0; i < state->config.frame_samples; ++i) {
			size_t dst_index = i * (size_t)state->config.channel_count + ch;
			state->pcm_frame[dst_index] = frame_buffer[i];
		}

		free(frame_buffer);
	}

	return samples_read;
}
