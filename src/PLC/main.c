#include "../../include/zzztAudio_algorithm/ms2_plc_process.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PLC_DEFAULT_SAMPLE_RATE 16000
#define PLC_DEFAULT_FRAME_MS 10
#define PLC_DEFAULT_INPUT "../../test/demo_music.pcm"
#define PLC_DEFAULT_OUTPUT "../../test/output_file/plc_output.pcm"
#define PLC_DEFAULT_LOSS "loss.txt"

static void plc_print_usage(const char *prog)
{
	fprintf(stderr, "Usage: %s [--input path] [--output path] [--loss path] [--sample-rate hz] [--frame-ms ms]\n", prog);
}

/* Read-loop based main demo. Kept intentionally minimal:
 * no full-file buffering is required for the PLC processing. */

static int plc_parse_int(const char *text, int *out)
{
	char *end = NULL;
	long value;

	if (!text || !out) {
		return -1;
	}

	value = strtol(text, &end, 10);
	if (end == text || (end && *end != '\0')) {
		return -1;
	}

	*out = (int)value;
	return 0;
}

int main(int argc, char **argv)
{
	MS2PlcConfig config;
	MS2PlcState state;
	const char *input_path = PLC_DEFAULT_INPUT;
	const char *output_path = PLC_DEFAULT_OUTPUT;
	const char *loss_path = PLC_DEFAULT_LOSS;
	FILE *input_file = NULL;
	FILE *output_file = NULL;
	int16_t *frame_buffer = NULL;
	int *loss_flags = NULL;
	size_t frame_samples;
	size_t frame_index = 0;
	size_t loss_count = 0;
	int i;

	ms2_plc_config_reset(&config, PLC_DEFAULT_SAMPLE_RATE, PLC_DEFAULT_FRAME_MS);

	for (i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "--input") == 0 && i + 1 < argc) {
			input_path = argv[++i];
		} else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) {
			output_path = argv[++i];
		} else if (strcmp(argv[i], "--loss") == 0 && i + 1 < argc) {
			loss_path = argv[++i];
		} else if (strcmp(argv[i], "--sample-rate") == 0 && i + 1 < argc) {
			if (plc_parse_int(argv[++i], &config.sample_rate) != 0) {
				plc_print_usage(argv[0]);
				return 1;
			}
		} else if (strcmp(argv[i], "--frame-ms") == 0 && i + 1 < argc) {
			if (plc_parse_int(argv[++i], &config.frame_ms) != 0) {
				plc_print_usage(argv[0]);
				return 1;
			}
		} else if (strcmp(argv[i], "--help") == 0) {
			plc_print_usage(argv[0]);
			return 0;
		} else {
			plc_print_usage(argv[0]);
			return 1;
		}
	}

	if (config.sample_rate <= 0 || config.frame_ms <= 0) {
		fprintf(stderr, "Error: invalid sample rate or frame size.\n");
		return 1;
	}

	if (ms2_plc_init(&state, &config) != 0) {
		fprintf(stderr, "Error: unable to initialize PLC state.\n");
		return 1;
	}

	if (ms2_plc_load_loss_flags(loss_path, &loss_flags, &loss_count) != 0) {
		fprintf(stderr, "Warning: unable to load loss flags from %s, defaulting to all zeros.\n", loss_path);
		loss_flags = NULL;
		loss_count = 0;
	}

	input_file = fopen(input_path, "rb");
	if (!input_file) {
		perror("Error: unable to open input PCM");
		free(loss_flags);
		ms2_plc_uninit(&state);
		return 1;
	}

	output_file = fopen(output_path, "wb");
	if (!output_file) {
		perror("Error: unable to open output PCM");
		free(loss_flags);
		fclose(input_file);
		ms2_plc_uninit(&state);
		return 1;
	}

	frame_samples = (size_t)config.sample_rate * (size_t)config.frame_ms / 1000U;
	if (frame_samples == 0) {
		frame_samples = 1;
	}

	frame_buffer = (int16_t *)malloc(frame_samples * sizeof(int16_t));
	if (!frame_buffer) {
		fprintf(stderr, "Error: unable to allocate frame buffer.\n");
		fclose(output_file);
		free(loss_flags);
		fclose(input_file);
		ms2_plc_uninit(&state);
		return 1;
	}

	while (1) {
		size_t samples_read = fread(frame_buffer, sizeof(int16_t), frame_samples, input_file);
		int loss_flag = 0;

		if (samples_read == 0) {
			break;
		}

		if (frame_index < loss_count) {
			loss_flag = loss_flags[frame_index];
		}

		/* Always process a full frame to keep output length aligned with loss.txt */
		if (samples_read < frame_samples) {
			memset(frame_buffer + samples_read, 0, (frame_samples - samples_read) * sizeof(int16_t));
		}

		(void)ms2_plc_process_frame(&state, frame_buffer, frame_buffer, frame_samples, loss_flag);
		if (fwrite(frame_buffer, sizeof(int16_t), frame_samples, output_file) != frame_samples) {
			fprintf(stderr, "Error: failed to write PLC output.\n");
			break;
		}

		++frame_index;

		if (samples_read < frame_samples) {
			/* EOF reached after the last (padded) frame */
			break;
		}
	}

	fclose(output_file);
	free(frame_buffer);
	free(loss_flags);
	fclose(input_file);
	ms2_plc_uninit(&state);
	return 0;
}
