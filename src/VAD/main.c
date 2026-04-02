#include "../../include/zzztAudio_algorithm/silero_VAD_process.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VAD_DEFAULT_SAMPLE_RATE 16000
#define VAD_DEFAULT_FRAME_MS 10
#define VAD_DEFAULT_CONFIG "../../audio_param.txt"
#define VAD_DEFAULT_INPUT "../../test/demo_music.pcm"
#define VAD_DEFAULT_OUTPUT "../../test/output_file/vad_output.pcm"
#define VAD_BYPASS_OUTPUT "../../test/output_file/vad_bypass.pcm"

static void vad_print_usage(const char *prog)
{
	fprintf(stderr, "Usage: %s [--config path] [--input path] [--output path] [--bypass]\n", prog);
}

int main(int argc, char **argv)
{
	VADConfig config;
	VADState state;
	const char *config_path = VAD_DEFAULT_CONFIG;
	const char *input_path = VAD_DEFAULT_INPUT;
	const char *output_path = VAD_DEFAULT_OUTPUT;
	FILE *input_file = NULL;
	FILE *output_file = NULL;
	int16_t *frame_buffer = NULL;
	size_t frame_samples;
	size_t total_frame_samples;
	bool bypass = false;
	int i;

	vad_config_reset(&config, VAD_DEFAULT_SAMPLE_RATE, VAD_DEFAULT_FRAME_MS);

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
			vad_print_usage(argv[0]);
			return 0;
		} else {
			vad_print_usage(argv[0]);
			return 1;
		}
	}

	if (vad_config_load_from_file(&config, config_path) != 0) {
		fprintf(stderr, "Error: unable to load VAD config from %s.\n", config_path);
		return 1;
	}

	if (bypass) {
		config.bypass = true;
	}

	if (config.bypass && strcmp(output_path, VAD_DEFAULT_OUTPUT) == 0) {
		output_path = VAD_BYPASS_OUTPUT;
	}

	if (vad_init(&state, &config) != 0) {
		fprintf(stderr, "Error: unable to initialize VAD demo.\n");
		return 1;
	}

	input_file = fopen(input_path, "rb");
	if (!input_file) {
		perror("Error: unable to open input PCM");
		vad_uninit(&state);
		return 1;
	}

	output_file = fopen(output_path, "wb");
	if (!output_file) {
		perror("Error: unable to open output PCM");
		fclose(input_file);
		vad_uninit(&state);
		return 1;
	}

	frame_samples = state.config.frame_samples;
	total_frame_samples = frame_samples * (size_t)state.config.channel_count;
	frame_buffer = (int16_t *)malloc(total_frame_samples * sizeof(int16_t));
	if (!frame_buffer) {
		fprintf(stderr, "Error: failed to allocate VAD frame buffer.\n");
		fclose(output_file);
		fclose(input_file);
		vad_uninit(&state);
		return 1;
	}

	while (1) {
		size_t samples_read = fread(frame_buffer, sizeof(int16_t), total_frame_samples, input_file);
		size_t samples_written;

		if (samples_read == 0) {
			break;
		}

		if (!config.bypass) {
			if (samples_read < total_frame_samples) {
				memset(frame_buffer + samples_read, 0, (total_frame_samples - samples_read) * sizeof(int16_t));
			}
			if (vad_process_frame(&state, frame_buffer, frame_samples, (size_t)config.channel_count) != 0) {
				fprintf(stderr, "Error: VAD processing failed.\n");
				break;
			}
		}

		samples_written = fwrite(frame_buffer, sizeof(int16_t), samples_read, output_file);
		if (samples_written != samples_read) {
			fprintf(stderr, "Error: failed to write PCM output.\n");
			break;
		}

		if (samples_read < total_frame_samples) {
			break;
		}
	}

	free(frame_buffer);
	fclose(output_file);
	fclose(input_file);
	vad_uninit(&state);
	return 0;
}
