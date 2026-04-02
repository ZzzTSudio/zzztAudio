#include "../../../include/zzztAudio_algorithm/webrtc_agc_process.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AGC_DEFAULT_SAMPLE_RATE 16000
#define AGC_DEFAULT_FRAME_MS 10
#define AGC_DEFAULT_CONFIG "../../../audio_param.txt"
#define AGC_DEFAULT_INPUT "../../../test/demo_music.pcm"
#define AGC_DEFAULT_OUTPUT "../../../test/output_file/agc_output.pcm"
#define AGC_BYPASS_OUTPUT "../../../test/output_file/agc_bypass.pcm"
#define AGC_FRAME_SAMPLES 160

static void agc_print_usage(const char *argv0)
{
	fprintf(stderr, "Usage: %s [--config path] [--input path] [--output path] [--bypass]\n", argv0);
}

int main(int argc, char **argv)
{
	AGCConfig config;
	AGCState state;
	const char *config_path = AGC_DEFAULT_CONFIG;
	const char *input_path = AGC_DEFAULT_INPUT;
	const char *output_path = AGC_DEFAULT_OUTPUT;
	FILE *input_file = NULL;
	FILE *output_file = NULL;
	bool bypass = false;
	int i;

	agc_config_reset(&config, AGC_DEFAULT_SAMPLE_RATE, AGC_DEFAULT_FRAME_MS);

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
			agc_print_usage(argv[0]);
			return 0;
		} else {
			agc_print_usage(argv[0]);
			return 1;
		}
	}

	if (agc_config_load_from_file(&config, config_path) != 0) {
		fprintf(stderr, "Error: unable to load AGC config from %s.\n", config_path);
		return 1;
	}

	if (bypass) {
		config.bypass = true;
	}

	if (config.bypass && strcmp(output_path, AGC_DEFAULT_OUTPUT) == 0) {
		output_path = AGC_BYPASS_OUTPUT;
	}

	if (agc_init(&state, &config) != 0) {
		fprintf(stderr, "Error: unable to initialize AGC demo.\n");
		return 1;
	}

	input_file = fopen(input_path, "rb");
	if (!input_file) {
		perror("Error: unable to open input PCM");
		agc_uninit(&state);
		return 1;
	}

	output_file = fopen(output_path, "wb");
	if (!output_file) {
		perror("Error: unable to open output PCM");
		fclose(input_file);
		agc_uninit(&state);
		return 1;
	}

	while (1) {
		size_t samples_read = fread(state.pcm_frame, sizeof(int16_t), AGC_FRAME_SAMPLES, input_file);
		size_t samples_written;

		if (samples_read == 0) {
			break;
		}

		if (agc_process(&state, samples_read) != samples_read) {
			fprintf(stderr, "Error: AGC processing failed.\n");
			break;
		}

		samples_written = fwrite(state.pcm_frame, sizeof(int16_t), samples_read, output_file);
		if (samples_written != samples_read) {
			fprintf(stderr, "Error: failed to write PCM output.\n");
			break;
		}

		if (samples_read < AGC_FRAME_SAMPLES) {
			break;
		}
	}

	fclose(output_file);
	fclose(input_file);
	agc_uninit(&state);
	return 0;
}
