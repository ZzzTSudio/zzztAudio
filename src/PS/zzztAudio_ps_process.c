#include "../../include/zzztAudio_algorithm/zzztAudio_ps_process.h"
#include "../../include/zzztAudio_param_load.h"
#include "pitchshift_soundtouch.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { kStDrainChunk = 8192 };

static void ps_set_priming_target(PSStreamState* s);

static int ps_fifo_push(PSStreamState* s, float x)
{
	if (s->fifo_count >= PS_OUTPUT_FIFO_CAP) {
		s->fifo_overflow = 1;
		return -1;
	}
	const size_t w = (s->fifo_head + s->fifo_count) % PS_OUTPUT_FIFO_CAP;
	s->fifo[w] = x;
	s->fifo_count++;
	return 0;
}

static size_t ps_fifo_pop(PSStreamState* s, float* out, size_t max_out)
{
	const size_t n = s->fifo_count < max_out ? s->fifo_count : max_out;
	for (size_t i = 0; i < n; i++) {
		out[i] = s->fifo[s->fifo_head];
		s->fifo_head = (s->fifo_head + 1U) % PS_OUTPUT_FIFO_CAP;
	}
	s->fifo_count -= n;
	return n;
}

static void ps_drain_st_to_fifo(PSStreamState* s)
{
	float tmp[kStDrainChunk];

	if (!s->st) {
		return;
	}

	for (;;) {
		const unsigned avail = pitchshift_st_num_samples(s->st);
		if (avail == 0U) {
			break;
		}
		const unsigned take = avail > (unsigned)kStDrainChunk ? (unsigned)kStDrainChunk : avail;
		const unsigned got = pitchshift_st_receive_samples(s->st, tmp, take);
		if (got == 0U) {
			break;
		}
		for (unsigned i = 0; i < got; i++) {
			if (ps_fifo_push(s, tmp[i]) != 0) {
				return;
			}
		}
	}
}

static int ps_engine_open(PSStreamState* s)
{
	if (s->cfg.bypass) {
		return 0;
	}
	if (s->cfg.sample_rate_hz <= 0 || s->cfg.channel_count <= 0) {
		return -1;
	}
	s->st = pitchshift_st_create();
	if (!s->st) {
		return -1;
	}
	pitchshift_st_set_sample_rate(s->st, (unsigned)s->cfg.sample_rate_hz);
	pitchshift_st_set_channels(s->st, (unsigned)s->cfg.channel_count);
	pitchshift_st_set_pitch_semitones(s->st, s->cfg.pitch_ctl);
	pitchshift_st_tune_for_streaming(s->st);
	return 0;
}

void ps_stream_init(PSStreamState* s)
{
	if (!s) {
		return;
	}
	memset(s, 0, sizeof(*s));
}

int ps_stream_apply_config(PSStreamState* s, const PSConfig* cfg)
{
	if (!s || !cfg) {
		return -1;
	}
	pitchshift_st_destroy(s->st);
	s->st = NULL;
	s->fifo_head = 0;
	s->fifo_count = 0;
	s->fifo_overflow = 0;
	s->priming_done = 0;
	s->output_underrun = 0;
	s->post_prime_fade_remaining = 0;
	s->hold_valid = 0;
	s->hold_last[0] = 0.0f;
	s->hold_last[1] = 0.0f;
	memcpy(&s->cfg, cfg, sizeof(PSConfig));
	ps_set_priming_target(s);
	return ps_engine_open(s);
}

void ps_stream_reset(PSStreamState* s)
{
	if (!s) {
		return;
	}
	pitchshift_st_destroy(s->st);
	s->st = NULL;
	s->fifo_head = 0;
	s->fifo_count = 0;
	s->fifo_overflow = 0;
	s->priming_done = 0;
	s->output_underrun = 0;
	s->post_prime_fade_remaining = 0;
	s->hold_valid = 0;
	s->hold_last[0] = 0.0f;
	s->hold_last[1] = 0.0f;
	ps_set_priming_target(s);
	(void)ps_engine_open(s);
}

void ps_stream_uninit(PSStreamState* s)
{
	if (!s) {
		return;
	}
	pitchshift_st_destroy(s->st);
	s->st = NULL;
	s->fifo_head = 0;
	s->fifo_count = 0;
}

void ps_stream_end_input(PSStreamState* s)
{
	if (!s || s->cfg.bypass || !s->st) {
		return;
	}
	pitchshift_st_flush(s->st);
}

size_t ps_stream_feed(PSStreamState* s, const float* in, size_t in_samples, float* out, size_t max_out)
{
	if (!s || !out) {
		return 0U;
	}

	if (in_samples == 0U || in == NULL) {
		return 0U;
	}

	if (max_out < in_samples) {
		return 0U;
	}

	if (s->cfg.bypass) {
		memcpy(out, in, in_samples * sizeof(float));
		return in_samples;
	}

	if (s->st == NULL) {
		memset(out, 0, in_samples * sizeof(float));
		return in_samples;
	}

	pitchshift_st_put_samples(s->st, in, (unsigned)in_samples);
	ps_drain_st_to_fifo(s);

	if (!s->priming_done && s->fifo_count >= s->priming_target_samples) {
		s->priming_done = 1;
		s->post_prime_fade_remaining = PS_STREAM_POST_PRIME_FADE_SAMPLES;
	}

	if (!s->priming_done) {
		memset(out, 0, in_samples * sizeof(float));
		return in_samples;
	}

	const size_t got = ps_fifo_pop(s, out, in_samples);
	if (got < in_samples) {
		s->output_underrun = 1;
		int ch = s->cfg.channel_count;
		if (ch < 1) {
			ch = 1;
		}
		if (ch > 2) {
			ch = 2;
		}
		for (size_t i = got; i < in_samples; i++) {
			if (s->hold_valid) {
				out[i] = s->hold_last[i % (size_t)ch];
			} else {
				out[i] = 0.0f;
			}
		}
	}

	for (size_t i = 0; i < in_samples && s->post_prime_fade_remaining > 0; i++) {
		const int k = PS_STREAM_POST_PRIME_FADE_SAMPLES - s->post_prime_fade_remaining + 1;
		const float g = (float)k / (float)PS_STREAM_POST_PRIME_FADE_SAMPLES;
		out[i] *= g;
		s->post_prime_fade_remaining--;
	}

	{
		int ch = s->cfg.channel_count;
		if (ch < 1) {
			ch = 1;
		}
		if (ch > 2) {
			ch = 2;
		}
		if (in_samples >= (size_t)ch) {
			for (int c = 0; c < ch; c++) {
				s->hold_last[c] = out[in_samples - (size_t)ch + (size_t)c];
			}
			s->hold_valid = 1;
		}
	}

	return in_samples;
}

size_t ps_stream_drain(PSStreamState* s, float* out, size_t max_out)
{
	if (!s || !out || max_out == 0U) {
		return 0U;
	}
	if (!s->cfg.bypass && s->st != NULL) {
		ps_drain_st_to_fifo(s);
	}
	return ps_fifo_pop(s, out, max_out);
}

void ps_config_reset(PSConfig* config, int sample_rate_hz)
{
	if (!config) {
		return;
	}
	memset(config, 0, sizeof(*config));
	if (sample_rate_hz > 0) {
		config->sample_rate_hz = sample_rate_hz;
	}
	config->channel_count = 1;
	config->bypass = 0;
	config->pitch_ctl = 0.0f;
}

size_t ps_frame_total_samples(const PSConfig* config)
{
	size_t per_ch;

	if (!config || config->sample_rate_hz <= 0 || config->channel_count <= 0) {
		return 0;
	}

	per_ch = (size_t)config->sample_rate_hz * (size_t)PS_FRAME_MS_FIXED / 1000U;
	return per_ch * (size_t)config->channel_count;
}

static void ps_set_priming_target(PSStreamState* s)
{
	const size_t ft = ps_frame_total_samples(&s->cfg);

	if (ft == 0U) {
		s->priming_target_samples = (size_t)PS_STREAM_PRIME_FRAMES * 160U;
	} else {
		s->priming_target_samples = ft * (size_t)PS_STREAM_PRIME_FRAMES;
	}
	if (s->priming_target_samples > PS_OUTPUT_FIFO_CAP / 2U) {
		s->priming_target_samples = PS_OUTPUT_FIFO_CAP / 2U;
	}
}

static int ps_equals_ignore_case(const char* a, const char* b)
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

static int ps_parse_bool_text(const char* text, int* out)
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

	if (ps_equals_ignore_case(text, "true") || ps_equals_ignore_case(text, "on") ||
	    ps_equals_ignore_case(text, "yes")) {
		*out = 1;
		return 1;
	}

	if (ps_equals_ignore_case(text, "false") || ps_equals_ignore_case(text, "off") ||
	    ps_equals_ignore_case(text, "no")) {
		*out = 0;
		return 1;
	}

	return 0;
}

static int ps_parse_int_text(const char* text, int* out)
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

static int ps_parse_float_text(const char* text, float* out)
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

static int ps_basic_param_apply(const char* key, const char* value, void* user_data)
{
	PSConfig* config = (PSConfig*)user_data;
	int int_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	if (ps_equals_ignore_case(key, "SampleRate")) {
		if (!ps_parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->sample_rate_hz = int_value;
		return 0;
	}

	if (ps_equals_ignore_case(key, "Channel")) {
		if (!ps_parse_int_text(value, &int_value) || int_value <= 0 || int_value > 2) {
			return -1;
		}
		config->channel_count = int_value;
		return 0;
	}

	return 0;
}

static int ps_module_param_apply(const char* key, const char* value, void* user_data)
{
	PSConfig* config = (PSConfig*)user_data;
	int bool_value;
	float float_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	if (ps_equals_ignore_case(key, "ps_bypass")) {
		if (!ps_parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->bypass = bool_value;
		return 0;
	}

	if (ps_equals_ignore_case(key, "ps_pitch_ctl")) {
		if (!ps_parse_float_text(value, &float_value)) {
			return -1;
		}
		config->pitch_ctl = float_value;
		return 0;
	}

	return 0;
}

int ps_config_load_from_file(PSConfig* config, const char* path)
{
	const zzzt_audio_param_binding_t bindings[] = {
	    {"Basic", ps_basic_param_apply, config},
	    {"PS", ps_module_param_apply, config},
	};

	if (!config || !path) {
		return -1;
	}

	return zzzt_audio_param_load_file(path, bindings, sizeof(bindings) / sizeof(bindings[0]));
}
