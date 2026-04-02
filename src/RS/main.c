#include "../../include/zzztAudio_algorithm/zzztAudio_resample_process.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RS_DEFAULT_SOURCE_SAMPLE_RATE 16000
#define RS_DEFAULT_SOURCE_CHANNEL_COUNT 1
#define RS_DEFAULT_TARGET_SAMPLE_RATE 8000
#define RS_DEFAULT_TARGET_CHANNEL_COUNT 1
#define RS_DEFAULT_CONFIG "../../audio_param.txt"
#define RS_DEFAULT_INPUT "../../test/demo_music.pcm"
#define RS_DEFAULT_OUTPUT "../../test/output_file/rs_output.pcm"
#define RS_BYPASS_OUTPUT "../../test/output_file/rs_bypass.pcm"
#define RS_FRAME_MS 10

static void rs_print_usage(const char *argv0)
{
	fprintf(stderr, "Usage: %s [--config path] [--input path] [--output path] [--bypass]\n", argv0);
}

int main(int argc, char **argv)
{
	RSConfig config;
	RSState state;
	const char *config_path = RS_DEFAULT_CONFIG;
	const char *input_path = RS_DEFAULT_INPUT;
	const char *output_path = RS_DEFAULT_OUTPUT;
	FILE *input_file = NULL;
	FILE *output_file = NULL;
	bool bypass = false;
	int16_t *frame_buf = NULL;
	size_t frame_samples;
	int i;

	rs_config_reset(&config,
		RS_DEFAULT_SOURCE_SAMPLE_RATE,
		RS_DEFAULT_SOURCE_CHANNEL_COUNT,
		RS_DEFAULT_TARGET_SAMPLE_RATE,
		RS_DEFAULT_TARGET_CHANNEL_COUNT);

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
			rs_print_usage(argv[0]);
			return 0;
		} else {
			rs_print_usage(argv[0]);
			return 1;
		}
	}

	if (rs_config_load_from_file(&config, config_path) != 0) {
		fprintf(stderr, "Error: unable to load RS config from %s.\n", config_path);
		return 1;
	}

	if (bypass) {
		config.bypass = true;
	}

	if (config.bypass && strcmp(output_path, RS_DEFAULT_OUTPUT) == 0) {
		output_path = RS_BYPASS_OUTPUT;
	}

	if (rs_init(&state, &config) != 0) {
		fprintf(stderr, "Error: unable to initialize RS demo.\n");
		return 1;
	}

	frame_samples = rs_stream_source_samples_per_frame(&state.config, RS_FRAME_MS);
	if (frame_samples == 0) {
		fprintf(stderr, "Error: invalid config for streaming frame size.\n");
		rs_uninit(&state);
		return 1;
	}

	frame_buf = (int16_t *)malloc(frame_samples * sizeof(int16_t));
	if (!frame_buf) {
		fprintf(stderr, "Error: unable to allocate frame buffer.\n");
		rs_uninit(&state);
		return 1;
	}

	input_file = fopen(input_path, "rb");
	if (!input_file) {
		perror("Error: unable to open input PCM");
		free(frame_buf);
		rs_uninit(&state);
		return 1;
	}

	output_file = fopen(output_path, "wb");
	if (!output_file) {
		perror("Error: unable to open output PCM");
		fclose(input_file);
		free(frame_buf);
		rs_uninit(&state);
		return 1;
	}

	while (1) {
		size_t samples_read = fread(frame_buf, sizeof(int16_t), frame_samples, input_file);
		size_t out_count;
		size_t written;

		if (samples_read == 0) {
			break;
		}

		out_count = rs_process_stream_frame(&state, frame_buf, samples_read, RS_FRAME_MS);
		if (out_count == 0) {
			fprintf(stderr, "Error: RS streaming frame processing failed.\n");
			break;
		}

		written = fwrite(state.output_pcm, sizeof(int16_t), out_count, output_file);
		if (written != out_count) {
			fprintf(stderr, "Error: failed to write resample output.\n");
			break;
		}
	}

	fclose(output_file);
	fclose(input_file);
	free(frame_buf);
	rs_uninit(&state);
	return 0;
}
