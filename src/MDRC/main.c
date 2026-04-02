#include "../../include/zzztAudio_algorithm/zzztAudio_Multidrc_process.h"
#include "../../include/zzztAudio_param_load.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define MDRC_DEFAULT_SAMPLE_RATE 16000
#define MDRC_DEFAULT_FRAME_MS 10
#define MDRC_DEFAULT_CONFIG "../../audio_param.txt"
#define MDRC_DEFAULT_INPUT "../../test/demo_music.pcm"
#define MDRC_DEFAULT_OUTPUT "../../test/output_file/multidyn_output.pcm"
#define MDRC_BYPASS_OUTPUT "../../test/output_file/multidyn_bypass.pcm"

static void multidyn_print_usage(const char *argv0)
{
	fprintf(stderr, "Usage: %s [--config path] [--input path] [--output path] [--bypass]\n", argv0);
}

int main(int argc, char **argv)
{
	MultiDynConfig config;
	MultiDynState state;

	const char *config_path = MDRC_DEFAULT_CONFIG;
	const char *input_path = MDRC_DEFAULT_INPUT;
	const char *output_path = MDRC_DEFAULT_OUTPUT;
	bool bypass = false;

	FILE *input_file = NULL;
	FILE *output_file = NULL;
	size_t total_frame_samples;
	int i;

	const zzzt_audio_param_binding_t bindings[] = {
		{"Basic", multidyn_basic_param_apply, &config},
		{"MultiDyn", multidyn_section_param_apply, &config},
	};

	multidyn_config_reset(&config, MDRC_DEFAULT_SAMPLE_RATE, MDRC_DEFAULT_FRAME_MS);

	for (i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
			config_path = argv[++i];
		} else if (strcmp(argv[i], "--input") == 0 && i + 1 < argc) {
			input_path = argv[++i];
		} else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) {
			output_path = argv[++i];
		} else if (strcmp(argv[i], "--bypass") == 0) {
			bypass = true;
		} else if (strcmp(argv[i], "--help") == 0) {
			multidyn_print_usage(argv[0]);
			return 0;
		} else {
			multidyn_print_usage(argv[0]);
			return 1;
		}
	}

	if (zzzt_audio_param_load_file(config_path, bindings, sizeof(bindings) / sizeof(bindings[0])) != 0) {
		fprintf(stderr, "Error: unable to load MultiDyn config from %s.\n", config_path);
		return 1;
	}

	if (bypass) {
		config.bypass = true;
	}

	if (config.bypass && strcmp(output_path, MDRC_DEFAULT_OUTPUT) == 0) {
		output_path = MDRC_BYPASS_OUTPUT;
	}

	if (multidyn_init(&state, &config) != 0) {
		fprintf(stderr, "Error: unable to initialize MultiDyn demo.\n");
		return 1;
	}

	input_file = fopen(input_path, "rb");
	if (!input_file) {
		perror("Error: unable to open input PCM");
		multidyn_uninit(&state);
		return 1;
	}

	output_file = fopen(output_path, "wb");
	if (!output_file) {
		perror("Error: unable to open output PCM");
		fclose(input_file);
		multidyn_uninit(&state);
		return 1;
	}

	total_frame_samples = state.config.frame_samples * (size_t)state.config.channel_count;
	while (1) {
		size_t samples_read = fread(state.pcm_frame, sizeof(int16_t), total_frame_samples, input_file);
		size_t samples_written;

		if (samples_read == 0) {
			break;
		}

		if (multidyn_process(&state, samples_read) != samples_read) {
			fprintf(stderr, "Error: MultiDyn processing failed.\n");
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
	multidyn_uninit(&state);
	return 0;
}
