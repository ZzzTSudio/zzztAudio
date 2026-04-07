#include "../../../include/zzztAudio_algorithm/ms2_plc_process.h"
#include "../../../include/zzztAudio_param_load.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define MS2_PLC_PI 3.14159265358979323846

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

/* Radix-2 Cooley–Tukey; n must be a power of 2. */
static void ms2_fft_radix2_inplace(MS2Complex *a, size_t n, int inverse)
{
	size_t i;
	size_t j;
	double sign = inverse ? 1.0 : -1.0;

	j = 0;
	for (i = 1; i < n; ++i) {
		size_t bit = n >> 1;

		for (; (j & bit) != 0; bit >>= 1) {
			j ^= bit;
		}
		j ^= bit;
		if (i < j) {
			MS2Complex tmp = a[i];

			a[i] = a[j];
			a[j] = tmp;
		}
	}

	for (size_t len = 2; len <= n; len <<= 1) {
		double ang = sign * 2.0 * MS2_PLC_PI / (double)len;
		double wlen_re = cos(ang);
		double wlen_im = sin(ang);

		for (i = 0; i < n; i += len) {
			double w_re = 1.0;
			double w_im = 0.0;
			size_t half = len >> 1;
			size_t jj;

			for (jj = 0; jj < half; ++jj) {
				size_t u = i + jj;
				size_t v = u + half;
				double tr = w_re * a[v].re - w_im * a[v].im;
				double ti = w_re * a[v].im + w_im * a[v].re;

				a[v].re = a[u].re - tr;
				a[v].im = a[u].im - ti;
				a[u].re += tr;
				a[u].im += ti;
				{
					double nw_re = w_re * wlen_re - w_im * wlen_im;
					double nw_im = w_re * wlen_im + w_im * wlen_re;

					w_re = nw_re;
					w_im = nw_im;
				}
			}
		}
	}

	if (inverse) {
		double sc = 1.0 / (double)n;

		for (i = 0; i < n; ++i) {
			a[i].re *= sc;
			a[i].im *= sc;
		}
	}
}

/* Bluestein chirp FFT of h[m] = exp(-i*pi*m^2/N), m = -(N-1)..(N-1); L >= 3N-2, power of 2. */
static int ms2_bluestein_build_hfft(size_t N, size_t *L_out, MS2Complex **H_store)
{
	size_t lin = N + (2U * N - 1U) - 1U;
	size_t L = 1;

	while (L < lin) {
		L <<= 1;
	}

	{
		MS2Complex *hpad = (MS2Complex *)calloc(L, sizeof(MS2Complex));

		if (!hpad) {
			return -1;
		}

		{
			int j;

			for (j = -(int)(N - 1); j <= (int)(N - 1); ++j) {
				size_t idx = (size_t)(j + (int)(N - 1));
				double phi = MS2_PLC_PI * (double)j * (double)j / (double)N;

				/* W^{-j^2/2} with W=exp(-2*pi*i/N) equals exp(+i*pi*j^2/N). */
				hpad[idx].re = cos(phi);
				hpad[idx].im = sin(phi);
			}
		}

		ms2_fft_radix2_inplace(hpad, L, 0);
		*L_out = L;
		*H_store = hpad;
	}

	return 0;
}

static void ms2_bluestein_fft_forward(const MS2Complex *in, size_t N, size_t L, const MS2Complex *H_fft,
	MS2Complex *work, MS2Complex *out)
{
	size_t k;

	for (k = 0; k < L; ++k) {
		work[k].re = 0.0;
		work[k].im = 0.0;
	}

	for (k = 0; k < N; ++k) {
		double phi = MS2_PLC_PI * (double)k * (double)k / (double)N;
		double cr = cos(phi);
		double si = sin(phi);

		work[k].re = in[k].re * cr + in[k].im * si;
		work[k].im = in[k].im * cr - in[k].re * si;
	}

	ms2_fft_radix2_inplace(work, L, 0);

	for (k = 0; k < L; ++k) {
		double tr = work[k].re * H_fft[k].re - work[k].im * H_fft[k].im;
		double ti = work[k].re * H_fft[k].im + work[k].im * H_fft[k].re;

		work[k].re = tr;
		work[k].im = ti;
	}

	ms2_fft_radix2_inplace(work, L, 1);

	for (k = 0; k < N; ++k) {
		double phi = MS2_PLC_PI * (double)k * (double)k / (double)N;
		double cr = cos(phi);
		double si = sin(phi);
		size_t idx = k + (N - 1U);
		double wr = work[idx].re;
		double wi = work[idx].im;

		out[k].re = wr * cr + wi * si;
		out[k].im = wi * cr - wr * si;
	}
}

static void ms2_fft_real_forward_state(MS2PlcState *state, const int16_t *in, size_t n, MS2Complex *out)
{
	size_t i;
	MS2Complex *tmp = state->fft_line_n;

	if (!state->fft_hfft_n || !state->fft_work || n != state->plc_buffer_samples) {
		return;
	}

	for (i = 0; i < n; ++i) {
		tmp[i].re = (double)in[i];
		tmp[i].im = 0.0;
	}

	ms2_bluestein_fft_forward(tmp, n, state->fft_L_n, state->fft_hfft_n, state->fft_work, out);
}

/* inout length n = plc_out_samples (2 * plc_buffer_samples); must not use fft_line_n (only nbuf). */
static void ms2_fft_complex_inverse_state(MS2PlcState *state, MS2Complex *inout, size_t n, double *out)
{
	size_t i;
	double invN;

	if (!state->fft_hfft_2n || !state->fft_work || !inout || n != state->plc_out_samples) {
		return;
	}

	invN = 1.0 / (double)n;
	/* IDFT(x) = conj(DFT(conj(x))) / N; in-place on spectrum buffer fft_line_2n. */
	for (i = 0; i < n; ++i) {
		inout[i].im = -inout[i].im;
	}

	ms2_bluestein_fft_forward(inout, n, state->fft_L_2n, state->fft_hfft_2n, state->fft_work, inout);

	for (i = 0; i < n; ++i) {
		out[i] = inout[i].re * invN;
	}
}

static void ms2_plc_fftbf(MS2PlcState *state, const int16_t *input_buffer, int16_t *output_buffer, size_t input_buffer_len)
{
	size_t i;

	if (!state || !input_buffer || !output_buffer || input_buffer_len == 0) {
		return;
	}

	if (input_buffer_len != state->plc_buffer_samples || !state->fft_line_n || !state->fft_line_2n || !state->fft_time_2n) {
		return;
	}

	ms2_fft_real_forward_state(state, input_buffer, input_buffer_len, state->fft_line_n);

	for (i = 0; i < input_buffer_len; ++i) {
		double g = (double)state->config.energy_attenuation;

		state->fft_line_2n[2U * i].re = state->fft_line_n[i].re * g;
		state->fft_line_2n[2U * i].im = state->fft_line_n[i].im * g;
		state->fft_line_2n[2U * i + 1U].re = 0.0;
		state->fft_line_2n[2U * i + 1U].im = 0.0;
	}

	ms2_fft_complex_inverse_state(state, state->fft_line_2n, 2U * input_buffer_len,
		state->fft_time_2n);

	for (i = 0; i < 2U * input_buffer_len; ++i) {
		output_buffer[i] = ms2_clamp_i16(state->fft_time_2n[i]);
	}
}

static void ms2_plc_fft_free(MS2PlcState *state)
{
	free(state->fft_hfft_n);
	free(state->fft_hfft_2n);
	free(state->fft_work);
	free(state->fft_line_n);
	free(state->fft_line_2n);
	free(state->fft_time_2n);
	free(state->continuity_slide_scratch);
	state->fft_hfft_n = NULL;
	state->fft_hfft_2n = NULL;
	state->fft_work = NULL;
	state->fft_line_n = NULL;
	state->fft_line_2n = NULL;
	state->fft_time_2n = NULL;
	state->continuity_slide_scratch = NULL;
	state->fft_L_n = 0;
	state->fft_L_2n = 0;
	state->fft_L_max = 0;
}

static int ms2_plc_fft_alloc(MS2PlcState *state)
{
	size_t n = state->plc_buffer_samples;
	size_t n2 = state->plc_out_samples;

	if (ms2_bluestein_build_hfft(n, &state->fft_L_n, &state->fft_hfft_n) != 0) {
		return -1;
	}
	if (ms2_bluestein_build_hfft(n2, &state->fft_L_2n, &state->fft_hfft_2n) != 0) {
		free(state->fft_hfft_n);
		state->fft_hfft_n = NULL;
		return -1;
	}

	state->fft_L_max = state->fft_L_n;
	if (state->fft_L_2n > state->fft_L_max) {
		state->fft_L_max = state->fft_L_2n;
	}

	state->fft_work = (MS2Complex *)calloc(state->fft_L_max, sizeof(MS2Complex));
	state->fft_line_n = (MS2Complex *)calloc(n, sizeof(MS2Complex));
	state->fft_line_2n = (MS2Complex *)calloc(n2, sizeof(MS2Complex));
	state->fft_time_2n = (double *)calloc(n2, sizeof(double));
	state->continuity_slide_scratch = (int16_t *)calloc(n, sizeof(int16_t));

	if (!state->fft_work || !state->fft_line_n || !state->fft_line_2n || !state->fft_time_2n || !state->continuity_slide_scratch) {
		ms2_plc_fft_free(state);
		return -1;
	}

	return 0;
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

	if (ms2_plc_fft_alloc(state) != 0) {
		ms2_plc_uninit(state);
		return -1;
	}

	return 0;
}

void ms2_plc_uninit(MS2PlcState *state)
{
	if (!state) {
		return;
	}

	ms2_plc_fft_free(state);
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

	if (transition_samples > state->plc_buffer_samples || !state->continuity_slide_scratch) {
		return;
	}

	buffer = state->continuity_slide_scratch;
	memcpy(buffer, data + sample_count - transition_samples, transition_samples * sizeof(int16_t));
	memmove(data + transition_samples, data, (sample_count - transition_samples) * sizeof(int16_t));
	memcpy(data, state->continuity_buffer, transition_samples * sizeof(int16_t));
	memcpy(state->continuity_buffer, buffer, transition_samples * sizeof(int16_t));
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
