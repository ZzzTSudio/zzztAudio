#include "../../../include/zzztAudio_algorithm/webrtc_plc_process.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WEBRTC_PLC_DEFAULT_CONFIG "../../../audio_param.txt"
#define WEBRTC_PLC_DEFAULT_INPUT "../../../test/demo_music_loss.pcm"
#define WEBRTC_PLC_DEFAULT_OUTPUT "../../../test/output_file/webrtc_plc_output.pcm"
#define WEBRTC_PLC_DEFAULT_LOSS "../../../test/demo_music_loss.txt"

static void webrtc_plc_print_usage(const char *prog)
{
	fprintf(stderr,
		"Usage: %s [--config path] [--input path] [--output path] [--loss path] [--bypass] [--help]\n",
		prog);
	fprintf(stderr,
		"  [Basic]: SampleRate, Channel. [WebRTCPLC]: webrtc_plc_bypass. "
		"Frame length fixed %d ms (WebRTC NetEQ Expand/Merge).\n",
		WEBRTC_PLC_DEFAULT_FRAME_MS);
}

int main(int argc, char **argv)
{
	WebRtcPlcConfig config;
	WebRtcPlcState state;
	const char *config_path = WEBRTC_PLC_DEFAULT_CONFIG;
	const char *input_path = WEBRTC_PLC_DEFAULT_INPUT;
	const char *output_path = WEBRTC_PLC_DEFAULT_OUTPUT;
	const char *loss_path = WEBRTC_PLC_DEFAULT_LOSS;
	bool bypass_cli = false;
	FILE *input_file = NULL;
	FILE *output_file = NULL;
	int16_t *frame_buffer = NULL;
	int *loss_flags = NULL;
	size_t frame_samples;
	size_t frame_index = 0;
	size_t loss_count = 0;
	int i;

	webrtc_plc_config_reset(&config, WEBRTC_PLC_DEFAULT_SAMPLE_RATE,
				WEBRTC_PLC_DEFAULT_FRAME_MS);

	for (i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
			config_path = argv[++i];
		} else if (strcmp(argv[i], "--input") == 0 && i + 1 < argc) {
			input_path = argv[++i];
		} else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) {
			output_path = argv[++i];
		} else if (strcmp(argv[i], "--loss") == 0 && i + 1 < argc) {
			loss_path = argv[++i];
		} else if (strcmp(argv[i], "--bypass") == 0) {
			bypass_cli = true;
		} else if (strcmp(argv[i], "--help") == 0) {
			webrtc_plc_print_usage(argv[0]);
			return 0;
		} else {
			webrtc_plc_print_usage(argv[0]);
			return 1;
		}
	}

	if (webrtc_plc_config_load_from_file(&config, config_path) != 0) {
		fprintf(stderr, "Error: unable to load WebRTC PLC config from %s.\n",
			config_path);
		return 1;
	}

	if (bypass_cli) {
		config.bypass = true;
	}

	if (config.sample_rate <= 0 || config.frame_ms <= 0) {
		fprintf(stderr, "Error: invalid sample rate or frame size.\n");
		return 1;
	}

	if (config.channel_count != 1) {
		fprintf(stderr, "Error: WebRTC PLC demo requires Channel=1 in [Basic].\n");
		return 1;
	}

	if (webrtc_plc_init(&state, &config) != 0) {
		fprintf(stderr, "Error: unable to initialize WebRTC PLC state.\n");
		return 1;
	}

	if (webrtc_plc_load_loss_flags(loss_path, &loss_flags, &loss_count) != 0) {
		fprintf(stderr, "Warning: unable to load loss flags from %s, defaulting to all zeros.\n",
			loss_path);
		loss_flags = NULL;
		loss_count = 0;
	}

	input_file = fopen(input_path, "rb");
	if (!input_file) {
		perror("Error: unable to open input PCM");
		free(loss_flags);
		webrtc_plc_uninit(&state);
		return 1;
	}

	output_file = fopen(output_path, "wb");
	if (!output_file) {
		perror("Error: unable to open output PCM");
		free(loss_flags);
		fclose(input_file);
		webrtc_plc_uninit(&state);
		return 1;
	}

	frame_samples = (size_t)config.sample_rate * (size_t)config.frame_ms /
			1000U * (size_t)config.channel_count;
	if (frame_samples == 0) {
		frame_samples = 1;
	}

	frame_buffer = (int16_t *)malloc(frame_samples * sizeof(int16_t) * 2U);
	if (!frame_buffer) {
		fprintf(stderr, "Error: unable to allocate frame buffer.\n");
		fclose(output_file);
		free(loss_flags);
		fclose(input_file);
		webrtc_plc_uninit(&state);
		return 1;
	}

	while (1) {
		size_t samples_read =
			fread(frame_buffer, sizeof(int16_t), frame_samples, input_file);
		int loss_flag = 0;
		int16_t *out = frame_buffer + frame_samples;

		if (samples_read == 0) {
			break;
		}

		if (frame_index < loss_count) {
			loss_flag = loss_flags[frame_index];
		}

		if (samples_read < frame_samples) {
			memset(frame_buffer + samples_read, 0,
			       (frame_samples - samples_read) * sizeof(int16_t));
		}

		memcpy(out, frame_buffer, frame_samples * sizeof(int16_t));
		if (webrtc_plc_process_frame(&state, out, frame_buffer, frame_samples,
					     loss_flag) != frame_samples) {
			fprintf(stderr, "Error: WebRTC PLC processing failed.\n");
			break;
		}

		if (fwrite(frame_buffer, sizeof(int16_t), frame_samples, output_file) !=
		    frame_samples) {
			fprintf(stderr, "Error: failed to write output.\n");
			break;
		}

		++frame_index;

		if (samples_read < frame_samples) {
			break;
		}
	}

	fclose(output_file);
	free(frame_buffer);
	free(loss_flags);
	fclose(input_file);
	webrtc_plc_uninit(&state);
	return 0;
}
