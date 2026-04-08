#include "../../../include/zzztAudio_algorithm/zzztAudio_gtcrn_ns_process.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GTCRN_NS_DEFAULT_CONFIG "../../../audio_param.txt"
#define GTCRN_NS_DEFAULT_INPUT "../../../test/demo_vocal.pcm"
#define GTCRN_NS_DEFAULT_OUTPUT "../../../test/output_file/gtcrn_ns_output.pcm"
#define GTCRN_NS_BYPASS_OUTPUT "../../../test/output_file/gtcrn_ns_bypass.pcm"
#define GTCRN_NS_DEFAULT_MODEL "../../../test/models/gtcrn_simple.onnx"

static void gtcrn_ns_print_usage(const char *argv0)
{
	fprintf(stderr, "Usage: %s [--config path] [--input path] [--output path] [--bypass]\n", argv0);
}

int main(int argc, char **argv)
{
	GtcrnNsConfig config;
	GtcrnNsState state;
	const char *config_path = GTCRN_NS_DEFAULT_CONFIG;
	const char *input_path = GTCRN_NS_DEFAULT_INPUT;
	const char *output_path = GTCRN_NS_DEFAULT_OUTPUT;
	FILE *input_file = NULL;
	FILE *output_file = NULL;
	bool bypass = false;
	size_t total_frame_samples;
	int i;

	gtcrn_ns_config_reset(&config, GTCRN_NS_FIXED_SAMPLE_RATE, GTCRN_NS_FIXED_FRAME_MS);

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
			gtcrn_ns_print_usage(argv[0]);
			return 0;
		} else {
			gtcrn_ns_print_usage(argv[0]);
			return 1;
		}
	}

	if (gtcrn_ns_config_load_from_file(&config, config_path) != 0) {
		fprintf(stderr, "Error: unable to load GtcrnNs config from %s.\n", config_path);
		return 1;
	}

	if (bypass) {
		config.bypass = true;
	}

	if (config.model_path[0] == '\0') {
		if (snprintf(config.model_path, sizeof(config.model_path), "%s", GTCRN_NS_DEFAULT_MODEL) >= (int)sizeof(config.model_path)) {
			fprintf(stderr, "Error: default model path too long.\n");
			return 1;
		}
	}

	if (config.bypass && strcmp(output_path, GTCRN_NS_DEFAULT_OUTPUT) == 0) {
		output_path = GTCRN_NS_BYPASS_OUTPUT;
	}

	if (gtcrn_ns_init(&state, &config) != 0) {
		fprintf(stderr, "Error: unable to initialize GTCRN NS (%s).\n", gtcrn_ns_last_error(&state));
		return 1;
	}

	total_frame_samples = state.config.frame_samples * (size_t)state.config.channel_count;

	input_file = fopen(input_path, "rb");
	if (!input_file) {
		perror("Error: unable to open input PCM");
		gtcrn_ns_uninit(&state);
		return 1;
	}

	output_file = fopen(output_path, "wb");
	if (!output_file) {
		perror("Error: unable to open output PCM");
		fclose(input_file);
		gtcrn_ns_uninit(&state);
		return 1;
	}

	while (1) {
		size_t samples_read = fread(state.pcm_frame, sizeof(int16_t), total_frame_samples, input_file);
		size_t samples_written;

		if (samples_read == 0) {
			break;
		}

		if (gtcrn_ns_process(&state, samples_read) != samples_read) {
			fprintf(stderr, "Error: GTCRN NS processing failed (%s).\n", gtcrn_ns_last_error(&state));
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
	gtcrn_ns_uninit(&state);
	return 0;
}
