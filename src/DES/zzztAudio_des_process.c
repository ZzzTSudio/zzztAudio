#include "../../include/zzztAudio_algorithm/zzztAudio_des_process.h"
#include "../../include/zzztAudio_param_load.h"
#include "nebula_deesser.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define DES_DEFAULT_SAMPLE_RATE 16000
/** 与 WebRTC 系模块一致，帧长固定 10 ms，不从配置文件读取 */
#define DES_FRAME_MS_FIXED 10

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

static int parse_bool_text(const char *text, bool *out)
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

	if (equals_ignore_case(text, "true") || equals_ignore_case(text, "on") ||
	    equals_ignore_case(text, "yes")) {
		*out = true;
		return 1;
	}

	if (equals_ignore_case(text, "false") || equals_ignore_case(text, "off") ||
	    equals_ignore_case(text, "no")) {
		*out = false;
		return 1;
	}

	return 0;
}

static int parse_int_text(const char *text, int *out)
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

static int parse_double_text(const char *text, double *out)
{
	char *end = NULL;
	double value;

	if (!text || !out) {
		return 0;
	}

	value = strtod(text, &end);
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

static int des_basic_param_apply(const char *key, const char *value, void *user_data)
{
	DESConfig *config = (DESConfig *)user_data;
	int int_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	if (equals_ignore_case(key, "SampleRate")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->sample_rate_hz = int_value;
		return 0;
	}

	if (equals_ignore_case(key, "Channel")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0 ||
		    int_value > 2) {
			return -1;
		}
		config->channel_count = int_value;
		return 0;
	}

	return 0;
}

static int des_module_param_apply(const char *key, const char *value, void *user_data)
{
	DESConfig *config = (DESConfig *)user_data;
	bool bool_value;
	double dbl_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	if (equals_ignore_case(key, "des_bypass")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->bypass = bool_value;
		return 0;
	}

	if (equals_ignore_case(key, "des_freq_min_hz")) {
		if (!parse_double_text(value, &dbl_value)) {
			return -1;
		}
		config->freq_min_hz = dbl_value;
		return 0;
	}

	if (equals_ignore_case(key, "des_freq_max_hz")) {
		if (!parse_double_text(value, &dbl_value)) {
			return -1;
		}
		config->freq_max_hz = dbl_value;
		return 0;
	}

	if (equals_ignore_case(key, "des_threshold_db")) {
		if (!parse_double_text(value, &dbl_value)) {
			return -1;
		}
		config->threshold_db = dbl_value;
		return 0;
	}

	if (equals_ignore_case(key, "des_max_reduction_db")) {
		if (!parse_double_text(value, &dbl_value)) {
			return -1;
		}
		config->max_reduction_db = dbl_value;
		return 0;
	}

	if (equals_ignore_case(key, "des_relative_threshold")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->relative_threshold = bool_value ? 1 : 0;
		return 0;
	}

	if (equals_ignore_case(key, "des_use_peak_detector")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->use_peak_detector = bool_value ? 1 : 0;
		return 0;
	}

	if (equals_ignore_case(key, "des_wide_mode")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->wide_mode = bool_value ? 1 : 0;
		return 0;
	}

	if (equals_ignore_case(key, "des_cut_width")) {
		if (!parse_double_text(value, &dbl_value)) {
			return -1;
		}
		config->cut_width = dbl_value;
		return 0;
	}

	if (equals_ignore_case(key, "des_cut_depth")) {
		if (!parse_double_text(value, &dbl_value)) {
			return -1;
		}
		config->cut_depth = dbl_value;
		return 0;
	}

	if (equals_ignore_case(key, "des_stereo_link")) {
		if (!parse_double_text(value, &dbl_value)) {
			return -1;
		}
		config->stereo_link = dbl_value;
		return 0;
	}

	if (equals_ignore_case(key, "des_lookahead_ms")) {
		if (!parse_double_text(value, &dbl_value)) {
			return -1;
		}
		config->lookahead_ms = dbl_value;
		return 0;
	}

	if (equals_ignore_case(key, "des_env_attack_ms")) {
		if (!parse_double_text(value, &dbl_value)) {
			return -1;
		}
		config->env_attack_ms = dbl_value;
		return 0;
	}

	if (equals_ignore_case(key, "des_env_release_ms")) {
		if (!parse_double_text(value, &dbl_value)) {
			return -1;
		}
		config->env_release_ms = dbl_value;
		return 0;
	}

	return 0;
}

int des_config_load_from_file(DESConfig *config, const char *path)
{
	const zzzt_audio_param_binding_t bindings[] = {
	    {"Basic", des_basic_param_apply, config},
	    {"DES", des_module_param_apply, config},
	};

	if (!config || !path) {
		return -1;
	}

	return zzzt_audio_param_load_file(path, bindings,
					  sizeof(bindings) / sizeof(bindings[0]));
}

void des_config_reset(DESConfig *config, int sample_rate_hz)
{
	if (!config) {
		return;
	}

	memset(config, 0, sizeof(*config));
	config->sample_rate_hz = sample_rate_hz;
	config->channel_count = 1;
	config->bypass = false;
	config->freq_min_hz = 4500.0;
	config->freq_max_hz = 11000.0;
	config->threshold_db = -20.0;
	config->max_reduction_db = 14.0;
	config->relative_threshold = 1;
	config->use_peak_detector = 0;
	config->wide_mode = 0;
	config->cut_width = 0.45;
	config->cut_depth = 1.0;
	config->stereo_link = 1.0;
	config->lookahead_ms = 3.0;
	config->env_attack_ms = 0.5;
	config->env_release_ms = 80.0;
}

size_t des_frame_total_samples(const DESConfig *config)
{
	size_t per_ch;

	if (!config || config->sample_rate_hz <= 0 || config->channel_count <= 0) {
		return 0;
	}

	per_ch = (size_t)((config->sample_rate_hz * DES_FRAME_MS_FIXED) / 1000);
	return per_ch * (size_t)config->channel_count;
}

static void des_to_nebula_params(const DESConfig *c, NebulaDeesserParams *p)
{
	memset(p, 0, sizeof(*p));
	p->sample_rate_hz = (double)c->sample_rate_hz;
	p->freq_min_hz = c->freq_min_hz;
	p->freq_max_hz = c->freq_max_hz;
	p->threshold_db = c->threshold_db;
	p->max_reduction_db = c->max_reduction_db;
	p->relative_threshold = c->relative_threshold;
	p->use_peak_detector = c->use_peak_detector;
	p->wide_mode = c->wide_mode;
	p->cut_width = c->cut_width;
	p->cut_depth = c->cut_depth;
	p->stereo_link = c->stereo_link;
	p->lookahead_ms = c->lookahead_ms;
	p->env_attack_ms = c->env_attack_ms;
	p->env_release_ms = c->env_release_ms;
}

static int16_t double_to_s16(double x)
{
	if (x > 1.0) {
		x = 1.0;
	}
	if (x < -1.0) {
		x = -1.0;
	}
	{
		double s = x * 32768.0;
		if (s >= 0.0) {
			s += 0.5;
		} else {
			s -= 0.5;
		}
		{
			long v = (long)s;
			if (v > 32767) {
				v = 32767;
			}
			if (v < -32768) {
				v = -32768;
			}
			return (int16_t)v;
		}
	}
}

int des_init(DESState *state, const DESConfig *config)
{
	NebulaDeesser *d;
	size_t total;
	NebulaDeesserParams np;

	if (!state || !config) {
		return -1;
	}

	if (config->channel_count != 1 && config->channel_count != 2) {
		return -1;
	}

	if (config->sample_rate_hz <= 0) {
		return -1;
	}

	total = des_frame_total_samples(config);
	if (total == 0) {
		return -1;
	}

	memset(state, 0, sizeof(*state));
	state->config = *config;
	state->frame_samples =
	    (size_t)((config->sample_rate_hz * DES_FRAME_MS_FIXED) / 1000);

	state->pcm_frame = (int16_t *)malloc(sizeof(int16_t) * total);
	if (!state->pcm_frame) {
		return -1;
	}

	if (config->bypass) {
		state->impl = NULL;
		return 0;
	}

	d = nebula_deesser_create((double)config->sample_rate_hz);
	if (!d) {
		free(state->pcm_frame);
		state->pcm_frame = NULL;
		return -1;
	}

	des_to_nebula_params(config, &np);
	nebula_deesser_set_params(d, &np);
	state->impl = d;
	return 0;
}

size_t des_process(DESState *state, size_t samples_read)
{
	size_t i;
	NebulaDeesser *d;

	if (!state || !state->pcm_frame) {
		return 0;
	}

	if (samples_read == 0) {
		return 0;
	}

	if (state->config.bypass) {
		return samples_read;
	}

	d = (NebulaDeesser *)state->impl;
	if (!d) {
		return 0;
	}

	if (state->config.channel_count == 1) {
		for (i = 0; i < samples_read; ++i) {
			double x =
			    (double)state->pcm_frame[i] * (1.0 / 32768.0);
			nebula_deesser_process_frame(d, &x, &x);
			state->pcm_frame[i] = double_to_s16(x);
		}
	} else {
		if ((samples_read % 2U) != 0U) {
			return 0;
		}
		for (i = 0; i < samples_read / 2U; ++i) {
			double L = (double)state->pcm_frame[2 * i] *
				   (1.0 / 32768.0);
			double R = (double)state->pcm_frame[2 * i + 1] *
				   (1.0 / 32768.0);
			nebula_deesser_process_frame(d, &L, &R);
			state->pcm_frame[2 * i] = double_to_s16(L);
			state->pcm_frame[2 * i + 1] = double_to_s16(R);
		}
	}

	return samples_read;
}

void des_uninit(DESState *state)
{
	NebulaDeesser *d;

	if (!state) {
		return;
	}

	d = (NebulaDeesser *)state->impl;
	state->impl = NULL;
	if (d) {
		nebula_deesser_destroy(d);
	}

	free(state->pcm_frame);
	state->pcm_frame = NULL;
}
