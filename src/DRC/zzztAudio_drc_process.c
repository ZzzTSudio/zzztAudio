#include "../../include/zzztAudio_algorithm/zzztAudio_drc_process.h"
#include "../../include/zzztAudio_param_load.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define DRC_DEFAULT_SAMPLE_RATE 16000
#define DRC_DEFAULT_FRAME_MS 10

#define DRC_EPSILON 1e-12
#define DRC_DEFAULT_DETECTOR_ATTACK_MS 5.0
#define DRC_DEFAULT_DETECTOR_RELEASE_MS 80.0

typedef struct {
	double detector_env;
	double gate_gain_db;
	double expander_gain_db;
	double compressor_gain_db;
	double limiter_gain_db;
} DRCChannelRuntime;

struct DRCRuntime {
	size_t channel_count;
	bool has_effects;
	DRCChannelRuntime *channels;
};

static double clamp_double(double value, double min_value, double max_value)
{
	if (value < min_value) {
		return min_value;
	}

	if (value > max_value) {
		return max_value;
	}

	return value;
}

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

static bool parse_float_text(const char *text, float *out)
{
	char *end = NULL;
	double value;

	if (!text || !out) {
		return false;
	}

	value = strtod(text, &end);
	if (end == text) {
		return false;
	}

	while (end && *end && isspace((unsigned char)*end)) {
		++end;
	}

	if (end && *end != '\0') {
		return false;
	}

	*out = (float)value;
	return true;
}

static bool parse_detector_mode(const char *text, DRCDetectorMode *out)
{
	if (!text || !out) {
		return false;
	}

	if (equals_ignore_case(text, "peak")) {
		*out = DRC_DETECT_PEAK;
		return true;
	}

	if (equals_ignore_case(text, "rms")) {
		*out = DRC_DETECT_RMS;
		return true;
	}

	return false;
}

static double db_to_linear(double db)
{
	return pow(10.0, db / 20.0);
}

static double linear_to_db(double linear)
{
	if (linear <= DRC_EPSILON) {
		return -120.0;
	}

	return 20.0 * log10(linear);
}

static double ms_to_coeff(double ms, int sample_rate)
{
	if (ms <= 0.0 || sample_rate <= 0) {
		return 0.0;
	}

	return exp(-1.0 / ((ms * 0.001) * (double)sample_rate));
}

static double smooth_value(double current, double target, double attack_ms, double release_ms, int sample_rate)
{
	double coeff;

	if (target < current) {
		coeff = ms_to_coeff(attack_ms, sample_rate);
	} else {
		coeff = ms_to_coeff(release_ms, sample_rate);
	}

	if (coeff <= 0.0) {
		return target;
	}

	return coeff * current + (1.0 - coeff) * target;
}

static double smooth_env(double current, double target, double attack_ms, double release_ms, int sample_rate)
{
	return smooth_value(current, target, attack_ms, release_ms, sample_rate);
}

static double expander_gain_db(double level_db, const DRCStageConfig *cfg)
{
	double threshold;
	double ratio;
	double knee;
	double min_gain_db;
	double lower;
	double upper;
	double hard_gain;
	double lower_gain;
	double t;

	if (!cfg) {
		return 0.0;
	}

	threshold = cfg->threshold_db;
	ratio = (cfg->ratio < 1.0f) ? 1.0 : (double)cfg->ratio;
	knee = (cfg->knee_db < 0.0f) ? 0.0 : (double)cfg->knee_db;
	min_gain_db = (cfg->range_db > 0.0f) ? -fabs((double)cfg->range_db) : -120.0;

	if (knee <= 0.0) {
		if (level_db >= threshold) {
			return 0.0;
		}

		hard_gain = (ratio - 1.0) * (level_db - threshold);
		return clamp_double(hard_gain, min_gain_db, 0.0);
	}

	lower = threshold - (knee * 0.5);
	upper = threshold + (knee * 0.5);

	if (level_db <= lower) {
		hard_gain = (ratio - 1.0) * (level_db - threshold);
		return clamp_double(hard_gain, min_gain_db, 0.0);
	}

	if (level_db >= upper) {
		return 0.0;
	}

	lower_gain = (ratio - 1.0) * (lower - threshold);
	lower_gain = clamp_double(lower_gain, min_gain_db, 0.0);
	t = (upper - level_db) / knee;
	return lower_gain * t * t;
}

static double compressor_gain_db(double level_db, const DRCStageConfig *cfg)
{
	double threshold;
	double ratio;
	double knee;
	double lower;
	double upper;
	double hard_gain;
	double upper_gain;
	double t;

	if (!cfg) {
		return 0.0;
	}

	threshold = cfg->threshold_db;
	ratio = (cfg->ratio < 1.0f) ? 1.0 : (double)cfg->ratio;
	knee = (cfg->knee_db < 0.0f) ? 0.0 : (double)cfg->knee_db;

	if (knee <= 0.0) {
		if (level_db <= threshold) {
			return 0.0;
		}

		hard_gain = threshold + (level_db - threshold) / ratio - level_db;
		return hard_gain;
	}

	lower = threshold - (knee * 0.5);
	upper = threshold + (knee * 0.5);

	if (level_db <= lower) {
		return 0.0;
	}

	if (level_db >= upper) {
		hard_gain = threshold + (level_db - threshold) / ratio - level_db;
		return hard_gain;
	}

	upper_gain = threshold + (upper - threshold) / ratio - upper;
	t = (level_db - lower) / knee;
	return upper_gain * t * t;
}

static double limiter_gain_db(double level_db, const DRCLimiterConfig *cfg)
{
	if (!cfg) {
		return 0.0;
	}

	if (level_db <= cfg->threshold_db) {
		return 0.0;
	}

	return cfg->threshold_db - level_db;
}

static void drc_config_normalize(DRCConfig *config)
{
	if (!config) {
		return;
	}

	if (config->sample_rate <= 0) {
		config->sample_rate = DRC_DEFAULT_SAMPLE_RATE;
	}

	if (config->frame_ms <= 0) {
		config->frame_ms = DRC_DEFAULT_FRAME_MS;
	}

	if (config->channel_count <= 0) {
		config->channel_count = 1;
	}

	config->frame_samples = (size_t)((config->sample_rate * config->frame_ms) / 1000);
}

void drc_config_reset(DRCConfig *config, int sample_rate, int frame_ms)
{
	if (!config) {
		return;
	}

	memset(config, 0, sizeof(*config));
	config->sample_rate = sample_rate;
	config->frame_ms = frame_ms;
	config->channel_count = 1;
	config->bypass = false;
	config->detector_mode = DRC_DETECT_PEAK;
	config->stereo_link = false;
	config->gate.enabled = false;
	config->gate.threshold_db = -55.0f;
	config->expander.enabled = false;
	config->expander.threshold_db = -40.0f;
	config->expander.ratio = 2.0f;
	config->expander.attack_ms = 10.0f;
	config->expander.release_ms = 120.0f;
	config->expander.knee_db = 6.0f;
	config->expander.range_db = 24.0f;
	config->compressor.enabled = false;
	config->compressor.threshold_db = -18.0f;
	config->compressor.ratio = 4.0f;
	config->compressor.attack_ms = 10.0f;
	config->compressor.release_ms = 120.0f;
	config->compressor.knee_db = 6.0f;
	config->compressor.range_db = 0.0f;
	config->limiter.enabled = false;
	config->limiter.threshold_db = -1.0f;
	config->limiter.attack_ms = 1.0f;
	config->limiter.release_ms = 50.0f;
	config->makeup_enable = false;
	config->makeup_gain_db = 0.0f;
	drc_config_normalize(config);
}

static int drc_basic_param_apply(const char *key, const char *value, void *user_data)
{
	DRCConfig *config;
	int int_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	config = (DRCConfig *)user_data;
	if (equals_ignore_case(key, "SampleRate")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->sample_rate = int_value;
		drc_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "Channel")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->channel_count = int_value;
		drc_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "FrameMs")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->frame_ms = int_value;
		drc_config_normalize(config);
		return 0;
	}

	return 0;
}

static int drc_param_apply_gate(const char *key, const char *value, DRCGateConfig *stage)
{
	float float_value;

	if (equals_ignore_case(key, "drc_gate_enable")) {
		bool bool_value;
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		stage->enabled = bool_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_gate_threshold") || equals_ignore_case(key, "drc_gate_threshold_db")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		stage->threshold_db = float_value;
		return 0;
	}

	return 0;
}

static int drc_param_apply_expander(const char *key, const char *value, DRCStageConfig *stage)
{
	bool bool_value;
	float float_value;

	if (equals_ignore_case(key, "drc_expander_enable")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		stage->enabled = bool_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_expander_threshold") || equals_ignore_case(key, "drc_expander_threshold_db")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		stage->threshold_db = float_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_expander_ratio")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		stage->ratio = float_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_expander_attack") || equals_ignore_case(key, "drc_expander_attack_ms")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		stage->attack_ms = float_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_expander_release") || equals_ignore_case(key, "drc_expander_release_ms")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		stage->release_ms = float_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_expander_knee") || equals_ignore_case(key, "drc_expander_knee_db")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		stage->knee_db = float_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_expander_range") || equals_ignore_case(key, "drc_expander_range_db")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		stage->range_db = float_value;
		return 0;
	}

	return 0;
}

static int drc_param_apply_compressor(const char *key, const char *value, DRCStageConfig *stage)
{
	bool bool_value;
	float float_value;

	if (equals_ignore_case(key, "drc_compressor_enable")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		stage->enabled = bool_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_compressor_threshold") || equals_ignore_case(key, "drc_compressor_threshold_db")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		stage->threshold_db = float_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_compressor_ratio")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		stage->ratio = float_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_compressor_attack") || equals_ignore_case(key, "drc_compressor_attack_ms")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		stage->attack_ms = float_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_compressor_release") || equals_ignore_case(key, "drc_compressor_release_ms")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		stage->release_ms = float_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_compressor_knee") || equals_ignore_case(key, "drc_compressor_knee_db")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		stage->knee_db = float_value;
		return 0;
	}

	return 0;
}

static int drc_param_apply_limiter(const char *key, const char *value, DRCLimiterConfig *limiter)
{
	bool bool_value;
	float float_value;

	if (equals_ignore_case(key, "drc_limiter_enable")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		limiter->enabled = bool_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_limiter_threshold") || equals_ignore_case(key, "drc_limiter_threshold_db")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		limiter->threshold_db = float_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_limiter_attack") || equals_ignore_case(key, "drc_limiter_attack_ms")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		limiter->attack_ms = float_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_limiter_release") || equals_ignore_case(key, "drc_limiter_release_ms")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		limiter->release_ms = float_value;
		return 0;
	}

	return 0;
}

static int drc_drc_param_apply(const char *key, const char *value, void *user_data)
{
	DRCConfig *config;
	bool bool_value;
	float float_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	config = (DRCConfig *)user_data;

	if (equals_ignore_case(key, "drc_detector")) {
		DRCDetectorMode mode;
		if (!parse_detector_mode(value, &mode)) {
			return -1;
		}
		config->detector_mode = mode;
		return 0;
	}

	if (equals_ignore_case(key, "drc_bypass")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->bypass = bool_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_stereo_link")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->stereo_link = bool_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_makeup_enable")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->makeup_enable = bool_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_makeup_gain") || equals_ignore_case(key, "drc_makeup_gain_db")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		config->makeup_gain_db = float_value;
		return 0;
	}

	if (equals_ignore_case(key, "drc_gate_enable") || equals_ignore_case(key, "drc_gate_threshold") ||
		equals_ignore_case(key, "drc_gate_threshold_db")) {
		return drc_param_apply_gate(key, value, &config->gate);
	}

	if (equals_ignore_case(key, "drc_expander_enable") || equals_ignore_case(key, "drc_expander_threshold") ||
		equals_ignore_case(key, "drc_expander_threshold_db") || equals_ignore_case(key, "drc_expander_ratio") ||
		equals_ignore_case(key, "drc_expander_attack") || equals_ignore_case(key, "drc_expander_attack_ms") ||
		equals_ignore_case(key, "drc_expander_release") || equals_ignore_case(key, "drc_expander_release_ms") ||
		equals_ignore_case(key, "drc_expander_knee") || equals_ignore_case(key, "drc_expander_knee_db") ||
		equals_ignore_case(key, "drc_expander_range") || equals_ignore_case(key, "drc_expander_range_db")) {
		return drc_param_apply_expander(key, value, &config->expander);
	}

	if (equals_ignore_case(key, "drc_compressor_enable") || equals_ignore_case(key, "drc_compressor_threshold") ||
		equals_ignore_case(key, "drc_compressor_threshold_db") || equals_ignore_case(key, "drc_compressor_ratio") ||
		equals_ignore_case(key, "drc_compressor_attack") || equals_ignore_case(key, "drc_compressor_attack_ms") ||
		equals_ignore_case(key, "drc_compressor_release") || equals_ignore_case(key, "drc_compressor_release_ms") ||
		equals_ignore_case(key, "drc_compressor_knee") || equals_ignore_case(key, "drc_compressor_knee_db")) {
		return drc_param_apply_compressor(key, value, &config->compressor);
	}

	if (equals_ignore_case(key, "drc_limiter_enable") || equals_ignore_case(key, "drc_limiter_threshold") ||
		equals_ignore_case(key, "drc_limiter_threshold_db") || equals_ignore_case(key, "drc_limiter_attack") ||
		equals_ignore_case(key, "drc_limiter_attack_ms") || equals_ignore_case(key, "drc_limiter_release") ||
		equals_ignore_case(key, "drc_limiter_release_ms")) {
		return drc_param_apply_limiter(key, value, &config->limiter);
	}

	return 0;
}

int drc_config_load_from_file(DRCConfig *config, const char *path)
{
	const zzzt_audio_param_binding_t bindings[] = {
		{"Basic", drc_basic_param_apply, config},
		{"DRC", drc_drc_param_apply, config},
	};

	if (!config || !path) {
		return -1;
	}

	return zzzt_audio_param_load_file(path, bindings, sizeof(bindings) / sizeof(bindings[0]));
}

static struct DRCRuntime *drc_runtime_create(const DRCConfig *config)
{
	struct DRCRuntime *runtime;
	size_t channel_count;

	if (!config) {
		return NULL;
	}

	channel_count = (config->channel_count > 0) ? (size_t)config->channel_count : 1;
	runtime = (struct DRCRuntime *)calloc(1, sizeof(*runtime));
	if (!runtime) {
		return NULL;
	}

	runtime->channels = (DRCChannelRuntime *)calloc(channel_count, sizeof(*runtime->channels));
	if (!runtime->channels) {
		free(runtime);
		return NULL;
	}

	runtime->channel_count = channel_count;
	runtime->has_effects = config->gate.enabled || config->expander.enabled ||
		config->compressor.enabled || config->limiter.enabled || config->makeup_enable;

	return runtime;
}

static void drc_runtime_free(struct DRCRuntime *runtime)
{
	if (!runtime) {
		return;
	}

	free(runtime->channels);
	free(runtime);
}

static int16_t float_to_int16(double value)
{
	double scaled = clamp_double(value, -1.0, 1.0) * 32767.0;

	if (scaled >= 0.0) {
		return (int16_t)(scaled + 0.5);
	}

	return (int16_t)(scaled - 0.5);
}

static double update_detector_db(DRCChannelRuntime *channel, const DRCConfig *config, double input_sample)
{
	double target;
	double attack_ms;
	double release_ms;
	double coeff;

	if (!channel || !config) {
		return -120.0;
	}

	attack_ms = DRC_DEFAULT_DETECTOR_ATTACK_MS;
	release_ms = DRC_DEFAULT_DETECTOR_RELEASE_MS;

	if (config->detector_mode == DRC_DETECT_RMS) {
		target = input_sample * input_sample;
		channel->detector_env = smooth_env(channel->detector_env, target, attack_ms, release_ms, config->sample_rate);
		return 10.0 * log10(channel->detector_env + DRC_EPSILON);
	}

	target = fabs(input_sample);
	channel->detector_env = smooth_env(channel->detector_env, target, attack_ms, release_ms, config->sample_rate);
	coeff = channel->detector_env;
	return 20.0 * log10(coeff + DRC_EPSILON);
}

static void drc_config_apply_defaults_if_needed(DRCConfig *config)
{
	if (!config) {
		return;
	}

	drc_config_normalize(config);
	if (config->sample_rate <= 0) {
		config->sample_rate = DRC_DEFAULT_SAMPLE_RATE;
	}
	if (config->frame_ms <= 0) {
		config->frame_ms = DRC_DEFAULT_FRAME_MS;
	}
	if (config->channel_count <= 0) {
		config->channel_count = 1;
	}
	if (config->frame_samples == 0) {
		config->frame_samples = (size_t)((config->sample_rate * config->frame_ms) / 1000);
	}
}

int drc_init(DRCState *state,
		const DRCConfig *config)
{
	if (!state || !config) {
		return -1;
	}

	memset(state, 0, sizeof(*state));
	state->config = *config;
	drc_config_apply_defaults_if_needed(&state->config);
	if (state->config.frame_samples == 0) {
		return -1;
	}

	state->pcm_frame = (int16_t *)malloc(state->config.frame_samples * (size_t)state->config.channel_count * sizeof(int16_t));
	state->work_frame = (float *)malloc(state->config.frame_samples * (size_t)state->config.channel_count * sizeof(float));
	if (!state->pcm_frame || !state->work_frame) {
		drc_uninit(state);
		return -1;
	}

	state->runtime = drc_runtime_create(&state->config);
	if (!state->runtime) {
		drc_uninit(state);
		return -1;
	}

	return 0;
}

void drc_uninit(DRCState *state)
{
	if (!state) {
		return;
	}

	free(state->pcm_frame);
	free(state->work_frame);
	state->pcm_frame = NULL;
	state->work_frame = NULL;
	drc_runtime_free(state->runtime);
	state->runtime = NULL;
}

static double process_channel_sample(DRCChannelRuntime *channel, const DRCConfig *config, double sample)
{
	double detector_db;
	double stage_level_db;
	double target_gain_db;

	if (config->gate.enabled) {
		detector_db = update_detector_db(channel, config, sample);
		if (detector_db < config->gate.threshold_db) {
			channel->gate_gain_db = -120.0;
			return 0.0;
		}
		channel->gate_gain_db = 0.0;
	}

	if (config->expander.enabled) {
		stage_level_db = linear_to_db(fabs(sample) + DRC_EPSILON);
		target_gain_db = expander_gain_db(stage_level_db, &config->expander);
		channel->expander_gain_db = smooth_value(channel->expander_gain_db,
			target_gain_db,
			config->expander.attack_ms,
			config->expander.release_ms,
			config->sample_rate);
		sample *= db_to_linear(channel->expander_gain_db);
	}

	if (config->compressor.enabled) {
		stage_level_db = linear_to_db(fabs(sample) + DRC_EPSILON);
		target_gain_db = compressor_gain_db(stage_level_db, &config->compressor);
		channel->compressor_gain_db = smooth_value(channel->compressor_gain_db,
			target_gain_db,
			config->compressor.attack_ms,
			config->compressor.release_ms,
			config->sample_rate);
		sample *= db_to_linear(channel->compressor_gain_db);
	}

	if (config->makeup_enable) {
		sample *= db_to_linear(config->makeup_gain_db);
	}

	if (config->limiter.enabled) {
		stage_level_db = linear_to_db(fabs(sample) + DRC_EPSILON);
		target_gain_db = limiter_gain_db(stage_level_db, &config->limiter);
		channel->limiter_gain_db = smooth_value(channel->limiter_gain_db,
			target_gain_db,
			config->limiter.attack_ms,
			config->limiter.release_ms,
			config->sample_rate);
		sample *= db_to_linear(channel->limiter_gain_db);
	}

	return clamp_double(sample, -1.0, 1.0);
}

size_t drc_process(DRCState *state, size_t samples_read)
{
	size_t total_samples = 0;

	if (!state || !state->runtime || !state->pcm_frame || !state->work_frame) {
		return 0;
	}

	if (samples_read == 0) {
		return 0;
	}

	if (state->config.bypass) {
		return samples_read;
	}

	if (!state->runtime->has_effects) {
		return samples_read;
	}

	for (size_t i = 0; i < samples_read; ++i) {
		size_t channel_index = i % (size_t)state->config.channel_count;
		DRCChannelRuntime *channel = &state->runtime->channels[channel_index];
		double sample = (double)state->pcm_frame[i] / 32768.0;
		double processed = process_channel_sample(channel, &state->config, sample);

		state->work_frame[i] = (float)processed;
		state->pcm_frame[i] = float_to_int16(processed);
	}

	total_samples = samples_read;
	return total_samples;
}

