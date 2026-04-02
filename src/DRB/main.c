#include "../../include/zzztAudio_algorithm/zzztAudio_drb_process.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DRB_DEFAULT_CONFIG "../../audio_param.txt"
#define DRB_DEFAULT_INPUT "../../test/demo_vocal_reverb.pcm"
#define DRB_DEFAULT_OUTPUT "../../test/output_file/drb_output.pcm"

static void drb_print_usage(const char* argv0)
{
	fprintf(stderr,
		"Usage: %s [--config path] [--input path] [--output path] [--strength 0..1] [--bypass] [--help]\n",
		argv0);
	fprintf(stderr,
		"  [Basic]: SampleRate, Channel. [DRB]: drb_bypass, drb_strength, drb_noise_smooth.\n");
	fprintf(stderr,
		"  帧长固定 %d ms；当前谱减内核仅支持 SampleRate=%d 且 Channel=1。\n",
		DRB_FRAME_MS_FIXED, DEREVERB_SPEC_SAMPLE_RATE);
}

static float clamp_sample(float value)
{
	if (value < -1.0f) {
		return -1.0f;
	}
	if (value > 1.0f) {
		return 1.0f;
	}
	return value;
}

static int drb_pcm_out_from_float(const float* out_f, size_t out_n, int16_t* pcm_out)
{
	for (size_t j = 0; j < out_n; j++) {
		const float scaled = clamp_sample(out_f[j]) * 32767.0f;
		pcm_out[j] = (int16_t)(scaled >= 0.0f ? scaled + 0.5f : scaled - 0.5f);
	}
	return 0;
}

int main(int argc, char** argv)
{
	DRBConfig config;
	DereverbSpectralStreamState stream;
	const char* config_path = DRB_DEFAULT_CONFIG;
	const char* input_path = DRB_DEFAULT_INPUT;
	const char* output_path = DRB_DEFAULT_OUTPUT;
	int have_strength_cli = 0;
	float strength_cli = 0.5f;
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

	drb_config_reset(&config, DEREVERB_SPEC_SAMPLE_RATE);

	for (i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
			config_path = argv[++i];
		} else if (strcmp(argv[i], "--input") == 0 && i + 1 < argc) {
			input_path = argv[++i];
		} else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) {
			output_path = argv[++i];
		} else if (strcmp(argv[i], "--strength") == 0 && i + 1 < argc) {
			strength_cli = strtof(argv[++i], NULL);
			have_strength_cli = 1;
		} else if (strcmp(argv[i], "--bypass") == 0) {
			bypass_cli = 1;
		} else if (strcmp(argv[i], "--help") == 0) {
			drb_print_usage(argv[0]);
			return 0;
		} else {
			drb_print_usage(argv[0]);
			return 1;
		}
	}

	if (drb_config_load_from_file(&config, config_path) != 0) {
		fprintf(stderr, "Error: unable to load DRB config from %s.\n", config_path);
		return 1;
	}

	if (bypass_cli) {
		config.bypass = 1;
	}
	if (have_strength_cli) {
		config.strength = strength_cli;
	}

	if (config.sample_rate_hz != DEREVERB_SPEC_SAMPLE_RATE) {
		fprintf(stderr, "Error: DRB demo requires SampleRate=%d in [Basic] (current implementation).\n",
		    DEREVERB_SPEC_SAMPLE_RATE);
		return 1;
	}

	if (config.channel_count != 1) {
		fprintf(stderr, "Error: DRB demo requires Channel=1 in [Basic].\n");
		return 1;
	}

	frame_total = drb_frame_total_samples(&config);
	if (frame_total == 0U) {
		fprintf(stderr, "Error: invalid frame size from sample rate / channel count.\n");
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
		return 1;
	}

	dereverb_spectral_stream_init(&stream);
	drb_apply_config_to_spec(&config, &stream.spec);

	input_file = fopen(input_path, "rb");
	if (!input_file) {
		perror("Error: unable to open input PCM");
		dereverb_spectral_stream_uninit(&stream);
		free(pcm_in);
		free(in_f);
		free(out_f);
		free(pcm_out);
		return 1;
	}

	output_file = fopen(output_path, "wb");
	if (!output_file) {
		perror("Error: unable to open output PCM");
		fclose(input_file);
		dereverb_spectral_stream_uninit(&stream);
		free(pcm_in);
		free(in_f);
		free(out_f);
		free(pcm_out);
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

		out_n = dereverb_spectral_stream_feed(&stream, in_f, samples_read, out_f, frame_total);
		if (stream.fifo_overflow) {
			fprintf(stderr, "Error: internal output FIFO overflow.\n");
			break;
		}

		drb_pcm_out_from_float(out_f, out_n, pcm_out);
		if (fwrite(pcm_out, sizeof(int16_t), out_n, output_file) != out_n) {
			fprintf(stderr, "Error: failed to write PCM output.\n");
			break;
		}

		if (samples_read < frame_total) {
			break;
		}
	}

	fclose(output_file);
	fclose(input_file);
	dereverb_spectral_stream_uninit(&stream);
	free(pcm_in);
	free(in_f);
	free(out_f);
	free(pcm_out);
	return 0;
}
