#include "../../include/zzztAudio_algorithm/zzztAudio_drb_process.h"
#include "../../include/zzztAudio_param_load.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static void fft512_inplace(float (*a)[2], int inverse) {
	const unsigned int n = DEREVERB_SPEC_FFT_SIZE;
	unsigned int j = 0;
	for (unsigned int i = 1; i < n; i++) {
		unsigned int bit = n >> 1;
		for (; j & bit; bit >>= 1) {
			j ^= bit;
		}
		j ^= bit;
		if (i < j) {
			float tr = a[i][0];
			float ti = a[i][1];
			a[i][0] = a[j][0];
			a[i][1] = a[j][1];
			a[j][0] = tr;
			a[j][1] = ti;
		}
	}
	for (unsigned int len = 2; len <= n; len <<= 1) {
		float ang = (inverse ? 2.0f : -2.0f) * (float)M_PI / (float)len;
		float wlenr = cosf(ang);
		float wleni = sinf(ang);
		for (unsigned int i = 0; i < n; i += len) {
			float wr = 1.0f;
			float wi = 0.0f;
			for (unsigned int k = 0; k < len / 2; k++) {
				unsigned int u = i + k;
				unsigned int v = u + len / 2;
				float tr = wr * a[v][0] - wi * a[v][1];
				float ti = wr * a[v][1] + wi * a[v][0];
				float ur = a[u][0];
				float ui = a[u][1];
				a[u][0] = ur + tr;
				a[u][1] = ui + ti;
				a[v][0] = ur - tr;
				a[v][1] = ui - ti;
				float nwr = wr * wlenr - wi * wleni;
				wi = wr * wleni + wi * wlenr;
				wr = nwr;
			}
		}
	}
	if (inverse) {
		const float invn = 1.0f / (float)n;
		for (unsigned int i = 0; i < n; i++) {
			a[i][0] *= invn;
			a[i][1] *= invn;
		}
	}
}

static void run_spectral_frame(DereverbSpectralState* state, const float* frame_time, float* synth) {
	float frame_pow = 0.0f;
	for (int i = 0; i < DEREVERB_SPEC_FFT_SIZE; i++) {
		const float w = frame_time[i] * state->win_sqrt[i];
		state->fft_work[i][0] = w;
		state->fft_work[i][1] = 0.0f;
		frame_pow += w * w;
	}
	frame_pow /= (float)DEREVERB_SPEC_FFT_SIZE;

	fft512_inplace(state->fft_work, 0);

	float mag2_bins[DEREVERB_SPEC_NUM_BINS];
	mag2_bins[0] = state->fft_work[0][0] * state->fft_work[0][0];
	mag2_bins[DEREVERB_SPEC_FFT_SIZE / 2] =
	    state->fft_work[DEREVERB_SPEC_FFT_SIZE / 2][0] * state->fft_work[DEREVERB_SPEC_FFT_SIZE / 2][0];
	for (int k = 1; k < DEREVERB_SPEC_FFT_SIZE / 2; k++) {
		const float re = state->fft_work[k][0];
		const float im = state->fft_work[k][1];
		mag2_bins[k] = re * re + im * im;
	}

	const int noise_update =
	    (frame_pow < state->noise_floor_track * 5.0f + 1.0e-10f) && !state->bypass;
	const float ns = state->noise_smooth;

	if (!state->bypass) {
		if (noise_update) {
			for (int k = 0; k < DEREVERB_SPEC_NUM_BINS; k++) {
				state->noise_psd[k] = ns * state->noise_psd[k] + (1.0f - ns) * mag2_bins[k];
			}
		} else {
			for (int k = 0; k < DEREVERB_SPEC_NUM_BINS; k++) {
				state->noise_psd[k] =
				    fminf(state->noise_psd[k] * 1.002f, mag2_bins[k] * 2.0f + 1.0e-12f);
			}
		}
	}

	state->noise_floor_track =
	    0.995f * state->noise_floor_track + 0.005f * frame_pow;

	if (!state->bypass) {
		const float alpha = state->alpha_over_sub;
		const float beta = state->beta_floor;
		{
			const float m2 = mag2_bins[0];
			const float enh = fmaxf(m2 - alpha * state->noise_psd[0], beta * m2);
			const float sc = sqrtf(enh / fmaxf(m2, 1.0e-20f));
			state->fft_work[0][0] *= sc;
			state->fft_work[0][1] = 0.0f;
		}
		{
			const int k = DEREVERB_SPEC_FFT_SIZE / 2;
			const float m2 = mag2_bins[k];
			const float enh = fmaxf(m2 - alpha * state->noise_psd[k], beta * m2);
			const float sc = sqrtf(enh / fmaxf(m2, 1.0e-20f));
			state->fft_work[k][0] *= sc;
			state->fft_work[k][1] = 0.0f;
		}
		for (int k = 1; k < DEREVERB_SPEC_FFT_SIZE / 2; k++) {
			const float m2 = mag2_bins[k];
			const float enh = fmaxf(m2 - alpha * state->noise_psd[k], beta * m2);
			const float sc = sqrtf(enh / fmaxf(m2, 1.0e-20f));
			state->fft_work[k][0] *= sc;
			state->fft_work[k][1] *= sc;
		}
		for (int k = 1; k < DEREVERB_SPEC_FFT_SIZE / 2; k++) {
			const int km = DEREVERB_SPEC_FFT_SIZE - k;
			state->fft_work[km][0] = state->fft_work[k][0];
			state->fft_work[km][1] = -state->fft_work[k][1];
		}
	}

	fft512_inplace(state->fft_work, 1);

	for (int i = 0; i < DEREVERB_SPEC_FFT_SIZE; i++) {
		synth[i] = state->fft_work[i][0] * state->win_sqrt[i];
	}
}

void dereverb_spectral_init(DereverbSpectralState* state) {
	memset(state, 0, sizeof(*state));
	state->alpha_over_sub = 2.5f;
	state->beta_floor = 0.03f;
	state->noise_smooth = 0.92f;
	dereverb_spectral_reset(state);
}

void dereverb_spectral_reset(DereverbSpectralState* state) {
	const int bypass = state->bypass;
	const float alpha = state->alpha_over_sub;
	const float beta = state->beta_floor;
	const float ns = state->noise_smooth;
	memset(state->noise_psd, 0, sizeof(state->noise_psd));
	memset(state->fft_work, 0, sizeof(state->fft_work));
	state->noise_floor_track = 1.0e-4f;
	for (int k = 0; k < DEREVERB_SPEC_NUM_BINS; k++) {
		state->noise_psd[k] = 1.0e-8f;
	}
	for (int i = 0; i < DEREVERB_SPEC_FFT_SIZE; i++) {
		const float h =
		    0.5f * (1.0f - cosf(2.0f * (float)M_PI * (float)i / (float)DEREVERB_SPEC_FFT_SIZE));
		state->win_sqrt[i] = sqrtf(fmaxf(h, 1.0e-8f));
	}
	state->bypass = bypass;
	state->alpha_over_sub = alpha;
	state->beta_floor = beta;
	state->noise_smooth = ns;
}

void dereverb_spectral_set_bypass(DereverbSpectralState* state, int bypass) {
	state->bypass = bypass ? 1 : 0;
}

void dereverb_spectral_set_strength(DereverbSpectralState* state, float strength) {
	if (strength < 0.0f) {
		strength = 0.0f;
	}
	if (strength > 1.0f) {
		strength = 1.0f;
	}
	state->alpha_over_sub = 1.6f + strength * 2.4f;
	state->beta_floor = 0.06f - strength * 0.045f;
	if (state->beta_floor < 0.012f) {
		state->beta_floor = 0.012f;
	}
}

void dereverb_spectral_set_noise_smooth(DereverbSpectralState* state, float noise_smooth) {
	if (!state) {
		return;
	}
	if (noise_smooth < 0.70f) {
		noise_smooth = 0.70f;
	}
	if (noise_smooth > 0.995f) {
		noise_smooth = 0.995f;
	}
	state->noise_smooth = noise_smooth;
}

void drb_apply_config_to_spec(const DRBConfig* config, DereverbSpectralState* state) {
	if (!config || !state) {
		return;
	}
	dereverb_spectral_init(state);
	if (config->bypass) {
		dereverb_spectral_set_bypass(state, 1);
	} else {
		dereverb_spectral_set_bypass(state, 0);
		dereverb_spectral_set_strength(state, config->strength);
		dereverb_spectral_set_noise_smooth(state, config->noise_smooth);
	}
}

void dereverb_spectral_process(DereverbSpectralState* state, const float* input, float* output, size_t sample_count) {
	if (state->bypass) {
		memcpy(output, input, sample_count * sizeof(float));
		return;
	}

	float ola[DEREVERB_SPEC_FFT_SIZE];
	float frame[DEREVERB_SPEC_FFT_SIZE];
	float synth[DEREVERB_SPEC_FFT_SIZE];
	memset(ola, 0, sizeof(ola));
	size_t out_pos = 0;
	size_t t = 0;

	while (out_pos < sample_count) {
		for (int i = 0; i < DEREVERB_SPEC_FFT_SIZE; i++) {
			const size_t idx = t + (size_t)i;
			frame[i] = idx < sample_count ? input[idx] : 0.0f;
		}

		run_spectral_frame(state, frame, synth);

		for (int i = 0; i < DEREVERB_SPEC_FFT_SIZE; i++) {
			ola[i] += synth[i];
		}

		const int hop = DEREVERB_SPEC_HOP_SIZE;
		for (int i = 0; i < hop && out_pos < sample_count; i++) {
			output[out_pos++] = ola[i];
		}
		memmove(ola, ola + hop, (size_t)(DEREVERB_SPEC_FFT_SIZE - hop) * sizeof(float));
		memset(ola + (DEREVERB_SPEC_FFT_SIZE - hop), 0, (size_t)hop * sizeof(float));
		t += (size_t)hop;
	}
}

#define DRB_FIFO_CAP 65536U

static int drb_fifo_push(DereverbSpectralStreamState* s, float x) {
	if (s->fifo_count >= DRB_FIFO_CAP) {
		s->fifo_overflow = 1;
		return -1;
	}
	const size_t w = (s->fifo_head + s->fifo_count) % DRB_FIFO_CAP;
	s->fifo[w] = x;
	s->fifo_count++;
	return 0;
}

static size_t drb_fifo_pop(DereverbSpectralStreamState* s, float* out, size_t max_out) {
	const size_t n = s->fifo_count < max_out ? s->fifo_count : max_out;
	for (size_t i = 0; i < n; i++) {
		out[i] = s->fifo[s->fifo_head];
		s->fifo_head = (s->fifo_head + 1U) % DRB_FIFO_CAP;
	}
	s->fifo_count -= n;
	return n;
}

static void drb_stream_advance(DereverbSpectralStreamState* s) {
	float frame[DEREVERB_SPEC_FFT_SIZE];
	float synth[DEREVERB_SPEC_FFT_SIZE];
	const int hop = DEREVERB_SPEC_HOP_SIZE;

	while (1) {
		if (!s->eof) {
			if (s->t + (size_t)DEREVERB_SPEC_FFT_SIZE > s->in_len) {
				break;
			}
		} else {
			if (s->out_pos >= s->target_out) {
				break;
			}
		}

		const size_t t = s->t;
		for (int i = 0; i < DEREVERB_SPEC_FFT_SIZE; i++) {
			const size_t idx = t + (size_t)i;
			frame[i] = idx < s->in_len ? s->in_buf[idx] : 0.0f;
		}

		run_spectral_frame(&s->spec, frame, synth);

		for (int i = 0; i < DEREVERB_SPEC_FFT_SIZE; i++) {
			s->ola[i] += synth[i];
		}

		for (int i = 0; i < hop; i++) {
			if (s->eof && s->out_pos >= s->target_out) {
				break;
			}
			if (drb_fifo_push(s, s->ola[i]) != 0) {
				return;
			}
			s->out_pos++;
		}
		memmove(s->ola, s->ola + hop, (size_t)(DEREVERB_SPEC_FFT_SIZE - hop) * sizeof(float));
		memset(s->ola + (DEREVERB_SPEC_FFT_SIZE - hop), 0, (size_t)hop * sizeof(float));
		s->t += (size_t)hop;
	}
}

void dereverb_spectral_stream_init(DereverbSpectralStreamState* s) {
	memset(s, 0, sizeof(*s));
	dereverb_spectral_init(&s->spec);
	s->in_cap = 8192U;
	s->in_buf = (float*)malloc(s->in_cap * sizeof(float));
}

void dereverb_spectral_stream_uninit(DereverbSpectralStreamState* s) {
	free(s->in_buf);
	s->in_buf = NULL;
	s->in_cap = 0;
}

void dereverb_spectral_stream_reset(DereverbSpectralStreamState* s) {
	dereverb_spectral_reset(&s->spec);
	memset(s->ola, 0, sizeof(s->ola));
	s->t = 0;
	s->in_len = 0;
	s->target_out = 0;
	s->out_pos = 0;
	s->eof = 0;
	s->fifo_overflow = 0;
	s->fifo_head = 0;
	s->fifo_count = 0;
}

void dereverb_spectral_stream_end_input(DereverbSpectralStreamState* s) {
	if (s->spec.bypass) {
		return;
	}
	s->eof = 1;
	s->target_out = s->in_len;
	drb_stream_advance(s);
}

size_t dereverb_spectral_stream_drain(DereverbSpectralStreamState* s, float* out, size_t max_out) {
	return drb_fifo_pop(s, out, max_out);
}

size_t dereverb_spectral_stream_feed(DereverbSpectralStreamState* s, const float* in, size_t in_samples, float* out,
    size_t max_out) {
	if (s->spec.bypass) {
		if (in_samples == 0U || in == NULL) {
			return 0U;
		}
		const size_t n = in_samples < max_out ? in_samples : max_out;
		memcpy(out, in, n * sizeof(float));
		return n;
	}

	if (in_samples > 0U && in != NULL) {
		while (s->in_len + in_samples > s->in_cap) {
			size_t ncap = s->in_cap * 2U;
			if (ncap < s->in_len + in_samples) {
				ncap = s->in_len + in_samples + 4096U;
			}
			float* nb = (float*)realloc(s->in_buf, ncap * sizeof(float));
			if (nb == NULL) {
				return 0U;
			}
			s->in_buf = nb;
			s->in_cap = ncap;
		}
		memcpy(s->in_buf + s->in_len, in, in_samples * sizeof(float));
		s->in_len += in_samples;
	}

	drb_stream_advance(s);
	return drb_fifo_pop(s, out, max_out);
}

static int drb_equals_ignore_case(const char* a, const char* b)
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

static int drb_parse_bool_text(const char* text, int* out)
{
	long value;
	char* end = NULL;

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

	if (drb_equals_ignore_case(text, "true") || drb_equals_ignore_case(text, "on") ||
	    drb_equals_ignore_case(text, "yes")) {
		*out = 1;
		return 1;
	}

	if (drb_equals_ignore_case(text, "false") || drb_equals_ignore_case(text, "off") ||
	    drb_equals_ignore_case(text, "no")) {
		*out = 0;
		return 1;
	}

	return 0;
}

static int drb_parse_int_text(const char* text, int* out)
{
	char* end = NULL;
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

static int drb_parse_float_text(const char* text, float* out)
{
	char* end = NULL;
	float value;

	if (!text || !out) {
		return 0;
	}

	value = strtof(text, &end);
	if (end == text) {
		return 0;
	}

	while (end && *end && isspace((unsigned char)*end)) {
		++end;
	}

	if (end && *end != '\0') {
		return 0;
	}

	*out = value;
	return 1;
}

static int drb_basic_param_apply(const char* key, const char* value, void* user_data)
{
	DRBConfig* config = (DRBConfig*)user_data;
	int int_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	if (drb_equals_ignore_case(key, "SampleRate")) {
		if (!drb_parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->sample_rate_hz = int_value;
		return 0;
	}

	if (drb_equals_ignore_case(key, "Channel")) {
		if (!drb_parse_int_text(value, &int_value) || int_value <= 0 || int_value > 2) {
			return -1;
		}
		config->channel_count = int_value;
		return 0;
	}

	return 0;
}

static int drb_module_param_apply(const char* key, const char* value, void* user_data)
{
	DRBConfig* config = (DRBConfig*)user_data;
	int bool_value;
	float float_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	if (drb_equals_ignore_case(key, "drb_bypass")) {
		if (!drb_parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->bypass = bool_value;
		return 0;
	}

	if (drb_equals_ignore_case(key, "drb_strength")) {
		if (!drb_parse_float_text(value, &float_value)) {
			return -1;
		}
		config->strength = float_value;
		return 0;
	}

	if (drb_equals_ignore_case(key, "drb_noise_smooth")) {
		if (!drb_parse_float_text(value, &float_value)) {
			return -1;
		}
		config->noise_smooth = float_value;
		return 0;
	}

	return 0;
}

void drb_config_reset(DRBConfig* config, int sample_rate_hz)
{
	if (!config) {
		return;
	}

	memset(config, 0, sizeof(*config));
	config->sample_rate_hz = sample_rate_hz > 0 ? sample_rate_hz : DEREVERB_SPEC_SAMPLE_RATE;
	config->channel_count = 1;
	config->bypass = 0;
	config->strength = 0.5f;
	config->noise_smooth = 0.92f;
}

int drb_config_load_from_file(DRBConfig* config, const char* path)
{
	const zzzt_audio_param_binding_t bindings[] = {
	    {"Basic", drb_basic_param_apply, config},
	    {"DRB", drb_module_param_apply, config},
	};

	if (!config || !path) {
		return -1;
	}

	return zzzt_audio_param_load_file(path, bindings, sizeof(bindings) / sizeof(bindings[0]));
}

size_t drb_frame_total_samples(const DRBConfig* config)
{
	size_t per_ch;

	if (!config || config->sample_rate_hz <= 0 || config->channel_count <= 0) {
		return 0;
	}

	per_ch = (size_t)config->sample_rate_hz * (size_t)DRB_FRAME_MS_FIXED / 1000U;
	return per_ch * (size_t)config->channel_count;
}
