#include "../../include/zzztAudio_algorithm/zzztAudio_td_process.h"
#include "../../include/zzztAudio_param_load.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define TD_DEFAULT_SAMPLE_RATE 16000
#define TD_DEFAULT_FRAME_MS 10
#define TD_EPSILON 1e-12f

typedef struct {
	float coeff;
	float s_prev;
	float s_prev2;
} TDRuntimeTone;

struct TDRuntime {
	size_t frame_samples;
	size_t frame_index;
	float *window;
	TDRuntimeTone tone1;
	TDRuntimeTone tone2;
	bool last_reported_detected;
};

static float clamp_float(float value, float min_value, float max_value)
{
	if (value < min_value) {
		return min_value;
	}
	if (value > max_value) {
		return max_value;
	}
	return value;
}

static int equals_ignore_case(const char *a, const char *b)
{
	while (a && b && *a && *b) {
		unsigned char ca = (unsigned char)tolower((unsigned char)*a);
		unsigned char cb = (unsigned char)tolower((unsigned char)*b);
		if (ca != cb) {
			return 0;
		}
		++a;
		++b;
	}
	return a && b && *a == '\0' && *b == '\0';
}

static bool parse_bool_text(const char *text, bool *out)
{
	char *end = NULL;
	long value;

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

static bool parse_float_text(const char *text, float *out)
{
	char *end = NULL;
	double value;

	if (!text || !out) {
		return false;
	}

	value = strtod(text, &end);
	if (end == text) {
		return false;
	}

	while (end && *end && isspace((unsigned char)*end)) {
		++end;
	}

	if (end && *end != '\0') {
		return false;
	}

	*out = (float)value;
	return true;
}

static int parse_mode(const char *value, TDMode *mode)
{
	if (!value || !mode) {
		return -1;
	}

	if (equals_ignore_case(value, "single") || equals_ignore_case(value, "one")) {
		*mode = TD_MODE_SINGLE;
		return 0;
	}

	if (equals_ignore_case(value, "dual") || equals_ignore_case(value, "double") || equals_ignore_case(value, "pair")) {
		*mode = TD_MODE_DUAL;
		return 0;
	}

	return -1;
}

static float goertzel_power(const TDRuntimeTone *tone, const int16_t *samples, const float *window, size_t frame_samples)
{
	float s_prev = 0.0f;
	float s_prev2 = 0.0f;
	size_t i;

	for (i = 0; i < frame_samples; ++i) {
		float x = (float)samples[i] / 32768.0f;
		if (window) {
			x *= window[i];
		}
		{
			float s = x + tone->coeff * s_prev - s_prev2;
			s_prev2 = s_prev;
			s_prev = s;
		}
	}

	return fmaxf(s_prev2 * s_prev2 + s_prev * s_prev - tone->coeff * s_prev2 * s_prev, 0.0f);
}

static void td_runtime_free(TDRuntime *runtime)
{
	if (!runtime) {
		return;
	}

	free(runtime->window);
	free(runtime);
}

static float tone_dbfs(const TDRuntimeTone *tone, const int16_t *samples, const float *window, size_t frame_samples)
{
	float power = goertzel_power(tone, samples, window, frame_samples);
	float magnitude = sqrtf(power);
	float normalized_amplitude = (2.0f * magnitude) / (float)frame_samples;

	return 20.0f * log10f(normalized_amplitude + TD_EPSILON);
}

static void td_config_normalize(TDConfig *config)
{
	if (!config) {
		return;
	}

	if (config->sample_rate <= 0) {
		config->sample_rate = TD_DEFAULT_SAMPLE_RATE;
	}

	if (config->frame_ms <= 0) {
		config->frame_ms = TD_DEFAULT_FRAME_MS;
	}

	if (config->channel_count <= 0) {
		config->channel_count = 1;
	}

	if (config->confirm_frames <= 0) {
		config->confirm_frames = 3;
	}

	if (config->release_frames <= 0) {
		config->release_frames = 2;
	}

	if (config->tone1_hz <= 0.0f) {
		config->tone1_hz = 479.0f;
	}

	if (config->tone2_hz <= 0.0f) {
		config->tone2_hz = 620.0f;
	}

	config->threshold_dbfs = clamp_float(config->threshold_dbfs, -120.0f, 0.0f);
}

void td_config_reset(TDConfig *config, int sample_rate, int frame_ms)
{
	if (!config) {
		return;
	}

	memset(config, 0, sizeof(*config));
	config->sample_rate = sample_rate;
	config->frame_ms = frame_ms;
	config->channel_count = 1;
	config->mode = TD_MODE_DUAL;
	config->tone1_hz = 479.0f;
	config->tone2_hz = 620.0f;
	config->threshold_dbfs = -20.0f;
	config->confirm_frames = 3;
	config->release_frames = 2;
	td_config_normalize(config);
}

static int td_runtime_create(TDRuntime **runtime_out, const TDConfig *config)
{
	TDRuntime *runtime;
	float sample_rate = (float)config->sample_rate;

	runtime = (TDRuntime *)calloc(1, sizeof(*runtime));
	if (!runtime) {
		return -1;
	}

	runtime->frame_samples = (size_t)config->sample_rate * (size_t)config->frame_ms / 1000U;
	if (runtime->frame_samples == 0) {
		free(runtime);
		return -1;
	}

	runtime->window = (float *)malloc(sizeof(float) * runtime->frame_samples);
	if (!runtime->window) {
		free(runtime);
		return -1;
	}

	if (runtime->frame_samples == 1) {
		runtime->window[0] = 1.0f;
	} else {
		for (size_t i = 0; i < runtime->frame_samples; ++i) {
			runtime->window[i] = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * (float)i / (float)(runtime->frame_samples - 1));
		}
	}

	runtime->tone1.coeff = 2.0f * cosf(2.0f * (float)M_PI * config->tone1_hz / sample_rate);
	runtime->tone2.coeff = 2.0f * cosf(2.0f * (float)M_PI * config->tone2_hz / sample_rate);
	runtime->frame_index = 0;
	runtime->last_reported_detected = false;

	*runtime_out = runtime;
	return 0;
}

int td_basic_param_apply(const char *key, const char *value, void *user_data)
{
	TDConfig *config = (TDConfig *)user_data;
	int int_value;

	if (!config || !key || !value) {
		return -1;
	}

	if (strcmp(key, "SampleRate") == 0) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->sample_rate = int_value;
		td_config_normalize(config);
		return 0;
	}

	if (strcmp(key, "FrameMs") == 0) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->frame_ms = int_value;
		td_config_normalize(config);
		return 0;
	}

	if (strcmp(key, "Channel") == 0) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->channel_count = int_value;
		td_config_normalize(config);
		return 0;
	}

	return 0;
}

int td_section_param_apply(const char *key, const char *value, void *user_data)
{
	TDConfig *config = (TDConfig *)user_data;
	bool bool_value;
	int int_value;
	float float_value;

	if (!config || !key || !value) {
		return -1;
	}

	if (equals_ignore_case(key, "td_bypass")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->bypass = bool_value;
		return 0;
	}

	if (equals_ignore_case(key, "td_mode")) {
		if (parse_mode(value, &config->mode) != 0) {
			return -1;
		}
		return 0;
	}

	if (equals_ignore_case(key, "td_tone1_freq")) {
		if (!parse_float_text(value, &float_value) || float_value <= 0.0f) {
			return -1;
		}
		config->tone1_hz = float_value;
		td_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "td_tone2_freq")) {
		if (!parse_float_text(value, &float_value) || float_value <= 0.0f) {
			return -1;
		}
		config->tone2_hz = float_value;
		td_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "td_threshold_db") || equals_ignore_case(key, "td_threshold_dbfs")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		config->threshold_dbfs = float_value;
		td_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "td_confirm_frames")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->confirm_frames = int_value;
		return 0;
	}

	if (equals_ignore_case(key, "td_release_frames")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->release_frames = int_value;
		return 0;
	}

	return 0;
}

int td_prepare(TDState *state, const TDConfig *config)
{
	if (!state || !config) {
		return -1;
	}

	memset(state, 0, sizeof(*state));
	state->config = *config;
	td_config_normalize(&state->config);

	if (state->config.channel_count != 1) {
		fprintf(stderr, "Error: TD currently supports mono input only.\n");
		return -1;
	}

	if (td_runtime_create(&state->runtime, &state->config) != 0) {
		return -1;
	}

	state->frame_buffer = (int16_t *)malloc(sizeof(int16_t) * state->runtime->frame_samples);
	if (!state->frame_buffer) {
		td_uninit(state);
		return -1;
	}

	return 0;
}

int td_config_load_from_file(TDConfig *config, const char *path)
{
	const zzzt_audio_param_binding_t bindings[] = {
		{"Basic", td_basic_param_apply, config},
		{"TD", td_section_param_apply, config},
	};

	if (!config || !path) {
		return -1;
	}

	return zzzt_audio_param_load_file(path, bindings, sizeof(bindings) / sizeof(bindings[0]));
}

int td_init(TDState *state, const TDConfig *config)
{
	if (!state || !config) {
		return -1;
	}

	if (td_prepare(state, config) != 0) {
		return -1;
	}

	return 0;
}

void td_uninit(TDState *state)
{
	if (!state) {
		return;
	}

	free(state->frame_buffer);
	state->frame_buffer = NULL;
	td_runtime_free(state->runtime);
	state->runtime = NULL;
}

int td_process_frame(TDState *state, int16_t *buffer, size_t frame_samples, size_t channels)
{
	int detected;
	float tone1_dbfs;
	float tone2_dbfs;

	if (!state || !state->runtime || !buffer || frame_samples == 0 || channels == 0) {
		return -1;
	}

	if (channels != 1 || frame_samples != state->runtime->frame_samples) {
		return -1;
	}

	if (state->config.bypass) {
		return 0;
	}

	state->runtime->frame_index++;
	tone1_dbfs = tone_dbfs(&state->runtime->tone1, buffer, state->runtime->window, frame_samples);
	if (state->config.mode == TD_MODE_SINGLE) {
		detected = tone1_dbfs >= state->config.threshold_dbfs;
		tone2_dbfs = -120.0f;
	} else {
		tone2_dbfs = tone_dbfs(&state->runtime->tone2, buffer, state->runtime->window, frame_samples);
		detected = tone1_dbfs >= state->config.threshold_dbfs && tone2_dbfs >= state->config.threshold_dbfs;
	}

	if (detected && !state->runtime->last_reported_detected) {
		fprintf(stderr,
			"TD frame %zu: tone1=%.1fHz tone2=%.1fHz result=true\n",
			state->runtime->frame_index,
			state->config.tone1_hz,
			state->config.tone2_hz);
		state->runtime->last_reported_detected = detected;
	} else if (!detected) {
		state->runtime->last_reported_detected = false;
	}

	return 0;
}

size_t td_process(TDState *state, size_t samples_read)
{
	if (!state || !state->runtime || !state->frame_buffer) {
		return 0;
	}

	if (samples_read == 0) {
		return 0;
	}

	if (state->config.bypass) {
		return samples_read;
	}

	if (samples_read < state->runtime->frame_samples) {
		memset(state->frame_buffer + samples_read, 0, (state->runtime->frame_samples - samples_read) * sizeof(int16_t));
	}

	if (td_process_frame(state, state->frame_buffer, state->runtime->frame_samples, (size_t)state->config.channel_count) != 0) {
		return 0;
	}

	return samples_read;
}
