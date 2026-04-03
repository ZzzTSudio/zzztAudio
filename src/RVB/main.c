#include "../../include/zzztAudio_algorithm/zzztAudio_reverb_process.h"
#include "../../include/zzztAudio_param_load.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RVB_DEFAULT_SAMPLE_RATE 16000
#define RVB_DEFAULT_FRAME_MS 10
#define RVB_DEFAULT_CONFIG "../../audio_param.txt"
#define RVB_DEFAULT_INPUT "../../test/demo_music.pcm"
#define RVB_DEFAULT_OUTPUT "../../test/output_file/rvb_output.pcm"

static void rvb_print_usage(const char *argv0)
{
	fprintf(stderr, "Usage: %s [--config path] [--input path] [--output path] [--ir path] [--mix F] [--bypass]\n",
		argv0);
}

static void rvb_refresh_frame_samples(DemoConvReverbConfig *config)
{
	if (!config) {
		return;
	}
	if (config->sample_rate <= 0 || config->frame_ms <= 0) {
		config->frame_samples = 0U;
		return;
	}
	config->frame_samples = (size_t)config->sample_rate * (size_t)config->frame_ms / 1000U;
	if (config->frame_samples == 0U) {
		config->frame_samples = 1U;
	}
}

static int rvb_equals_ignore_case(const char *a, const char *b)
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

static int rvb_parse_bool_text(const char *text, int *out)
{
	long value;
	char *end = NULL;

	if (!text || !out) {
		return 0;
	}

	value = strtol(text, &end, 10);
	if (end != text) {
		while (end && *end && isspace((unsigned char)*end)) {
			++end;
		}
		if (end && *end == '\0') {
			*out = (value != 0);
			return 1;
		}
	}

	if (rvb_equals_ignore_case(text, "true") || rvb_equals_ignore_case(text, "on") ||
	    rvb_equals_ignore_case(text, "yes")) {
		*out = 1;
		return 1;
	}

	if (rvb_equals_ignore_case(text, "false") || rvb_equals_ignore_case(text, "off") ||
	    rvb_equals_ignore_case(text, "no")) {
		*out = 0;
		return 1;
	}

	return 0;
}

static int rvb_parse_int_text(const char *text, int *out)
{
	char *end = NULL;
	long value;

	if (!text || !out) {
		return 0;
	}

	value = strtol(text, &end, 10);
	if (end == text) {
		return 0;
	}

	while (end && *end && isspace((unsigned char)*end)) {
		++end;
	}

	if (end && *end != '\0') {
		return 0;
	}

	*out = (int)value;
	return 1;
}

static int rvb_parse_float_text(const char *text, float *out)
{
	char *end = NULL;
	float value;

	if (!text || !out) {
		return 0;
	}

	value = strtof(text, &end);
	if (end == text) {
		return 0;
	}

	while (end && *end && isspace((unsigned char)*end)) {
		++end;
	}

	if (end && *end != '\0') {
		return 0;
	}

	*out = value;
	return 1;
}

static int rvb_basic_param_apply(const char *key, const char *value, void *user_data)
{
	DemoConvReverbConfig *config = (DemoConvReverbConfig *)user_data;
	int int_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	if (rvb_equals_ignore_case(key, "SampleRate")) {
		if (!rvb_parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->sample_rate = int_value;
		rvb_refresh_frame_samples(config);
		return 0;
	}

	if (rvb_equals_ignore_case(key, "Channel")) {
		if (!rvb_parse_int_text(value, &int_value) || int_value <= 0 || int_value > 2) {
			return -1;
		}
		config->channel_count = int_value;
		return 0;
	}

	return 0;
}

static int rvb_module_param_apply(const char *key, const char *value, void *user_data)
{
	DemoConvReverbConfig *config = (DemoConvReverbConfig *)user_data;
	int bool_value;
	float float_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	if (rvb_equals_ignore_case(key, "rvb_bypass")) {
		if (!rvb_parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->bypass = bool_value;
		return 0;
	}

	if (rvb_equals_ignore_case(key, "rvb_mix")) {
		if (!rvb_parse_float_text(value, &float_value)) {
			return -1;
		}
		config->mix = float_value;
		return 0;
	}

	if (rvb_equals_ignore_case(key, "rvb_ir_path")) {
		strncpy(config->ir_path, value, sizeof(config->ir_path) - 1U);
		config->ir_path[sizeof(config->ir_path) - 1U] = '\0';
		return 0;
	}

	return 0;
}

static int rvb_config_load_from_file(DemoConvReverbConfig *config, const char *path)
{
	const zzzt_audio_param_binding_t bindings[] = {
	    {"Basic", rvb_basic_param_apply, config},
	    {"RVB", rvb_module_param_apply, config},
	};

	if (!config || !path) {
		return -1;
	}

	return zzzt_audio_param_load_file(path, bindings, sizeof(bindings) / sizeof(bindings[0]));
}

int main(int argc, char **argv)
{
	DemoConvReverbConfig config;
	DemoConvReverbState state;
	const char *config_path = RVB_DEFAULT_CONFIG;
	const char *input_path = RVB_DEFAULT_INPUT;
	const char *output_path = RVB_DEFAULT_OUTPUT;
	const char *ir_path_cli = NULL;
	int bypass_cli = 0;
	int have_mix_cli = 0;
	float mix_cli = 1.0f;
	FILE *input_file = NULL;
	FILE *output_file = NULL;
	size_t total_frame_samples;
	int i;

	demo_conv_reverb_config_reset(&config, RVB_DEFAULT_SAMPLE_RATE, RVB_DEFAULT_FRAME_MS);

	for (i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
			config_path = argv[++i];
		} else if (strcmp(argv[i], "--input") == 0 && i + 1 < argc) {
			input_path = argv[++i];
		} else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) {
			output_path = argv[++i];
		} else if (strcmp(argv[i], "--ir") == 0 && i + 1 < argc) {
			ir_path_cli = argv[++i];
		} else if (strcmp(argv[i], "--bypass") == 0) {
			bypass_cli = 1;
		} else if (strcmp(argv[i], "--mix") == 0 && i + 1 < argc) {
			mix_cli = strtof(argv[++i], NULL);
			have_mix_cli = 1;
		} else if (strcmp(argv[i], "--help") == 0) {
			rvb_print_usage(argv[0]);
			return 0;
		} else {
			rvb_print_usage(argv[0]);
			return 1;
		}
	}

	if (rvb_config_load_from_file(&config, config_path) != 0) {
		fprintf(stderr, "Error: unable to load RVB config from %s.\n", config_path);
		return 1;
	}

	/* 帧长固定 10 ms，与算法契约一致；不由参数表覆盖 */
	config.frame_ms = RVB_DEFAULT_FRAME_MS;
	rvb_refresh_frame_samples(&config);

	if (config.sample_rate <= 0) {
		fprintf(stderr, "Error: [Basic] SampleRate must be > 0 (see %s).\n", config_path);
		return 1;
	}
	if (config.channel_count != 1 && config.channel_count != 2) {
		fprintf(stderr, "Error: RVB demo requires Channel=1 or 2 in [Basic].\n");
		return 1;
	}
	if (config.frame_samples == 0U) {
		fprintf(stderr, "Error: invalid frame length (check [Basic] SampleRate).\n");
		return 1;
	}

	if (bypass_cli) {
		config.bypass = 1;
	}
	if (have_mix_cli) {
		config.mix = mix_cli;
	}
	if (ir_path_cli) {
		strncpy(config.ir_path, ir_path_cli, sizeof(config.ir_path) - 1U);
		config.ir_path[sizeof(config.ir_path) - 1U] = '\0';
	}

	memset(&state, 0, sizeof(state));
	if (demo_conv_reverb_init(&state, &config) != 0) {
		fprintf(stderr, "Error: unable to initialize RVB demo.\n");
		return 1;
	}

	input_file = fopen(input_path, "rb");
	if (!input_file) {
		perror("Error: unable to open input PCM");
		demo_conv_reverb_uninit(&state);
		return 1;
	}

	output_file = fopen(output_path, "wb");
	if (!output_file) {
		perror("Error: unable to open output PCM");
		fclose(input_file);
		demo_conv_reverb_uninit(&state);
		return 1;
	}

	total_frame_samples = state.config.frame_samples * (size_t)state.config.channel_count;
	while (1) {
		size_t samples_read = fread(state.pcm_frame, sizeof(int16_t), total_frame_samples, input_file);
		size_t samples_written;

		if (samples_read == 0) {
			break;
		}

		if (demo_conv_reverb_process(&state, samples_read) != samples_read) {
			fprintf(stderr, "Error: RVB processing failed.\n");
			break;
		}

		samples_written = fwrite(state.pcm_frame, sizeof(int16_t), samples_read, output_file);
		if (samples_written != samples_read) {
			fprintf(stderr, "Error: failed to write PCM output.\n");
			break;
		}

		if (samples_read < total_frame_samples) {
			break;
		}
	}

	fclose(output_file);
	fclose(input_file);
	demo_conv_reverb_uninit(&state);
	return 0;
}
