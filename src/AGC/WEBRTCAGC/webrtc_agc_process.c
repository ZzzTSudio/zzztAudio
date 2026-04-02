#include "../../../include/zzztAudio_algorithm/webrtc_agc_process.h"
#include "../../../include/zzztAudio_param_load.h"

#include "WebRTCAGC-master/agc.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AGC_DEFAULT_SAMPLE_RATE 16000
#define AGC_DEFAULT_FRAME_MS 10
#define AGC_FRAME_SAMPLES 160

struct AGCRuntime {
	void *agc_instance;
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

static void agc_config_normalize(AGCConfig *config)
{
	if (!config) {
		return;
	}

	if (config->sample_rate <= 0) {
		config->sample_rate = AGC_DEFAULT_SAMPLE_RATE;
	}

	if (config->frame_ms <= 0) {
		config->frame_ms = AGC_DEFAULT_FRAME_MS;
	}

	if (config->channel_count <= 0) {
		config->channel_count = 1;
	}

	config->frame_samples = (size_t)((config->sample_rate * config->frame_ms) / 1000);
}

void agc_config_reset(AGCConfig *config, int sample_rate, int frame_ms)
{
	if (!config) {
		return;
	}

	memset(config, 0, sizeof(*config));
	config->sample_rate = sample_rate;
	config->frame_ms = frame_ms;
	config->channel_count = 1;
		config->bypass = false;
	config->mode = AGC_MODE_ADAPTIVE_DIGITAL;
	config->target_level_dbfs = 3;
	config->compression_gain_db = 9;
	config->limiter_enable = true;
	agc_config_normalize(config);
}

static int agc_basic_param_apply(const char *key, const char *value, void *user_data)
{
	AGCConfig *config;
	int int_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	config = (AGCConfig *)user_data;
	if (equals_ignore_case(key, "SampleRate")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->sample_rate = int_value;
		agc_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "Channel")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->channel_count = int_value;
		agc_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "FrameMs")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->frame_ms = int_value;
		agc_config_normalize(config);
		return 0;
	}

	return 0;
}

static int agc_mode_from_text(const char *text, AGCMode *mode)
{
	int int_value;

	if (!text || !mode) {
		return false;
	}

	if (parse_int_text(text, &int_value)) {
		if (int_value < AGC_MODE_UNCHANGED || int_value > AGC_MODE_FIXED_DIGITAL) {
			return false;
		}
		*mode = (AGCMode)int_value;
		return true;
	}

	if (equals_ignore_case(text, "unchanged")) {
		*mode = AGC_MODE_UNCHANGED;
		return true;
	}

	if (equals_ignore_case(text, "adaptive_analog")) {
		*mode = AGC_MODE_ADAPTIVE_ANALOG;
		return true;
	}

	if (equals_ignore_case(text, "adaptive_digital")) {
		*mode = AGC_MODE_ADAPTIVE_DIGITAL;
		return true;
	}

	if (equals_ignore_case(text, "fixed_digital")) {
		*mode = AGC_MODE_FIXED_DIGITAL;
		return true;
	}

	return false;
}

static int agc_agc_param_apply(const char *key, const char *value, void *user_data)
{
	AGCConfig *config;
	bool bool_value;
	int int_value;
	AGCMode mode;

	if (!key || !value || !user_data) {
		return -1;
	}

	config = (AGCConfig *)user_data;
	if (equals_ignore_case(key, "agc_enable")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
				return 0;
	}

	if (equals_ignore_case(key, "agc_bypass")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->bypass = bool_value;
		return 0;
	}

	if (equals_ignore_case(key, "agc_mode")) {
		if (!agc_mode_from_text(value, &mode)) {
			return -1;
		}
		config->mode = mode;
		return 0;
	}

	if (equals_ignore_case(key, "agc_target_level_dbfs")) {
		if (!parse_int_text(value, &int_value)) {
			return -1;
		}
		config->target_level_dbfs = int_value;
		return 0;
	}

	if (equals_ignore_case(key, "agc_compression_gain_db")) {
		if (!parse_int_text(value, &int_value)) {
			return -1;
		}
		config->compression_gain_db = int_value;
		return 0;
	}

	if (equals_ignore_case(key, "agc_limiter_enable")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->limiter_enable = bool_value;
		return 0;
	}

	return 0;
}

static struct AGCRuntime *agc_runtime_create(void)
{
	struct AGCRuntime *runtime = (struct AGCRuntime *)calloc(1, sizeof(*runtime));

	if (!runtime) {
		return NULL;
	}

	runtime->agc_instance = WebRtcAgc_Create();
	if (!runtime->agc_instance) {
		free(runtime);
		return NULL;
	}

	return runtime;
}

static void agc_runtime_free(struct AGCRuntime *runtime)
{
	if (!runtime) {
		return;
	}

	if (runtime->agc_instance) {
		WebRtcAgc_Free(runtime->agc_instance);
		runtime->agc_instance = NULL;
	}

	free(runtime);
}

int agc_config_load_from_file(AGCConfig *config, const char *path)
{
	const zzzt_audio_param_binding_t bindings[] = {
		{"Basic", agc_basic_param_apply, config},
		{"AGC", agc_agc_param_apply, config},
	};

	if (!config || !path) {
		return -1;
	}

	return zzzt_audio_param_load_file(path, bindings, sizeof(bindings) / sizeof(bindings[0]));
}

int agc_init(AGCState *state,
		const AGCConfig *config)
{
	if (!state || !config) {
		return -1;
	}

	memset(state, 0, sizeof(*state));
	state->config = *config;
	agc_config_normalize(&state->config);

	if (state->config.sample_rate != AGC_DEFAULT_SAMPLE_RATE || state->config.frame_samples != AGC_FRAME_SAMPLES) {
		fprintf(stderr, "Error: AGC demo only supports 16 kHz / 10 ms frames.\n");
		return -1;
	}

	state->pcm_frame = (int16_t *)malloc(AGC_FRAME_SAMPLES * sizeof(int16_t));
	state->work_frame = (float *)malloc(AGC_FRAME_SAMPLES * sizeof(float));
	if (!state->pcm_frame || !state->work_frame) {
		agc_uninit(state);
		return -1;
	}

	state->runtime = agc_runtime_create();
	if (!state->runtime) {
		agc_uninit(state);
		return -1;
	}

	{
		WebRtcAgcConfig agc_config;
		int status;
		int minLevel = 0;
		int maxLevel = 255;

		memset(&agc_config, 0, sizeof(agc_config));
		agc_config.compressionGaindB = (int16_t)state->config.compression_gain_db;
		agc_config.limiterEnable = state->config.limiter_enable ? 1 : 0;
		agc_config.targetLevelDbfs = (int16_t)state->config.target_level_dbfs;

		status = WebRtcAgc_Init(state->runtime->agc_instance, minLevel, maxLevel, (int16_t)state->config.mode, (uint32_t)state->config.sample_rate);
		if (status != 0) {
			agc_uninit(state);
			return -1;
		}

		status = WebRtcAgc_set_config(state->runtime->agc_instance, agc_config);
		if (status != 0) {
			agc_uninit(state);
			return -1;
		}
	}

	return 0;
}

void agc_uninit(AGCState *state)
{
	if (!state) {
		return;
	}
	free(state->pcm_frame);
	free(state->work_frame);
	state->pcm_frame = NULL;
	state->work_frame = NULL;
	agc_runtime_free(state->runtime);
	state->runtime = NULL;
}

size_t agc_process(AGCState *state, size_t samples_read)
{
	if (!state || !state->runtime || !state->pcm_frame || !state->work_frame) {
		return 0;
	}

	size_t i;

	if (samples_read == 0) {
		return 0;
	}

	if (state->config.bypass) {
		return samples_read;
	}

	if (samples_read < AGC_FRAME_SAMPLES) {
		memset(state->pcm_frame + samples_read, 0, (AGC_FRAME_SAMPLES - samples_read) * sizeof(int16_t));
	}

	for (i = 0; i < AGC_FRAME_SAMPLES; ++i) {
		state->work_frame[i] = (float)state->pcm_frame[i];
	}

	{
		const int16_t *input = state->pcm_frame;
		int16_t out_buffer[AGC_FRAME_SAMPLES];
		int16_t *output = out_buffer;
		const int16_t *const *input_ptr = &input;
		int16_t *const *output_ptr = &output;
		int16_t inMicLevel = 0;
		int32_t outMicLevel = 0;
		uint8_t saturationWarning = 0;
		int status = WebRtcAgc_Process(state->runtime->agc_instance,
			input_ptr, 1, AGC_FRAME_SAMPLES,
			output_ptr, inMicLevel, &outMicLevel, 0,
			&saturationWarning);

		if (status != 0) {
			return 0;
		}

		memcpy(state->pcm_frame, out_buffer, AGC_FRAME_SAMPLES * sizeof(int16_t));
	}

	return samples_read;
}
