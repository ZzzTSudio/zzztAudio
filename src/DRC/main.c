#include "../../include/zzztAudio_algorithm/zzztAudio_drc_process.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DRC_DEFAULT_SAMPLE_RATE 16000
#define DRC_DEFAULT_FRAME_MS 10
#define DRC_DEFAULT_CONFIG "../../audio_param.txt"
#define DRC_DEFAULT_INPUT "../../test/demo_music.pcm"
#define DRC_DEFAULT_OUTPUT "../../test/output_file/drc_output.pcm"
#define DRC_BYPASS_OUTPUT "../../test/output_file/drc_bypass.pcm"

static void drc_print_usage(const char *argv0)
{
	fprintf(stderr, "Usage: %s [--config path] [--input path] [--output path] [--bypass]\n", argv0);
}

int main(int argc, char **argv)
{
	DRCConfig config;
	DRCState state;
	const char *config_path = DRC_DEFAULT_CONFIG;
	const char *input_path = DRC_DEFAULT_INPUT;
	const char *output_path = DRC_DEFAULT_OUTPUT;
	bool bypass = false;
	FILE *input_file = NULL;
	FILE *output_file = NULL;
	size_t total_frame_samples;
	int i;

	drc_config_reset(&config, DRC_DEFAULT_SAMPLE_RATE, DRC_DEFAULT_FRAME_MS);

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
			drc_print_usage(argv[0]);
			return 0;
		} else {
			drc_print_usage(argv[0]);
			return 1;
		}
	}

	if (drc_config_load_from_file(&config, config_path) != 0) {
		fprintf(stderr, "Error: unable to load DRC config from %s.\n", config_path);
		return 1;
	}

	if (bypass) {
		config.bypass = true;
	}

	if (config.bypass && strcmp(output_path, DRC_DEFAULT_OUTPUT) == 0) {
		output_path = DRC_BYPASS_OUTPUT;
	}

	if (drc_init(&state, &config) != 0) {
		fprintf(stderr, "Error: unable to initialize DRC demo.\n");
		return 1;
	}

	input_file = fopen(input_path, "rb");
	if (!input_file) {
		perror("Error: unable to open input PCM");
		drc_uninit(&state);
		return 1;
	}

	output_file = fopen(output_path, "wb");
	if (!output_file) {
		perror("Error: unable to open output PCM");
		fclose(input_file);
		drc_uninit(&state);
		return 1;
	}

	total_frame_samples = state.config.frame_samples * (size_t)state.config.channel_count;
	while (1) {
		size_t samples_read = fread(state.pcm_frame, sizeof(int16_t), total_frame_samples, input_file);
		size_t samples_written;

		if (samples_read == 0) {
			break;
		}

		if (drc_process(&state, samples_read) != samples_read) {
			fprintf(stderr, "Error: DRC processing failed.\n");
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
	drc_uninit(&state);
	return 0;
}
