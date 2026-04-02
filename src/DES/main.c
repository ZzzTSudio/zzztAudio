#include "../../include/zzztAudio_algorithm/zzztAudio_des_process.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DES_DEFAULT_CONFIG "../../audio_param.txt"
#define DES_DEFAULT_INPUT "../../test/demo_vcdee.pcm"
#define DES_DEFAULT_OUTPUT "../../test/output_file/des_output.pcm"
#define DES_BYPASS_OUTPUT "../../test/output_file/des_bypass.pcm"

static void des_print_usage(const char *argv0)
{
	fprintf(stderr,
		"Usage: %s [--config path] [--input path] [--output path] [--bypass] [--help]\n",
		argv0);
	fprintf(stderr,
		"  [Basic]: SampleRate, Channel (帧长固定 10 ms). [DES]: des_* , des_bypass.\n");
}

int main(int argc, char **argv)
{
	DESConfig config;
	DESState state;
	const char *config_path = DES_DEFAULT_CONFIG;
	const char *input_path = DES_DEFAULT_INPUT;
	const char *output_path = DES_DEFAULT_OUTPUT;
	bool bypass_cli = false;
	FILE *input_file = NULL;
	FILE *output_file = NULL;
	size_t total_frame_samples;
	int i;

	des_config_reset(&config, 16000);

	for (i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
			config_path = argv[++i];
		} else if (strcmp(argv[i], "--input") == 0 && i + 1 < argc) {
			input_path = argv[++i];
		} else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) {
			output_path = argv[++i];
		} else if (strcmp(argv[i], "--bypass") == 0) {
			bypass_cli = true;
		} else if (strcmp(argv[i], "--help") == 0) {
			des_print_usage(argv[0]);
			return 0;
		} else {
			des_print_usage(argv[0]);
			return 1;
		}
	}

	if (des_config_load_from_file(&config, config_path) != 0) {
		fprintf(stderr, "Error: unable to load DES config from %s.\n",
			config_path);
		return 1;
	}

	if (bypass_cli) {
		config.bypass = true;
	}

	if (config.bypass &&
	    strcmp(output_path, DES_DEFAULT_OUTPUT) == 0) {
		output_path = DES_BYPASS_OUTPUT;
	}

	if (config.channel_count != 1 && config.channel_count != 2) {
		fprintf(stderr, "Error: Channel must be 1 or 2.\n");
		return 1;
	}

	total_frame_samples = des_frame_total_samples(&config);
	if (total_frame_samples == 0) {
		fprintf(stderr, "Error: invalid frame size (sample rate / frame ms).\n");
		return 1;
	}

	if (des_init(&state, &config) != 0) {
		fprintf(stderr, "Error: unable to initialize DES.\n");
		return 1;
	}

	input_file = fopen(input_path, "rb");
	if (!input_file) {
		perror("Error: unable to open input PCM");
		des_uninit(&state);
		return 1;
	}

	output_file = fopen(output_path, "wb");
	if (!output_file) {
		perror("Error: unable to open output PCM");
		fclose(input_file);
		des_uninit(&state);
		return 1;
	}

	while (1) {
		size_t n = fread(state.pcm_frame, sizeof(int16_t), total_frame_samples,
				 input_file);

		if (n == 0) {
			break;
		}

		if (des_process(&state, n) != n) {
			fprintf(stderr, "Error: DES processing failed.\n");
			break;
		}

		if (fwrite(state.pcm_frame, sizeof(int16_t), n, output_file) != n) {
			fprintf(stderr, "Error: failed to write output.\n");
			break;
		}

		if (n < total_frame_samples) {
			break;
		}
	}

	fclose(output_file);
	fclose(input_file);
	des_uninit(&state);
	return 0;
}
