#include "../../../include/zzztAudio_algorithm/rnnoise_ns_process.h"
#include "../../../include/zzztAudio_param_load.h"

#include "rnnoise_16k/include/rnnoise.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define NS_DEFAULT_SAMPLE_RATE 16000
#define NS_DEFAULT_FRAME_MS 10
#define NS_FRAME_SAMPLES 160

struct NSRuntime {
	DenoiseState *rnnoise_state;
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

static void ns_config_normalize(NSConfig *config)
{
	if (!config) {
		return;
	}

	if (config->sample_rate <= 0) {
		config->sample_rate = NS_DEFAULT_SAMPLE_RATE;
	}

	if (config->frame_ms <= 0) {
		config->frame_ms = NS_DEFAULT_FRAME_MS;
	}

	if (config->channel_count <= 0) {
		config->channel_count = 1;
	}

	config->frame_samples = (size_t)((config->sample_rate * config->frame_ms) / 1000);
}

static int ns_basic_param_apply(const char *key, const char *value, void *user_data)
{
	NSConfig *config;
	int int_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	config = (NSConfig *)user_data;
	if (equals_ignore_case(key, "SampleRate")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->sample_rate = int_value;
		ns_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "Channel")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->channel_count = int_value;
		ns_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "FrameMs")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->frame_ms = int_value;
		ns_config_normalize(config);
		return 0;
	}

	return 0;
}

static int ns_ns_param_apply(const char *key, const char *value, void *user_data)
{
	NSConfig *config;
	bool bool_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	config = (NSConfig *)user_data;
	if (equals_ignore_case(key, "ns_enable")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
				return 0;
	}

	if (equals_ignore_case(key, "ns_bypass")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->bypass = bool_value;
		return 0;
	}

	return 0;
}

void ns_config_reset(NSConfig *config, int sample_rate, int frame_ms)
{
	if (!config) {
		return;
	}

	memset(config, 0, sizeof(*config));
	config->sample_rate = sample_rate;
	config->frame_ms = frame_ms;
	config->channel_count = 1;
		config->bypass = false;
	ns_config_normalize(config);
}

static struct NSRuntime *ns_runtime_create(void)
{
	struct NSRuntime *runtime = (struct NSRuntime *)calloc(1, sizeof(*runtime));

	if (!runtime) {
		return NULL;
	}

	runtime->rnnoise_state = rnnoise_create();
	if (!runtime->rnnoise_state) {
		free(runtime);
		return NULL;
	}

	return runtime;
}

static void ns_runtime_free(struct NSRuntime *runtime)
{
	if (!runtime) {
		return;
	}

	if (runtime->rnnoise_state) {
		rnnoise_destroy(runtime->rnnoise_state);
		runtime->rnnoise_state = NULL;
	}

	free(runtime);
}

static int16_t float_to_int16(double value)
{
	double scaled = fmax(-1.0, fmin(1.0, value)) * 32767.0;

	if (scaled >= 0.0) {
		return (int16_t)(scaled + 0.5);
	}

	return (int16_t)(scaled - 0.5);
}

int ns_config_load_from_file(NSConfig *config, const char *path)
{
	const zzzt_audio_param_binding_t bindings[] = {
		{"Basic", ns_basic_param_apply, config},
		{"NS", ns_ns_param_apply, config},
	};

	if (!config || !path) {
		return -1;
	}

	return zzzt_audio_param_load_file(path, bindings, sizeof(bindings) / sizeof(bindings[0]));
}

int ns_init(NSState *state,
		const NSConfig *config)
{
	if (!state || !config) {
		return -1;
	}

	memset(state, 0, sizeof(*state));
	state->config = *config;
	ns_config_normalize(&state->config);

	if (state->config.sample_rate != NS_DEFAULT_SAMPLE_RATE || state->config.frame_samples != NS_FRAME_SAMPLES) {
		fprintf(stderr, "Error: RNNoise demo only supports 16 kHz / 10 ms frames.\n");
		return -1;
	}

	state->pcm_frame = (int16_t *)malloc(NS_FRAME_SAMPLES * sizeof(int16_t));
	state->work_frame = (float *)malloc(NS_FRAME_SAMPLES * sizeof(float));
	if (!state->pcm_frame || !state->work_frame) {
		ns_uninit(state);
		return -1;
	}

	state->runtime = ns_runtime_create();
	if (!state->runtime) {
		ns_uninit(state);
		return -1;
	}

	return 0;
}

void ns_uninit(NSState *state)
{
	if (!state) {
		return;
	}

	free(state->pcm_frame);
	free(state->work_frame);
	state->pcm_frame = NULL;
	state->work_frame = NULL;
	ns_runtime_free(state->runtime);
	state->runtime = NULL;
}

size_t ns_process(NSState *state, size_t samples_read)
{
	int i;

	if (!state || !state->runtime || !state->pcm_frame || !state->work_frame) {
		return 0;
	}

	if (samples_read == 0) {
		return 0;
	}

	if (state->config.bypass) {
		return samples_read;
	}

	if (samples_read < NS_FRAME_SAMPLES) {
		memset(state->pcm_frame + samples_read, 0, (NS_FRAME_SAMPLES - samples_read) * sizeof(int16_t));
	}

	for (i = 0; i < NS_FRAME_SAMPLES; ++i) {
		state->work_frame[i] = (float)state->pcm_frame[i];
	}

	rnnoise_process_frame(state->runtime->rnnoise_state, state->work_frame, state->work_frame);

	for (i = 0; i < (int)samples_read; ++i) {
		state->pcm_frame[i] = float_to_int16(state->work_frame[i] / 32768.0);
	}

	return samples_read;
}
