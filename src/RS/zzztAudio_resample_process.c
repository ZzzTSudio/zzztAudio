#include "../../include/zzztAudio_algorithm/zzztAudio_resample_process.h"
#include "../../include/zzztAudio_param_load.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RS_DEFAULT_SOURCE_SAMPLE_RATE 16000
#define RS_DEFAULT_SOURCE_CHANNEL_COUNT 1

typedef struct {
	size_t source_sample_count;
	size_t source_frame_count;
	size_t target_frame_count;
} RSRuntime;

static int equals_ignore_case(const char *a, const char *b)
{
	unsigned char ca;
	unsigned char cb;

	if (!a || !b) {
		return 0;
	}

	while (*a && *b) {
		ca = (unsigned char)tolower((unsigned char)*a);
		cb = (unsigned char)tolower((unsigned char)*b);
		if (ca != cb) {
			return 0;
		}
		++a;
		++b;
	}

	return *a == '\0' && *b == '\0';
}

static bool parse_bool_text(const char *text, bool *out)
{
	long value;
	char *end = NULL;

	if (!text || !out) {
		return false;
	}

	value = strtol(text, &end, 10);
	if (end != text) {
		while (end && *end && isspace((unsigned char)*end)) {
			++end;
		}
		if (end && *end == '\0') {
			*out = (value != 0);
			return true;
		}
	}

	if (equals_ignore_case(text, "true") || equals_ignore_case(text, "on") || equals_ignore_case(text, "yes")) {
		*out = true;
		return true;
	}

	if (equals_ignore_case(text, "false") || equals_ignore_case(text, "off") || equals_ignore_case(text, "no")) {
		*out = false;
		return true;
	}

	return false;
}

static bool parse_int_text(const char *text, int *out)
{
	char *end = NULL;
	long value;

	if (!text || !out) {
		return false;
	}

	value = strtol(text, &end, 10);
	if (end == text) {
		return false;
	}

	while (end && *end && isspace((unsigned char)*end)) {
		++end;
	}

	if (end && *end != '\0') {
		return false;
	}

	*out = (int)value;
	return true;
}

static int16_t clamp_int16(double value)
{
	if (value > 32767.0) {
		return 32767;
	}

	if (value < -32768.0) {
		return -32768;
	}

	if (value >= 0.0) {
		return (int16_t)(value + 0.5);
	}

	return (int16_t)(value - 0.5);
}

static void rs_config_normalize(RSConfig *config)
{
	if (!config) {
		return;
	}

	if (config->source_sample_rate <= 0) {
		config->source_sample_rate = RS_DEFAULT_SOURCE_SAMPLE_RATE;
	}

	if (config->source_channel_count <= 0) {
		config->source_channel_count = RS_DEFAULT_SOURCE_CHANNEL_COUNT;
	}

	if (config->target_sample_rate <= 0) {
		config->target_sample_rate = config->source_sample_rate;
	}

	if (config->target_channel_count <= 0) {
		config->target_channel_count = config->source_channel_count;
	}
}

void rs_config_reset(RSConfig *config,
		int source_sample_rate,
		int source_channel_count,
		int target_sample_rate,
		int target_channel_count)
{
	if (!config) {
		return;
	}

	memset(config, 0, sizeof(*config));
	config->source_sample_rate = source_sample_rate;
	config->source_channel_count = source_channel_count;
	config->target_sample_rate = target_sample_rate;
	config->target_channel_count = target_channel_count;
	config->bypass = false;
	rs_config_normalize(config);
}

int rs_param_apply(const char *key, const char *value, void *user_data)
{
	RSConfig *config = (RSConfig *)user_data;
	bool bool_value;
	int int_value;

	if (!config || !key || !value) {
		return -1;
	}

	if (equals_ignore_case(key, "rs_bypass")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->bypass = bool_value;
		return 0;
	}

	if (equals_ignore_case(key, "rs_source_sample_rate")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->source_sample_rate = int_value;
		rs_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "rs_source_channel_count")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->source_channel_count = int_value;
		rs_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "rs_target_sample_rate")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->target_sample_rate = int_value;
		rs_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "rs_target_channel_count")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->target_channel_count = int_value;
		rs_config_normalize(config);
		return 0;
	}

	return 0;
}

static size_t rs_prepare_channel_buffer(const int16_t *input,
		size_t frame_count,
		int source_channels,
		int target_channels,
		int16_t *output)
{
	size_t frame;
	size_t ch;

	if (!input || !output || frame_count == 0) {
		return 0;
	}

	if (source_channels == target_channels) {
		memcpy(output, input, frame_count * (size_t)source_channels * sizeof(int16_t));
		return frame_count * (size_t)source_channels;
	}

	for (frame = 0; frame < frame_count; ++frame) {
		const int16_t *in_frame = input + frame * (size_t)source_channels;
		int16_t *out_frame = output + frame * (size_t)target_channels;

		if (source_channels == 1) {
			for (ch = 0; ch < (size_t)target_channels; ++ch) {
				out_frame[ch] = in_frame[0];
			}
			continue;
		}

		if (target_channels == 1) {
			int64_t sum = 0;
			for (ch = 0; ch < (size_t)source_channels; ++ch) {
				sum += in_frame[ch];
			}
			out_frame[0] = clamp_int16((double)sum / (double)source_channels);
			continue;
		}

		if (target_channels < source_channels) {
			for (ch = 0; ch < (size_t)target_channels; ++ch) {
				size_t start = (size_t)((uint64_t)ch * (uint64_t)source_channels / (uint64_t)target_channels);
				size_t end = (size_t)((uint64_t)(ch + 1U) * (uint64_t)source_channels / (uint64_t)target_channels);
				int64_t sum = 0;
				size_t count = 0;
				size_t src;

				if (end <= start) {
					end = start + 1U;
				}
				if (end > (size_t)source_channels) {
					end = (size_t)source_channels;
				}

				for (src = start; src < end; ++src) {
					sum += in_frame[src];
					++count;
				}

				if (count == 0) {
					out_frame[ch] = in_frame[source_channels - 1];
				} else {
					out_frame[ch] = clamp_int16((double)sum / (double)count);
				}
			}
			continue;
		}

		for (ch = 0; ch < (size_t)target_channels; ++ch) {
			size_t src_index = (size_t)((uint64_t)ch * (uint64_t)source_channels / (uint64_t)target_channels);
			if (src_index >= (size_t)source_channels) {
				src_index = (size_t)source_channels - 1U;
			}
			out_frame[ch] = in_frame[src_index];
		}
	}

	return frame_count * (size_t)target_channels;
}

static uint64_t rs_resample_s16(const int16_t *input,
		int16_t *output,
		int in_sample_rate,
		int out_sample_rate,
		uint64_t input_size,
		uint32_t channels)
{
	uint64_t output_size;
	uint64_t source_frames;
	double step_dist;
	const uint64_t fixed_fraction = (1ULL << 32);
	const double norm_fixed = 1.0 / (double)(1ULL << 32);
	uint64_t step;
	uint64_t cur_offset = 0;
	uint64_t frame_base = 0;
	uint64_t i;

	if (!input || channels == 0 || in_sample_rate <= 0 || out_sample_rate <= 0) {
		return 0;
	}

	if (input_size < channels) {
		return 0;
	}

	source_frames = input_size / channels;
	output_size = (uint64_t)(input_size * (double)out_sample_rate / (double)in_sample_rate);
	output_size -= output_size % channels;
	if (output_size == 0) {
		output_size = channels;
	}

	if (!output) {
		return output_size;
	}

	step_dist = (double)in_sample_rate / (double)out_sample_rate;
	step = (uint64_t)(step_dist * (double)fixed_fraction + 0.5);

	for (i = 0; i < output_size - channels; i += channels) {
		uint64_t current_pos = frame_base + (cur_offset >> 32);
		uint64_t next_pos = current_pos + 1U;
		uint32_t c;

		if (current_pos >= source_frames) {
			current_pos = source_frames - 1U;
		}
		if (next_pos >= source_frames) {
			next_pos = source_frames - 1U;
		}

		for (c = 0; c < channels; ++c) {
			int16_t current = input[current_pos * channels + c];
			int16_t next = input[next_pos * channels + c];
			double frac = (double)(cur_offset & (fixed_fraction - 1U)) * norm_fixed;
			double sample = (double)current + ((double)next - (double)current) * frac;
			output[i + c] = clamp_int16(sample);
		}

		cur_offset += step;
		frame_base += cur_offset >> 32;
		cur_offset &= (fixed_fraction - 1U);
	}

	{
		uint64_t last_pos = cur_offset >> 32;
		uint32_t c;
		uint64_t final_pos = frame_base + last_pos;
		if (final_pos >= source_frames) {
			final_pos = source_frames - 1U;
		}
		for (c = 0; c < channels; ++c) {
			output[output_size - channels + c] = input[final_pos * channels + c];
		}
	}

	return output_size;
}

static void rs_runtime_clear(RSState *state)
{
	if (!state) {
		return;
	}

	free(state->input_pcm);
	free(state->channel_pcm);
	free(state->output_pcm);
	state->input_pcm = NULL;
	state->channel_pcm = NULL;
	state->output_pcm = NULL;
	state->input_sample_count = 0;
	state->channel_sample_count = 0;
	state->output_sample_count = 0;
}

int rs_config_load_from_file(RSConfig *config, const char *path)
{
	const zzzt_audio_param_binding_t bindings[] = {
		{"RS", rs_param_apply, config},
	};

	if (!config || !path) {
		return -1;
	}

	return zzzt_audio_param_load_file(path, bindings, sizeof(bindings) / sizeof(bindings[0]));
}

int rs_init(RSState *state, const RSConfig *config)
{
	if (!state || !config) {
		return -1;
	}

	memset(state, 0, sizeof(*state));
	state->config = *config;
	rs_config_normalize(&state->config);

	if (state->config.source_sample_rate <= 0 || state->config.target_sample_rate <= 0 ||
		state->config.source_channel_count <= 0 || state->config.target_channel_count <= 0) {
		return -1;
	}

	return 0;
}

void rs_uninit(RSState *state)
{
	if (!state) {
		return;
	}

	rs_runtime_clear(state);
}

size_t rs_stream_source_samples_per_frame(const RSConfig *config, int frame_ms)
{
	size_t per_channel;

	if (!config || frame_ms <= 0 || config->source_sample_rate <= 0 || config->source_channel_count <= 0) {
		return 0;
	}

	per_channel = (size_t)config->source_sample_rate * (unsigned)frame_ms / 1000U;
	return per_channel * (size_t)config->source_channel_count;
}

size_t rs_process_stream_frame(RSState *state, const int16_t *input, size_t input_samples, int frame_ms)
{
	size_t expected_in;
	int16_t *padded = NULL;
	size_t source_channels;
	size_t target_channels;
	size_t source_frames;
	size_t channel_samples;
	uint64_t output_samples;

	if (!state || !input || input_samples == 0 || frame_ms <= 0) {
		return 0;
	}

	expected_in = rs_stream_source_samples_per_frame(&state->config, frame_ms);
	if (expected_in == 0 || input_samples > expected_in) {
		return 0;
	}

	free(state->channel_pcm);
	free(state->output_pcm);
	state->channel_pcm = NULL;
	state->output_pcm = NULL;
	state->channel_sample_count = 0;
	state->output_sample_count = 0;

	if (state->config.bypass) {
		state->output_pcm = (int16_t *)malloc(input_samples * sizeof(int16_t));
		if (!state->output_pcm) {
			return 0;
		}
		memcpy(state->output_pcm, input, input_samples * sizeof(int16_t));
		state->output_sample_count = input_samples;
		return input_samples;
	}

	padded = (int16_t *)calloc(expected_in, sizeof(int16_t));
	if (!padded) {
		return 0;
	}
	memcpy(padded, input, input_samples * sizeof(int16_t));

	source_channels = (size_t)state->config.source_channel_count;
	target_channels = (size_t)state->config.target_channel_count;
	source_frames = expected_in / source_channels;
	channel_samples = source_frames * target_channels;

	if (source_frames == 0 || expected_in % source_channels != 0) {
		free(padded);
		return 0;
	}

	state->channel_pcm = (int16_t *)malloc(channel_samples * sizeof(int16_t));
	if (!state->channel_pcm) {
		free(padded);
		return 0;
	}

	state->channel_sample_count = rs_prepare_channel_buffer(padded,
		source_frames,
		state->config.source_channel_count,
		state->config.target_channel_count,
		state->channel_pcm);
	free(padded);
	padded = NULL;

	output_samples = rs_resample_s16(state->channel_pcm,
		NULL,
		state->config.source_sample_rate,
		state->config.target_sample_rate,
		(uint64_t)state->channel_sample_count,
		(uint32_t)state->config.target_channel_count);
	state->output_sample_count = (size_t)output_samples;
	state->output_pcm = (int16_t *)malloc(state->output_sample_count * sizeof(int16_t));
	if (!state->output_pcm) {
		free(state->channel_pcm);
		state->channel_pcm = NULL;
		state->channel_sample_count = 0;
		return 0;
	}

	output_samples = rs_resample_s16(state->channel_pcm,
		state->output_pcm,
		state->config.source_sample_rate,
		state->config.target_sample_rate,
		(uint64_t)state->channel_sample_count,
		(uint32_t)state->config.target_channel_count);
	state->output_sample_count = (size_t)output_samples;
	return state->output_sample_count;
}

size_t rs_process(RSState *state)
{
	size_t total_samples = 0;
	RSRuntime runtime;

	if (!state || !state->input_pcm || state->input_sample_count == 0) {
		return 0;
	}

	free(state->channel_pcm);
	free(state->output_pcm);
	state->channel_pcm = NULL;
	state->output_pcm = NULL;
	state->channel_sample_count = 0;
	state->output_sample_count = 0;

	memset(&runtime, 0, sizeof(runtime));
	runtime.source_sample_count = state->input_sample_count;

	if (state->config.bypass) {
		return state->input_sample_count;
	}

	{
		size_t source_channels = (size_t)state->config.source_channel_count;
		size_t target_channels = (size_t)state->config.target_channel_count;
		size_t source_frames = state->input_sample_count / source_channels;
		size_t channel_samples = source_frames * target_channels;
		uint64_t output_samples;

		if (source_frames == 0) {
			fprintf(stderr, "Error: resample input has no complete frames.\n");
			return 0;
		}

		if (state->input_sample_count % source_channels != 0) {
			fprintf(stderr, "Warning: resample input truncated to whole frames.\n");
		}

		state->channel_pcm = (int16_t *)malloc(channel_samples * sizeof(int16_t));
		if (!state->channel_pcm) {
			return 0;
		}

		state->channel_sample_count = rs_prepare_channel_buffer(state->input_pcm,
			source_frames,
			state->config.source_channel_count,
			state->config.target_channel_count,
			state->channel_pcm);

		output_samples = rs_resample_s16(state->channel_pcm,
			NULL,
			state->config.source_sample_rate,
			state->config.target_sample_rate,
			(uint64_t)state->channel_sample_count,
			(uint32_t)state->config.target_channel_count);
		state->output_sample_count = (size_t)output_samples;
		state->output_pcm = (int16_t *)malloc(state->output_sample_count * sizeof(int16_t));
		if (!state->output_pcm) {
			return 0;
		}

		output_samples = rs_resample_s16(state->channel_pcm,
			state->output_pcm,
			state->config.source_sample_rate,
			state->config.target_sample_rate,
			(uint64_t)state->channel_sample_count,
			(uint32_t)state->config.target_channel_count);
		state->output_sample_count = (size_t)output_samples;
		total_samples = state->output_sample_count;
	}

	return total_samples;
}
