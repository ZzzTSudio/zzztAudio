#include "../../../include/zzztAudio_algorithm/webrtc_ns_process.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WEBRTC_NS_DEFAULT_SAMPLE_RATE 16000
#define WEBRTC_NS_DEFAULT_FRAME_MS 10
#define WEBRTC_NS_DEFAULT_CONFIG "../../../audio_param.txt"
#define WEBRTC_NS_DEFAULT_INPUT "../../../test/demo_music.pcm"
#define WEBRTC_NS_DEFAULT_OUTPUT "../../../test/output_file/webrtc_ns_output.pcm"
#define WEBRTC_NS_BYPASS_OUTPUT "../../../test/output_file/webrtc_ns_bypass.pcm"

static void webrtc_ns_print_usage(const char *argv0)
{
	fprintf(stderr, "Usage: %s [--config path] [--input path] [--output path] [--bypass]\n", argv0);
}

int main(int argc, char **argv)
{
	WebRTCNSConfig config;
	WebRTCNSState state;
	const char *config_path = WEBRTC_NS_DEFAULT_CONFIG;
	const char *input_path = WEBRTC_NS_DEFAULT_INPUT;
	const char *output_path = WEBRTC_NS_DEFAULT_OUTPUT;
	FILE *input_file = NULL;
	FILE *output_file = NULL;
	bool bypass = false;
	size_t frame_samples;
	size_t total_frame_samples;
	int i;

	webrtc_ns_config_reset(&config, WEBRTC_NS_DEFAULT_SAMPLE_RATE, WEBRTC_NS_DEFAULT_FRAME_MS);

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
			webrtc_ns_print_usage(argv[0]);
			return 0;
		} else {
			webrtc_ns_print_usage(argv[0]);
			return 1;
		}
	}

	if (webrtc_ns_config_load_from_file(&config, config_path) != 0) {
		fprintf(stderr, "Error: unable to load WebRTC NS config from %s.\n", config_path);
		return 1;
	}

	if (bypass) {
		config.bypass = true;
	}

	if (config.bypass && strcmp(output_path, WEBRTC_NS_DEFAULT_OUTPUT) == 0) {
		output_path = WEBRTC_NS_BYPASS_OUTPUT;
	}

	if (webrtc_ns_init(&state, &config) != 0) {
		fprintf(stderr, "Error: unable to initialize WebRTC NS demo.\n");
		return 1;
	}

	input_file = fopen(input_path, "rb");
	if (!input_file) {
		perror("Error: unable to open input PCM");
		webrtc_ns_uninit(&state);
		return 1;
	}

	output_file = fopen(output_path, "wb");
	if (!output_file) {
		perror("Error: unable to open output PCM");
		fclose(input_file);
		webrtc_ns_uninit(&state);
		return 1;
	}

	frame_samples = state.config.frame_samples;
	total_frame_samples = frame_samples * (size_t)state.config.channel_count;
	while (1) {
		size_t samples_read = fread(state.pcm_frame, sizeof(int16_t), total_frame_samples, input_file);
		size_t samples_written;

		if (samples_read == 0) {
			break;
		}

		if (webrtc_ns_process(&state, samples_read) != samples_read) {
			fprintf(stderr, "Error: WebRTC NS processing failed.\n");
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
	webrtc_ns_uninit(&state);
	return 0;
}
