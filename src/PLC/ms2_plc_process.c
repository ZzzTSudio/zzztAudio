#include "../../include/zzztAudio_algorithm/ms2_plc_process.h"
#include "../../include/zzztAudio_param_load.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define MS2_PLC_PI 3.14159265358979323846

typedef struct {
	double re;
	double im;
} MS2Complex;

static void *ms2_calloc(size_t count, size_t size)
{
	void *ptr = calloc(count, size);
	return ptr;
}

static int16_t ms2_clamp_i16(double value)
{
	if (value > 32767.0) {
		return INT16_MAX;
	}

	if (value < -32768.0) {
		return INT16_MIN;
	}

	if (value >= 0.0) {
		return (int16_t)(value + 0.5);
	}

	return (int16_t)(value - 0.5);
}

static void ms2_fft_dft(const MS2Complex *in, MS2Complex *out, size_t n, int inverse)
{
	size_t k;
	size_t t;
	double sign = inverse ? 1.0 : -1.0;
	double scale = inverse ? (1.0 / (double)n) : 1.0;

	for (k = 0; k < n; ++k) {
		double sum_re = 0.0;
		double sum_im = 0.0;
		for (t = 0; t < n; ++t) {
			double angle = sign * 2.0 * MS2_PLC_PI * (double)k * (double)t / (double)n;
			double c = cos(angle);
			double s = sin(angle);
			sum_re += in[t].re * c - in[t].im * s;
			sum_im += in[t].re * s + in[t].im * c;
		}
		out[k].re = sum_re * scale;
		out[k].im = sum_im * scale;
	}
}

static void ms2_fft_real_forward(const int16_t *in, size_t n, MS2Complex *out)
{
	MS2Complex *buffer;
	size_t i;

	buffer = (MS2Complex *)ms2_calloc(n, sizeof(*buffer));
	if (!buffer) {
		return;
	}

	for (i = 0; i < n; ++i) {
		buffer[i].re = (double)in[i];
		buffer[i].im = 0.0;
	}

	ms2_fft_dft(buffer, out, n, 0);
	free(buffer);
}

static void ms2_fft_complex_inverse(const MS2Complex *in, size_t n, double *out)
{
	MS2Complex *buffer;
	MS2Complex *time_domain;
	size_t i;

	buffer = (MS2Complex *)ms2_calloc(n, sizeof(*buffer));
	time_domain = (MS2Complex *)ms2_calloc(n, sizeof(*time_domain));
	if (!buffer || !time_domain) {
		free(buffer);
		free(time_domain);
		return;
	}

	for (i = 0; i < n; ++i) {
		buffer[i] = in[i];
	}

	ms2_fft_dft(buffer, time_domain, n, 1);
	for (i = 0; i < n; ++i) {
		out[i] = time_domain[i].re;
	}

	free(buffer);
	free(time_domain);
}

static void ms2_plc_fftbf(MS2PlcState *state, const int16_t *input_buffer, int16_t *output_buffer, size_t input_buffer_len)
{
	MS2Complex *freq_domain_buffer;
	MS2Complex *freq_domain_buffer_double;
	double *time_domain_buffer_double;
	size_t i;

	if (!state || !input_buffer || !output_buffer || input_buffer_len == 0) {
		return;
	}

	freq_domain_buffer = (MS2Complex *)ms2_calloc(input_buffer_len, sizeof(*freq_domain_buffer));
	freq_domain_buffer_double = (MS2Complex *)ms2_calloc(2 * input_buffer_len, sizeof(*freq_domain_buffer_double));
	time_domain_buffer_double = (double *)ms2_calloc(2 * input_buffer_len, sizeof(*time_domain_buffer_double));
	if (!freq_domain_buffer || !freq_domain_buffer_double || !time_domain_buffer_double) {
		free(freq_domain_buffer);
		free(freq_domain_buffer_double);
		free(time_domain_buffer_double);
		return;
	}

	ms2_fft_real_forward(input_buffer, input_buffer_len, freq_domain_buffer);

	for (i = 0; i < input_buffer_len; ++i) {
		freq_domain_buffer_double[2 * i].re = freq_domain_buffer[i].re * state->config.energy_attenuation;
		freq_domain_buffer_double[2 * i].im = freq_domain_buffer[i].im * state->config.energy_attenuation;
		freq_domain_buffer_double[2 * i + 1].re = 0.0;
		freq_domain_buffer_double[2 * i + 1].im = 0.0;
	}

	ms2_fft_complex_inverse(freq_domain_buffer_double, 2 * input_buffer_len, time_domain_buffer_double);

	for (i = 0; i < 2 * input_buffer_len; ++i) {
		output_buffer[i] = ms2_clamp_i16(time_domain_buffer_double[i]);
	}

	free(freq_domain_buffer);
	free(freq_domain_buffer_double);
	free(time_domain_buffer_double);
}

void ms2_plc_config_reset(MS2PlcConfig *config, int sample_rate, int frame_ms)
{
	if (!config) {
		return;
	}

	memset(config, 0, sizeof(*config));
	config->sample_rate = sample_rate;
	config->frame_ms = frame_ms;
	config->channel_count = 1;
	config->bypass = false;
	config->transition_delay_ms = MS2_PLC_DEFAULT_TRANSITION_DELAY_MS;
	config->plc_buffer_ms = MS2_PLC_DEFAULT_PLC_BUFFER_MS;
	config->plc_decrease_start_ms = MS2_PLC_DEFAULT_PLC_DECREASE_START_MS;
	config->max_plc_ms = MS2_PLC_DEFAULT_MAX_PLC_MS;
	config->energy_attenuation = MS2_PLC_DEFAULT_ENERGY_ATTENUATION;
}

static size_t ms2_ms_to_samples(int sample_rate, int ms)
{
	size_t samples;

	if (sample_rate <= 0 || ms <= 0) {
		return 0;
	}

	samples = (size_t)((double)sample_rate * (double)ms / 1000.0);
	if (samples == 0) {
		samples = 1;
	}

	return samples;
}

int ms2_plc_init(MS2PlcState *state, const MS2PlcConfig *config)
{
	size_t i;

	if (!state || !config || config->sample_rate <= 0 || config->frame_ms <= 0) {
		return -1;
	}

	memset(state, 0, sizeof(*state));
	state->config = *config;
	if (state->config.transition_delay_ms <= 0) {
		state->config.transition_delay_ms = MS2_PLC_DEFAULT_TRANSITION_DELAY_MS;
	}
	if (state->config.plc_buffer_ms <= 0) {
		state->config.plc_buffer_ms = MS2_PLC_DEFAULT_PLC_BUFFER_MS;
	}
	if (state->config.plc_decrease_start_ms <= 0) {
		state->config.plc_decrease_start_ms = MS2_PLC_DEFAULT_PLC_DECREASE_START_MS;
	}
	if (state->config.max_plc_ms <= 0) {
		state->config.max_plc_ms = MS2_PLC_DEFAULT_MAX_PLC_MS;
	}
	if (state->config.energy_attenuation <= 0.0f) {
		state->config.energy_attenuation = MS2_PLC_DEFAULT_ENERGY_ATTENUATION;
	}

	state->continuity_samples = ms2_ms_to_samples(state->config.sample_rate, state->config.transition_delay_ms) * 2U;
	state->plc_buffer_samples = ms2_ms_to_samples(state->config.sample_rate, state->config.plc_buffer_ms);
	state->plc_out_samples = state->plc_buffer_samples * 2U;

	if (state->continuity_samples == 0 || state->plc_buffer_samples == 0 || state->plc_out_samples == 0) {
		return -1;
	}

	state->continuity_buffer = (int16_t *)ms2_calloc(state->continuity_samples, sizeof(*state->continuity_buffer));
	state->plc_buffer = (int16_t *)ms2_calloc(state->plc_buffer_samples, sizeof(*state->plc_buffer));
	state->hamming_window = (float *)ms2_calloc(state->plc_buffer_samples, sizeof(*state->hamming_window));
	state->plc_out_buffer = (int16_t *)ms2_calloc(state->plc_out_samples, sizeof(*state->plc_out_buffer));
	if (!state->continuity_buffer || !state->plc_buffer || !state->hamming_window || !state->plc_out_buffer) {
		ms2_plc_uninit(state);
		return -1;
	}

	for (i = 0; i < state->plc_buffer_samples; ++i) {
		state->hamming_window[i] = (float)(0.75 - 0.25 * cos((2.0 * MS2_PLC_PI * (double)i) / (double)state->plc_buffer_samples));
	}

	return 0;
}

void ms2_plc_uninit(MS2PlcState *state)
{
	if (!state) {
		return;
	}

	free(state->continuity_buffer);
	free(state->plc_buffer);
	free(state->hamming_window);
	free(state->plc_out_buffer);
	state->continuity_buffer = NULL;
	state->plc_buffer = NULL;
	state->hamming_window = NULL;
	state->plc_out_buffer = NULL;
	state->continuity_samples = 0;
	state->plc_buffer_samples = 0;
	state->plc_out_samples = 0;
	state->plc_index = 0;
	state->plc_samples_used = 0;
}

void ms2_plc_transition_mix(int16_t *inout_buffer, const int16_t *continuity_buffer, uint16_t fading_sample_nbr)
{
	uint16_t i;

	if (!inout_buffer || !continuity_buffer || fading_sample_nbr == 0) {
		return;
	}

	for (i = 0; i < fading_sample_nbr; ++i) {
		float progress = ((float)i) / (float)fading_sample_nbr;
		double value = (double)continuity_buffer[i] * (1.0 - progress) + (double)inout_buffer[i] * progress;
		inout_buffer[i] = ms2_clamp_i16(value);
	}
}

void ms2_plc_update_plc_buffer(MS2PlcState *state, const int16_t *data, size_t sample_count)
{
	if (!state || !data || state->plc_buffer_samples == 0 || sample_count == 0) {
		return;
	}

	if (sample_count < state->plc_buffer_samples) {
		memmove(state->plc_buffer, state->plc_buffer + sample_count, (state->plc_buffer_samples - sample_count) * sizeof(int16_t));
		memcpy(state->plc_buffer + state->plc_buffer_samples - sample_count, data, sample_count * sizeof(int16_t));
	} else {
		memcpy(state->plc_buffer, data + sample_count - state->plc_buffer_samples, state->plc_buffer_samples * sizeof(int16_t));
	}
}

void ms2_plc_update_continuity_buffer(MS2PlcState *state, int16_t *data, size_t sample_count)
{
	size_t transition_samples;
	int16_t *buffer;

	if (!state || !data || state->continuity_samples == 0 || sample_count == 0) {
		return;
	}

	transition_samples = state->continuity_samples / 2U;
	if (transition_samples > sample_count) {
		transition_samples = sample_count;
	}
	buffer = (int16_t *)ms2_calloc(transition_samples, sizeof(*buffer));
	if (!buffer) {
		return;
	}

	memcpy(buffer, data + sample_count - transition_samples, transition_samples * sizeof(int16_t));
	memmove(data + transition_samples, data, (sample_count - transition_samples) * sizeof(int16_t));
	memcpy(data, state->continuity_buffer, transition_samples * sizeof(int16_t));
	memcpy(state->continuity_buffer, buffer, transition_samples * sizeof(int16_t));

	free(buffer);
}

void ms2_plc_generate_samples(MS2PlcState *state, int16_t *data, uint16_t sample_nbr)
{
	size_t continuity_samples;

	if (!state || !data || sample_nbr == 0) {
		return;
	}

	continuity_samples = state->continuity_samples / 2U;

	if (state->plc_samples_used >= (size_t)state->config.max_plc_ms * (size_t)state->config.sample_rate / 1000U) {
		state->plc_samples_used += sample_nbr;
		memset(data, 0, (size_t)sample_nbr * sizeof(int16_t));
		memset(state->continuity_buffer, 0, state->continuity_samples * sizeof(int16_t));
		return;
	}

	if (state->plc_samples_used == 0) {
		ms2_plc_fftbf(state, state->plc_buffer, state->plc_out_buffer, state->plc_buffer_samples);
		ms2_plc_transition_mix(state->plc_out_buffer, state->continuity_buffer, (uint16_t)continuity_samples);
	}

	if (state->plc_index + sample_nbr + continuity_samples * 2U > state->plc_out_samples) {
		size_t samples_ready_nbr = state->plc_out_samples - state->plc_index - continuity_samples;

		if (samples_ready_nbr > sample_nbr) {
			samples_ready_nbr = sample_nbr;
		}

		memcpy(data, state->plc_out_buffer + state->plc_index, samples_ready_nbr * sizeof(int16_t));
		memcpy(state->continuity_buffer, state->plc_out_buffer + state->plc_index + samples_ready_nbr, continuity_samples * sizeof(int16_t));

		ms2_plc_fftbf(state, state->plc_out_buffer, state->plc_out_buffer, state->plc_buffer_samples);
		ms2_plc_transition_mix(state->plc_out_buffer, state->continuity_buffer, (uint16_t)continuity_samples);

		if (sample_nbr != samples_ready_nbr) {
			memcpy(data + samples_ready_nbr, state->plc_out_buffer, (sample_nbr - samples_ready_nbr) * sizeof(int16_t));
		}

		state->plc_index = sample_nbr - samples_ready_nbr;
		memcpy(state->continuity_buffer, state->plc_out_buffer + state->plc_index, state->continuity_samples * sizeof(int16_t));
	} else {
		memcpy(data, state->plc_out_buffer + state->plc_index, sample_nbr * sizeof(int16_t));
		state->plc_index += sample_nbr;
		memcpy(state->continuity_buffer, state->plc_out_buffer + state->plc_index, state->continuity_samples * sizeof(int16_t));
	}

	if ((size_t)state->plc_samples_used + sample_nbr > (size_t)state->config.plc_decrease_start_ms * (size_t)state->config.sample_rate / 1000U) {
		int i = (int)((size_t)state->config.plc_decrease_start_ms * (size_t)state->config.sample_rate / 1000U - state->plc_samples_used);
		if (i < 0) {
			i = 0;
		}
		for (; i < (int)sample_nbr; ++i) {
			size_t current_sample = state->plc_samples_used + (size_t)i;
			if (current_sample >= (size_t)state->config.max_plc_ms * (size_t)state->config.sample_rate / 1000U) {
				data[i] = 0;
			} else {
				double decrease_start_samples = ((double)state->config.plc_decrease_start_ms * (double)state->config.sample_rate) / 1000.0;
				double max_plc_samples = ((double)state->config.max_plc_ms * (double)state->config.sample_rate) / 1000.0;
				double numerator = decrease_start_samples - (double)current_sample;
				double denominator = max_plc_samples - decrease_start_samples;
				double gain = 1.0 + (numerator / denominator);
				data[i] = ms2_clamp_i16((double)gain * (double)data[i]);
			}
		}
	}

	state->plc_samples_used += sample_nbr;
}

size_t ms2_plc_process_frame(MS2PlcState *state, const int16_t *input_frame, int16_t *output_frame, size_t sample_nbr, int loss_flag)
{
	if (!state || !output_frame || sample_nbr == 0) {
		return 0;
	}

	if (state->config.bypass) {
		if (!input_frame) {
			return 0;
		}
		memcpy(output_frame, input_frame, sample_nbr * sizeof(int16_t));
		return sample_nbr;
	}

	if (loss_flag) {
		ms2_plc_generate_samples(state, output_frame, (uint16_t)sample_nbr);
		ms2_plc_update_plc_buffer(state, output_frame, sample_nbr);
		return sample_nbr;
	}

	if (!input_frame) {
		return 0;
	}

	memcpy(output_frame, input_frame, sample_nbr * sizeof(int16_t));
	ms2_plc_update_plc_buffer(state, output_frame, sample_nbr);
	ms2_plc_update_continuity_buffer(state, output_frame, sample_nbr);
	if (state->plc_samples_used != 0) {
		ms2_plc_transition_mix(output_frame + state->continuity_samples / 2U, state->continuity_buffer + state->continuity_samples / 2U, (uint16_t)(state->continuity_samples / 2U));
	}
	state->plc_index = 0;
	state->plc_samples_used = 0;

	return sample_nbr;
}

int ms2_plc_load_loss_flags(const char *path, int **flags, size_t *count)
{
	FILE *fp;
	int *values;
	size_t capacity = 64;
	size_t used = 0;
	int value;

	if (!path || !flags || !count) {
		return -1;
	}

	fp = fopen(path, "r");
	if (!fp) {
		return -1;
	}

	values = (int *)malloc(capacity * sizeof(*values));
	if (!values) {
		fclose(fp);
		return -1;
	}

	while (fscanf(fp, "%d", &value) == 1) {
		if (used == capacity) {
			int *resized;
			capacity *= 2U;
			resized = (int *)realloc(values, capacity * sizeof(*values));
			if (!resized) {
				free(values);
				fclose(fp);
				return -1;
			}
			values = resized;
		}
		values[used++] = value ? 1 : 0;
	}

	fclose(fp);

	*flags = values;
	*count = used;
	return 0;
}

static int plc_equals_ignore_case(const char *a, const char *b)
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

static int plc_parse_bool_text(const char *text, int *out)
{
	long value;
	char *end = NULL;

	if (!text || !out) {
		return 0;
	}

	value = strtol(text, &end, 10);
	if (end != text) {
		while (end && *end && isspace((unsigned char)*end)) {
			++end;
		}
		if (end && *end == '\0') {
			*out = (value != 0);
			return 1;
		}
	}

	if (plc_equals_ignore_case(text, "true") || plc_equals_ignore_case(text, "on") ||
	    plc_equals_ignore_case(text, "yes")) {
		*out = 1;
		return 1;
	}

	if (plc_equals_ignore_case(text, "false") || plc_equals_ignore_case(text, "off") ||
	    plc_equals_ignore_case(text, "no")) {
		*out = 0;
		return 1;
	}

	return 0;
}

static int plc_parse_int_text(const char *text, int *out)
{
	char *end = NULL;
	long value;

	if (!text || !out) {
		return 0;
	}

	value = strtol(text, &end, 10);
	if (end == text) {
		return 0;
	}

	while (end && *end && isspace((unsigned char)*end)) {
		++end;
	}

	if (end && *end != '\0') {
		return 0;
	}

	*out = (int)value;
	return 1;
}

static int plc_basic_param_apply(const char *key, const char *value, void *user_data)
{
	MS2PlcConfig *config = (MS2PlcConfig *)user_data;
	int int_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	if (plc_equals_ignore_case(key, "SampleRate")) {
		if (!plc_parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->sample_rate = int_value;
		return 0;
	}

	if (plc_equals_ignore_case(key, "Channel")) {
		if (!plc_parse_int_text(value, &int_value) || int_value <= 0 || int_value > 2) {
			return -1;
		}
		config->channel_count = int_value;
		return 0;
	}

	return 0;
}

static int plc_module_param_apply(const char *key, const char *value, void *user_data)
{
	MS2PlcConfig *config = (MS2PlcConfig *)user_data;
	int bool_value;
	int int_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	if (plc_equals_ignore_case(key, "plc_bypass")) {
		if (!plc_parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->bypass = bool_value ? true : false;
		return 0;
	}

	if (plc_equals_ignore_case(key, "plc_buffer_ms")) {
		if (!plc_parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->plc_buffer_ms = int_value;
		return 0;
	}

	return 0;
}

int ms2_plc_config_load_from_file(MS2PlcConfig *config, const char *path)
{
	const zzzt_audio_param_binding_t bindings[] = {
	    {"Basic", plc_basic_param_apply, config},
	    {"PLC", plc_module_param_apply, config},
	};

	if (!config || !path) {
		return -1;
	}

	return zzzt_audio_param_load_file(path, bindings, sizeof(bindings) / sizeof(bindings[0]));
}
