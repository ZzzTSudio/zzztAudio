#include "../../include/zzztAudio_algorithm/zzztAudio_reverb_process.h"

#include "fft_partitioned_convolver.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEMO_IR_MAX_SAMPLES (48000 * 12)

struct DemoConvReverbRuntime {
	FftPartitionedConvolver *conv[2];
	float *ir;
	size_t ir_len;
};

static float clampf(float x, float lo, float hi)
{
	if (x < lo) {
		return lo;
	}
	if (x > hi) {
		return hi;
	}
	return x;
}

static int16_t float_to_int16(float x)
{
	float s = x * 32768.0f;
	if (s > 32767.0f) {
		return 32767;
	}
	if (s < -32768.0f) {
		return -32768;
	}
	return (int16_t)(s >= 0.0f ? s + 0.5f : s - 0.5f);
}

static void build_synthetic_ir(float *ir, size_t n, int sample_rate)
{
	size_t i;
	unsigned seed = 12345u;
	for (i = 0; i < n; ++i) {
		float t = (float)i / (float)sample_rate;
		float noise;
		seed = seed * 1103515245u + 12345u;
		noise = ((float)(seed % 1000u) / 500.0f) - 1.0f;
		ir[i] = noise * 0.08f * expf(-t * 6.0f);
	}
}

static int load_ir_mono_f32(DemoConvReverbState *state, const char *path, float **out_ir, size_t *out_len)
{
	FILE *fp;
	float *buf = NULL;
	size_t cap = 4096;
	size_t len = 0;
	float *p;

	if (!path || path[0] == '\0') {
		const size_t n = (size_t)state->config.sample_rate / 4U;
		const size_t want = n < 1024U ? 1024U : n;
		buf = (float *)malloc(sizeof(float) * want);
		if (!buf) {
			return -1;
		}
		build_synthetic_ir(buf, want, state->config.sample_rate);
		*out_ir = buf;
		*out_len = want;
		return 0;
	}

	fp = fopen(path, "rb");
	if (!fp) {
		return -1;
	}

	buf = (float *)malloc(sizeof(float) * cap);
	if (!buf) {
		fclose(fp);
		return -1;
	}

	while (1) {
		float f;
		if (fread(&f, sizeof(float), 1, fp) != 1) {
			break;
		}
		if (len >= DEMO_IR_MAX_SAMPLES) {
			break;
		}
		if (len >= cap) {
			size_t ncap = cap * 2U;
			p = (float *)realloc(buf, sizeof(float) * ncap);
			if (!p) {
				free(buf);
				fclose(fp);
				return -1;
			}
			buf = p;
			cap = ncap;
		}
		buf[len++] = f;
	}
	fclose(fp);

	if (len == 0) {
		free(buf);
		return -1;
	}

	*out_ir = buf;
	*out_len = len;
	return 0;
}

static void reverb_refresh_frame_samples(DemoConvReverbConfig *config)
{
	if (!config) {
		return;
	}
	if (config->sample_rate <= 0 || config->frame_ms <= 0) {
		config->frame_samples = 0U;
		return;
	}
	config->frame_samples = (size_t)config->sample_rate * (size_t)config->frame_ms / 1000U;
	if (config->frame_samples == 0U) {
		config->frame_samples = 1U;
	}
}

void demo_conv_reverb_config_reset(DemoConvReverbConfig *config, int sample_rate, int frame_ms)
{
	if (!config) {
		return;
	}
	memset(config, 0, sizeof(*config));
	config->sample_rate = sample_rate;
	config->frame_ms = frame_ms;
	config->channel_count = 2;
	config->bypass = 0;
	reverb_refresh_frame_samples(config);
	config->mix = 1.0f;
}

int demo_conv_reverb_init(DemoConvReverbState *state, const DemoConvReverbConfig *config)
{
	size_t total_frame;
	size_t partition_block;
	int ch;
	struct DemoConvReverbRuntime *rt;

	if (!state || !config) {
		return -1;
	}
	if (config->sample_rate <= 0 || config->frame_ms <= 0 || config->frame_samples == 0) {
		return -1;
	}
	if (config->channel_count != 1 && config->channel_count != 2) {
		return -1;
	}

	demo_conv_reverb_uninit(state);

	state->config = *config;
	total_frame = config->frame_samples * (size_t)config->channel_count;
	state->pcm_frame = (int16_t *)malloc(sizeof(int16_t) * total_frame);
	state->work_l = (float *)malloc(sizeof(float) * config->frame_samples);
	state->work_r = (float *)malloc(sizeof(float) * config->frame_samples);
	state->wet_l = (float *)malloc(sizeof(float) * config->frame_samples);
	state->wet_r = (float *)malloc(sizeof(float) * config->frame_samples);
	rt = (struct DemoConvReverbRuntime *)calloc(1, sizeof(*rt));
	if (!state->pcm_frame || !state->work_l || !state->work_r || !state->wet_l || !state->wet_r ||
	    !rt) {
		demo_conv_reverb_uninit(state);
		return -1;
	}
	state->runtime = rt;

	if (load_ir_mono_f32(state, config->ir_path[0] ? config->ir_path : NULL, &rt->ir, &rt->ir_len) !=
	    0) {
		demo_conv_reverb_uninit(state);
		return -1;
	}

	{
		size_t p2 = 1;
		while (p2 < config->frame_samples) {
			p2 <<= 1U;
		}
		partition_block = p2;
	}

	for (ch = 0; ch < config->channel_count; ++ch) {
		rt->conv[ch] = fft_pc_create();
		if (!rt->conv[ch] || fft_pc_init(rt->conv[ch], partition_block, rt->ir, rt->ir_len) != 0) {
			demo_conv_reverb_uninit(state);
			return -1;
		}
	}

	return 0;
}

void demo_conv_reverb_uninit(DemoConvReverbState *state)
{
	int ch;

	if (!state) {
		return;
	}
	if (state->runtime) {
		for (ch = 0; ch < 2; ++ch) {
			if (state->runtime->conv[ch]) {
				fft_pc_destroy(state->runtime->conv[ch]);
				state->runtime->conv[ch] = NULL;
			}
		}
		free(state->runtime->ir);
		state->runtime->ir = NULL;
		free(state->runtime);
		state->runtime = NULL;
	}
	free(state->pcm_frame);
	free(state->work_l);
	free(state->work_r);
	free(state->wet_l);
	free(state->wet_r);
	state->pcm_frame = NULL;
	state->work_l = NULL;
	state->work_r = NULL;
	state->wet_l = NULL;
	state->wet_r = NULL;
	memset(&state->config, 0, sizeof(state->config));
}

size_t demo_conv_reverb_process(DemoConvReverbState *state, size_t samples_read)
{
	size_t i;
	size_t frame_s;
	int ch_count;

	if (!state || !state->pcm_frame || !state->wet_l || !state->wet_r || !state->runtime) {
		return 0;
	}
	if (samples_read == 0) {
		return 0;
	}

	frame_s = state->config.frame_samples;
	ch_count = state->config.channel_count;
	if (ch_count <= 0) {
		return 0;
	}
	if ((samples_read % (size_t)ch_count) != 0) {
		return 0;
	}

	if (state->config.bypass) {
		return samples_read;
	}

	if (samples_read / (size_t)ch_count > frame_s) {
		return 0;
	}

	{
		const float mw = clampf(state->config.mix, 0.0f, 1.0f);
		const float md = 1.0f - mw;

		if (ch_count == 1) {
			for (i = 0; i < samples_read; ++i) {
				state->work_l[i] = (float)state->pcm_frame[i] * (1.0f / 32768.0f);
			}
			fft_pc_process(state->runtime->conv[0], state->work_l, state->wet_l, samples_read);
			for (i = 0; i < samples_read; ++i) {
				const float y = md * state->work_l[i] + mw * state->wet_l[i];
				state->pcm_frame[i] = float_to_int16(clampf(y, -1.0f, 1.0f));
			}
			return samples_read;
		}

		for (i = 0; i < samples_read / 2U; ++i) {
			state->work_l[i] = (float)state->pcm_frame[i * 2U] * (1.0f / 32768.0f);
			state->work_r[i] = (float)state->pcm_frame[i * 2U + 1U] * (1.0f / 32768.0f);
		}
		fft_pc_process(state->runtime->conv[0], state->work_l, state->wet_l, samples_read / 2U);
		fft_pc_process(state->runtime->conv[1], state->work_r, state->wet_r, samples_read / 2U);
		for (i = 0; i < samples_read / 2U; ++i) {
			const float yl = md * state->work_l[i] + mw * state->wet_l[i];
			const float yr = md * state->work_r[i] + mw * state->wet_r[i];
			state->pcm_frame[i * 2U] = float_to_int16(clampf(yl, -1.0f, 1.0f));
			state->pcm_frame[i * 2U + 1U] = float_to_int16(clampf(yr, -1.0f, 1.0f));
		}
		return samples_read;
	}
}
