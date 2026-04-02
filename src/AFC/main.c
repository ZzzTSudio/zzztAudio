#include "../../include/zzztAudio_algorithm/zzztAudio_afc_process.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AFC_DEFAULT_SAMPLE_RATE 16000
#define AFC_DEFAULT_CHANNEL_COUNT 1
#define AFC_DEFAULT_CONFIG "../../audio_param.txt"
#define AFC_DEFAULT_INPUT "../../test/demo_music.pcm"
#define AFC_DEFAULT_OUTPUT "../../test/output_file/afc_output.pcm"
#define AFC_BYPASS_OUTPUT "../../test/output_file/afc_bypass.pcm"

static void afc_print_usage(const char *prog)
{
	fprintf(stderr, "Usage: %s [--config path] [--input path] [--output path] [--bypass]\n", prog);
}

int main(int argc, char **argv)
{
	AFCConfig config;
	AFCState state;
	const char *config_path = AFC_DEFAULT_CONFIG;
	const char *input_path = AFC_DEFAULT_INPUT;
	const char *output_path = AFC_DEFAULT_OUTPUT;
	bool bypass = false;
	FILE *input_file = NULL;
	FILE *output_file = NULL;
	int16_t *frame_buffer = NULL;
	size_t frame_samples;
	int i;

	afc_config_reset(&config, AFC_DEFAULT_SAMPLE_RATE, AFC_DEFAULT_CHANNEL_COUNT);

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
			afc_print_usage(argv[0]);
			return 0;
		} else {
			afc_print_usage(argv[0]);
			return 1;
		}
	}

	if (afc_config_load_from_file(&config, config_path) != 0) {
		fprintf(stderr, "Error: unable to load AFC config from %s.\n", config_path);
		return 1;
	}

	if (bypass) {
		config.bypass = true;
	}

	if (config.bypass && strcmp(output_path, AFC_DEFAULT_OUTPUT) == 0) {
		output_path = AFC_BYPASS_OUTPUT;
	}

	if (afc_init(&state, &config) != 0) {
		fprintf(stderr, "Error: unable to initialize AFC demo.\n");
		return 1;
	}

	input_file = fopen(input_path, "rb");
	if (!input_file) {
		perror("Error: unable to open input PCM");
		afc_uninit(&state);
		return 1;
	}

	output_file = fopen(output_path, "wb");
	if (!output_file) {
		perror("Error: unable to open output PCM");
		fclose(input_file);
		afc_uninit(&state);
		return 1;
	}

	frame_samples = state.config.frame_samples;
	frame_buffer = (int16_t *)malloc(frame_samples * sizeof(int16_t));
	if (!frame_buffer) {
		fprintf(stderr, "Error: failed to allocate AFC frame buffer.\n");
		afc_uninit(&state);
		return 1;
	}
	while (1) {
		size_t samples_read = fread(frame_buffer, sizeof(int16_t), frame_samples, input_file);
		size_t samples_written;

		if (samples_read == 0) {
			break;
		}

		if (bypass) {
			/* pass through */
		} else {
			if (samples_read < frame_samples) {
				memset(frame_buffer + samples_read, 0, (frame_samples - samples_read) * sizeof(int16_t));
			}
			if (afc_process_frame(&state, frame_buffer, frame_samples, 1) != 0) {
				fprintf(stderr, "Error: AFC processing failed.\n");
				break;
			}
		}

		if (bypass == false && samples_read < frame_samples) {
			/* processed padded tail, keep original length on output */
		}

		samples_written = fwrite(frame_buffer, sizeof(int16_t), samples_read, output_file);
		if (samples_written != samples_read) {
			fprintf(stderr, "Error: failed to write PCM output.\n");
			break;
		}

		if (samples_read < frame_samples) {
			break;
		}
	}

	fclose(output_file);
	fclose(input_file);
	free(frame_buffer);
	afc_uninit(&state);
	return 0;
}
