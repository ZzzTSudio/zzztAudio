#include "../../include/zzztAudio_algorithm/zzztAudio_ps_process.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PS_DEFAULT_CONFIG "../../audio_param.txt"
#define PS_DEFAULT_INPUT "../../test/demo_music.pcm"
#define PS_DEFAULT_OUTPUT "../../test/output_file/ps_output.pcm"

static void ps_print_usage(const char* argv0)
{
	fprintf(stderr,
	    "Usage: %s [--config path] [--input path] [--output path] [--pitch semitones] [--bypass] [--help]\n",
	    argv0);
	fprintf(stderr,
	    "  [Basic]: SampleRate, Channel. [PS]: ps_bypass, ps_pitch_ctl.\n");
	fprintf(stderr, "  帧长固定 %d ms；采样率/通道数与 [Basic] 一致（SoundTouch 支持交错立体声）。\n", PS_FRAME_MS_FIXED);
}

static float ps_clamp_sample(float value)
{
	if (value < -1.0f) {
		return -1.0f;
	}
	if (value > 1.0f) {
		return 1.0f;
	}
	return value;
}

static int ps_pcm_out_from_float(const float* out_f, size_t out_n, int16_t* pcm_out)
{
	for (size_t j = 0; j < out_n; j++) {
		const float scaled = ps_clamp_sample(out_f[j]) * 32767.0f;
		pcm_out[j] = (int16_t)(scaled >= 0.0f ? scaled + 0.5f : scaled - 0.5f);
	}
	return 0;
}

int main(int argc, char** argv)
{
	PSConfig config;
	PSStreamState stream;
	const char* config_path = PS_DEFAULT_CONFIG;
	const char* input_path = PS_DEFAULT_INPUT;
	const char* output_path = PS_DEFAULT_OUTPUT;
	int have_pitch_cli = 0;
	float pitch_cli = 0.0f;
	int bypass_cli = 0;
	FILE* input_file = NULL;
	FILE* output_file = NULL;
	int16_t* pcm_in = NULL;
	float* in_f = NULL;
	float* out_f = NULL;
	int16_t* pcm_out = NULL;
	size_t frame_total;
	size_t samples_read;
	size_t out_n;
	int i;

	ps_config_reset(&config, 0);
	ps_stream_init(&stream);

	for (i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
			config_path = argv[++i];
		} else if (strcmp(argv[i], "--input") == 0 && i + 1 < argc) {
			input_path = argv[++i];
		} else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) {
			output_path = argv[++i];
		} else if (strcmp(argv[i], "--pitch") == 0 && i + 1 < argc) {
			pitch_cli = strtof(argv[++i], NULL);
			have_pitch_cli = 1;
		} else if (strcmp(argv[i], "--bypass") == 0) {
			bypass_cli = 1;
		} else if (strcmp(argv[i], "--help") == 0) {
			ps_print_usage(argv[0]);
			ps_stream_uninit(&stream);
			return 0;
		} else {
			ps_print_usage(argv[0]);
			ps_stream_uninit(&stream);
			return 1;
		}
	}

	if (ps_config_load_from_file(&config, config_path) != 0) {
		fprintf(stderr, "Error: unable to load PS config from %s.\n", config_path);
		ps_stream_uninit(&stream);
		return 1;
	}

	if (bypass_cli) {
		config.bypass = 1;
	}
	if (have_pitch_cli) {
		config.pitch_ctl = pitch_cli;
	}

	if (config.channel_count != 1 && config.channel_count != 2) {
		fprintf(stderr, "Error: PS demo requires Channel=1 or 2 in [Basic].\n");
		ps_stream_uninit(&stream);
		return 1;
	}

	if (config.sample_rate_hz <= 0) {
		fprintf(stderr, "Error: PS requires SampleRate>0 in [Basic] (see audio_param.txt).\n");
		ps_stream_uninit(&stream);
		return 1;
	}

	frame_total = ps_frame_total_samples(&config);
	if (frame_total == 0U) {
		fprintf(stderr, "Error: invalid frame size from sample rate / channel count.\n");
		ps_stream_uninit(&stream);
		return 1;
	}

	if (ps_stream_apply_config(&stream, &config) != 0) {
		fprintf(stderr, "Error: unable to open pitch-shift engine (out of memory?).\n");
		ps_stream_uninit(&stream);
		return 1;
	}

	pcm_in = (int16_t*)malloc(frame_total * sizeof(int16_t));
	in_f = (float*)malloc(frame_total * sizeof(float));
	out_f = (float*)malloc(frame_total * sizeof(float));
	pcm_out = (int16_t*)malloc(frame_total * sizeof(int16_t));
	if (!pcm_in || !in_f || !out_f || !pcm_out) {
		fprintf(stderr, "Error: out of memory.\n");
		free(pcm_in);
		free(in_f);
		free(out_f);
		free(pcm_out);
		ps_stream_uninit(&stream);
		return 1;
	}

	input_file = fopen(input_path, "rb");
	if (!input_file) {
		perror("Error: unable to open input PCM");
		free(pcm_in);
		free(in_f);
		free(out_f);
		free(pcm_out);
		ps_stream_uninit(&stream);
		return 1;
	}

	output_file = fopen(output_path, "wb");
	if (!output_file) {
		perror("Error: unable to open output PCM");
		fclose(input_file);
		free(pcm_in);
		free(in_f);
		free(out_f);
		free(pcm_out);
		ps_stream_uninit(&stream);
		return 1;
	}

	while (1) {
		samples_read = fread(pcm_in, sizeof(int16_t), frame_total, input_file);
		if (samples_read == 0) {
			break;
		}

		for (size_t j = 0; j < samples_read; j++) {
			in_f[j] = (float)pcm_in[j] / 32768.0f;
		}

		out_n = ps_stream_feed(&stream, in_f, samples_read, out_f, frame_total);
		if (stream.fifo_overflow) {
			fprintf(stderr, "Error: internal output FIFO overflow.\n");
			break;
		}

		ps_pcm_out_from_float(out_f, out_n, pcm_out);
		if (fwrite(pcm_out, sizeof(int16_t), out_n, output_file) != out_n) {
			fprintf(stderr, "Error: failed to write PCM output.\n");
			break;
		}

		if (samples_read < frame_total) {
			break;
		}
	}

	//ps_stream_end_input(&stream);

	// for (;;) {
	// 	out_n = ps_stream_feed(&stream, NULL, 0, out_f, frame_total);
	// 	if (out_n == 0U) {
	// 		break;
	// 	}
	// 	if (stream.fifo_overflow) {
	// 		fprintf(stderr, "Error: internal output FIFO overflow (tail).\n");
	// 		break;
	// 	}
	// 	ps_pcm_out_from_float(out_f, out_n, pcm_out);
	// 	if (fwrite(pcm_out, sizeof(int16_t), out_n, output_file) != out_n) {
	// 		fprintf(stderr, "Error: failed to write PCM tail.\n");
	// 		break;
	// 	}
	// }

	fclose(output_file);
	fclose(input_file);
	ps_stream_uninit(&stream);
	free(pcm_in);
	free(in_f);
	free(out_f);
	free(pcm_out);
	return stream.fifo_overflow ? 1 : 0;
}
