#include "../../include/zzztAudio_algorithm/zzztAudio_Multidrc_process.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define MULTI_DYN_DEFAULT_SAMPLE_RATE 16000
#define MULTI_DYN_DEFAULT_FRAME_MS 10

#define MULTI_DYN_EPSILON 1e-12
#define MULTI_DYN_DEFAULT_ATTACK_MS 10.0f
#define MULTI_DYN_DEFAULT_RELEASE_MS 120.0f

typedef struct {
	float b0;
	float b1;
	float b2;
	float a1;
	float a2;
	float x1;
	float x2;
	float y1;
	float y2;
} MultiDynBiquad;

typedef struct {
	MultiDynBiquad stage1;
	MultiDynBiquad stage2;
	float cutoff_hz;
} MultiDynCrossover;

typedef struct {
	float energy;
	float current_gain_db;
} MultiDynBandRuntime;

struct MultiDynRuntime {
	size_t frame_samples;
	MultiDynCrossover crossovers[MULTI_DYN_CROSSOVERS];
	MultiDynBandRuntime bands[MULTI_DYN_BANDS];
	float *band_buffer;
};

static float clamp_float(float value, float min_value, float max_value)
{
	if (value < min_value) {
		return min_value;
	}

	if (value > max_value) {
		return max_value;
	}

	return value;
}

static float db_to_linear(float db)
{
	return powf(10.0f, db / 20.0f);
}

static float linear_to_db(float linear)
{
	if (linear <= MULTI_DYN_EPSILON) {
		return -120.0f;
	}

	return 20.0f * log10f(linear);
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

static void biquad_reset(MultiDynBiquad *bq)
{
	if (!bq) {
		return;
	}

	memset(bq, 0, sizeof(*bq));
}

static void biquad_make_lowpass(MultiDynBiquad *bq, float sample_rate, float cutoff_hz)
{
	float omega;
	float sin_omega;
	float cos_omega;
	float alpha;
	float a0;

	if (!bq || sample_rate <= 0.0f) {
		return;
	}

	cutoff_hz = clamp_float(cutoff_hz, 20.0f, 0.475f * sample_rate);
	omega = 2.0f * (float)M_PI * cutoff_hz / sample_rate;
	sin_omega = sinf(omega);
	cos_omega = cosf(omega);
	alpha = sin_omega / (2.0f * 0.70710678f);
	a0 = 1.0f + alpha;

	bq->b0 = (1.0f - cos_omega) * 0.5f / a0;
	bq->b1 = (1.0f - cos_omega) / a0;
	bq->b2 = (1.0f - cos_omega) * 0.5f / a0;
	bq->a1 = (-2.0f * cos_omega) / a0;
	bq->a2 = (1.0f - alpha) / a0;
}

static float biquad_process(MultiDynBiquad *bq, float x)
{
	float y;

	y = bq->b0 * x + bq->b1 * bq->x1 + bq->b2 * bq->x2 - bq->a1 * bq->y1 - bq->a2 * bq->y2;
	bq->x2 = bq->x1;
	bq->x1 = x;
	bq->y2 = bq->y1;
	bq->y1 = y;
	return y;
}

static float lowpass4_process(MultiDynCrossover *cross, float x)
{
	float y;

	y = biquad_process(&cross->stage1, x);
	y = biquad_process(&cross->stage2, y);
	return y;
}

static void crossover_reset(MultiDynCrossover *cross, float sample_rate, float cutoff_hz)
{
	if (!cross) {
		return;
	}

	cross->cutoff_hz = cutoff_hz;
	biquad_reset(&cross->stage1);
	biquad_reset(&cross->stage2);
	biquad_make_lowpass(&cross->stage1, sample_rate, cutoff_hz);
	biquad_make_lowpass(&cross->stage2, sample_rate, cutoff_hz);
}

static float smooth_gain_db(float current, float target, float attack_ms, float release_ms, int sample_rate, int frame_samples)
{
	float frame_seconds;
	float coeff;
	float alpha;

	if (sample_rate <= 0 || frame_samples <= 0) {
		return target;
	}

	frame_seconds = (float)frame_samples / (float)sample_rate;
	if (target < current) {
		alpha = attack_ms;
	} else {
		alpha = release_ms;
	}

	if (alpha <= 0.0f) {
		return target;
	}

	coeff = expf(-frame_seconds / (alpha / 1000.0f));
	return coeff * current + (1.0f - coeff) * target;
}

static float compressor_gain_db(float level_db, float threshold_db, float ratio)
{
	float compressed_db;

	if (ratio < 1.0f) {
		ratio = 1.0f;
	}

	if (level_db <= threshold_db) {
		return 0.0f;
	}

	compressed_db = threshold_db + (level_db - threshold_db) / ratio;
	return compressed_db - level_db;
}

static void multidyn_config_normalize(MultiDynConfig *config)
{
	size_t i;
	float sample_rate;
	float prev;

	if (!config) {
		return;
	}

	if (config->sample_rate <= 0) {
		config->sample_rate = MULTI_DYN_DEFAULT_SAMPLE_RATE;
	}

	if (config->frame_ms <= 0) {
		config->frame_ms = MULTI_DYN_DEFAULT_FRAME_MS;
	}

	if (config->channel_count <= 0) {
		config->channel_count = 1;
	}

	if (config->attack_ms <= 0.0f) {
		config->attack_ms = MULTI_DYN_DEFAULT_ATTACK_MS;
	}

	if (config->release_ms <= 0.0f) {
		config->release_ms = MULTI_DYN_DEFAULT_RELEASE_MS;
	}

	config->frame_samples = (size_t)((config->sample_rate * config->frame_ms) / 1000);
	if (config->frame_samples == 0) {
		config->frame_samples = (size_t)config->sample_rate / 100U;
	}

	sample_rate = (float)config->sample_rate;
	prev = 20.0f;
	for (i = 0; i < MULTI_DYN_CROSSOVERS; ++i) {
		float upper = (sample_rate * 0.45f) - (float)(MULTI_DYN_CROSSOVERS - i - 1) * 10.0f;
		if (upper < prev + 10.0f) {
			upper = prev + 10.0f;
		}
		if (config->crossover_hz[i] <= 0.0f) {
			config->crossover_hz[i] = (i == 0) ? 250.0f : (i == 1 ? 500.0f : (i == 2 ? 1500.0f : 3000.0f));
		}
		config->crossover_hz[i] = clamp_float(config->crossover_hz[i], prev + 10.0f, upper);
		prev = config->crossover_hz[i];
	}

	for (i = 0; i < MULTI_DYN_BANDS; ++i) {
		if (config->bands[i].ratio < 1.0f) {
			config->bands[i].ratio = 1.0f;
		}
	}
}

void multidyn_config_reset(MultiDynConfig *config, int sample_rate, int frame_ms)
{
	size_t i;

	if (!config) {
		return;
	}

	memset(config, 0, sizeof(*config));
	config->sample_rate = sample_rate;
	config->frame_ms = frame_ms;
	config->channel_count = 1;
	config->bypass = false;
	config->attack_ms = MULTI_DYN_DEFAULT_ATTACK_MS;
	config->release_ms = MULTI_DYN_DEFAULT_RELEASE_MS;
	config->crossover_hz[0] = 250.0f;
	config->crossover_hz[1] = 500.0f;
	config->crossover_hz[2] = 1500.0f;
	config->crossover_hz[3] = 3000.0f;

	config->bands[0].enabled = true;
	config->bands[0].threshold_db = -20.0f;
	config->bands[0].ratio = 2.0f;
	config->bands[0].gain_db = 0.0f;

	config->bands[1].enabled = true;
	config->bands[1].threshold_db = -30.0f;
	config->bands[1].ratio = 3.0f;
	config->bands[1].gain_db = 0.0f;

	config->bands[2].enabled = true;
	config->bands[2].threshold_db = -35.0f;
	config->bands[2].ratio = 2.0f;
	config->bands[2].gain_db = 0.0f;

	config->bands[3].enabled = true;
	config->bands[3].threshold_db = -40.0f;
	config->bands[3].ratio = 3.0f;
	config->bands[3].gain_db = 0.0f;

	config->bands[4].enabled = true;
	config->bands[4].threshold_db = -35.0f;
	config->bands[4].ratio = 3.0f;
	config->bands[4].gain_db = 0.0f;

	multidyn_config_normalize(config);

	for (i = 0; i < MULTI_DYN_BANDS; ++i) {
		config->bands[i].gain_db = clamp_float(config->bands[i].gain_db, -24.0f, 24.0f);
	}
}

static int parse_band_key(const char *key, int *band_index, const char **field_name)
{
	const char *cursor;
	char *end = NULL;
	long index;

	if (!key || !band_index || !field_name) {
		return 0;
	}

	if (strncmp(key, "multidyn_band", 13) != 0) {
		return 0;
	}

	cursor = key + 13;
	index = strtol(cursor, &end, 10);
	if (end == cursor || !end || *end != '_') {
		return 0;
	}

	if (index < 1 || index > MULTI_DYN_BANDS) {
		return 0;
	}

	*band_index = (int)index - 1;
	*field_name = end + 1;
	return 1;
}

int multidyn_basic_param_apply(const char *key, const char *value, void *user_data)
{
	MultiDynConfig *config = (MultiDynConfig *)user_data;
	int int_value;

	if (!config || !key || !value) {
		return -1;
	}

	if (equals_ignore_case(key, "SampleRate")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->sample_rate = int_value;
		multidyn_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "FrameMs")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->frame_ms = int_value;
		multidyn_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "Channel")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->channel_count = int_value;
		multidyn_config_normalize(config);
		return 0;
	}

	return 0;
}

int multidyn_section_param_apply(const char *key, const char *value, void *user_data)
{
	MultiDynConfig *config = (MultiDynConfig *)user_data;
	int int_value;
	bool bool_value;
	float float_value;
	int band_index = -1;
	const char *field_name = NULL;

	if (!config || !key || !value) {
		return -1;
	}

	if (equals_ignore_case(key, "multidyn_bypass")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->bypass = bool_value;
		return 0;
	}

	if (equals_ignore_case(key, "multidyn_frame_ms")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->frame_ms = int_value;
		multidyn_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "multidyn_attack_ms")) {
		if (!parse_float_text(value, &float_value) || float_value < 0.0f) {
			return -1;
		}
		config->attack_ms = float_value;
		return 0;
	}

	if (equals_ignore_case(key, "multidyn_release_ms")) {
		if (!parse_float_text(value, &float_value) || float_value < 0.0f) {
			return -1;
		}
		config->release_ms = float_value;
		return 0;
	}

	if (equals_ignore_case(key, "multidyn_crossover1") || equals_ignore_case(key, "multidyn_freq1")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		config->crossover_hz[0] = float_value;
		multidyn_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "multidyn_crossover2") || equals_ignore_case(key, "multidyn_freq2")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		config->crossover_hz[1] = float_value;
		multidyn_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "multidyn_crossover3") || equals_ignore_case(key, "multidyn_freq3")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		config->crossover_hz[2] = float_value;
		multidyn_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "multidyn_crossover4") || equals_ignore_case(key, "multidyn_freq4")) {
		if (!parse_float_text(value, &float_value)) {
			return -1;
		}
		config->crossover_hz[3] = float_value;
		multidyn_config_normalize(config);
		return 0;
	}

	if (parse_band_key(key, &band_index, &field_name)) {
		MultiDynBandConfig *band = &config->bands[band_index];

		if (equals_ignore_case(field_name, "enable")) {
			if (!parse_bool_text(value, &bool_value)) {
				return -1;
			}
			band->enabled = bool_value;
			return 0;
		}

		if (equals_ignore_case(field_name, "threshold") || equals_ignore_case(field_name, "threshold_db") ||
			equals_ignore_case(field_name, "theshold") || equals_ignore_case(field_name, "theshold_db")) {
			if (!parse_float_text(value, &float_value)) {
				return -1;
			}
			band->threshold_db = float_value;
			return 0;
		}

		if (equals_ignore_case(field_name, "ratio")) {
			if (!parse_float_text(value, &float_value)) {
				return -1;
			}
			band->ratio = float_value;
			multidyn_config_normalize(config);
			return 0;
		}

		if (equals_ignore_case(field_name, "gain") || equals_ignore_case(field_name, "gain_db")) {
			if (!parse_float_text(value, &float_value)) {
				return -1;
			}
			band->gain_db = float_value;
			return 0;
		}
	}

	return 0;
}

static int multidyn_runtime_create(MultiDynRuntime **runtime_out, const MultiDynConfig *config)
{
	MultiDynRuntime *runtime;
	size_t band_samples;
	size_t i;
	float sample_rate;

	if (!runtime_out || !config) {
		return -1;
	}

	runtime = (MultiDynRuntime *)calloc(1, sizeof(*runtime));
	if (!runtime) {
		return -1;
	}

	runtime->frame_samples = config->frame_samples;
	band_samples = MULTI_DYN_BANDS * runtime->frame_samples;
	runtime->band_buffer = (float *)calloc(band_samples, sizeof(float));
	if (!runtime->band_buffer) {
		free(runtime);
		return -1;
	}

	sample_rate = (float)config->sample_rate;
	for (i = 0; i < MULTI_DYN_CROSSOVERS; ++i) {
		crossover_reset(&runtime->crossovers[i], sample_rate, config->crossover_hz[i]);
	}

	for (i = 0; i < MULTI_DYN_BANDS; ++i) {
		runtime->bands[i].energy = 0.0f;
		runtime->bands[i].current_gain_db = config->bands[i].gain_db;
	}

	*runtime_out = runtime;
	return 0;
}

static void multidyn_runtime_free(MultiDynRuntime *runtime)
{
	if (!runtime) {
		return;
	}

	free(runtime->band_buffer);
	free(runtime);
}

int multidyn_prepare(MultiDynState *state, const MultiDynConfig *config)
{
	if (!state || !config) {
		return -1;
	}

	memset(state, 0, sizeof(*state));
	state->config = *config;
	multidyn_config_normalize(&state->config);

	if (state->config.sample_rate <= 0 || state->config.frame_samples == 0) {
		return -1;
	}

	if (state->config.channel_count != 1) {
		fprintf(stderr, "Error: MultiDyn currently supports mono input only.\n");
		return -1;
	}

	if (multidyn_runtime_create(&state->runtime, &state->config) != 0) {
		return -1;
	}

	state->pcm_frame = (int16_t *)malloc(state->config.frame_samples * sizeof(int16_t));
	if (!state->pcm_frame) {
		multidyn_uninit(state);
		return -1;
	}

	return 0;
}

int multidyn_init(MultiDynState *state, const MultiDynConfig *config)
{
	if (!state || !config) {
		return -1;
	}

	return multidyn_prepare(state, config);
}

void multidyn_uninit(MultiDynState *state)
{
	if (!state) {
		return;
	}

	free(state->pcm_frame);
	state->pcm_frame = NULL;
	multidyn_runtime_free(state->runtime);
	state->runtime = NULL;
}

int multidyn_process_frame(MultiDynState *state, int16_t *buffer, size_t frame_samples, size_t channels)
{
	size_t i;
	float *band0;
	float *band1;
	float *band2;
	float *band3;
	float *band4;

	if (!state || !state->runtime || !buffer || frame_samples == 0 || channels == 0) {
		return -1;
	}

	if (channels != 1 || frame_samples != state->config.frame_samples) {
		return -1;
	}

	if (state->config.bypass) {
		return 0;
	}

	band0 = state->runtime->band_buffer + 0 * frame_samples;
	band1 = state->runtime->band_buffer + 1 * frame_samples;
	band2 = state->runtime->band_buffer + 2 * frame_samples;
	band3 = state->runtime->band_buffer + 3 * frame_samples;
	band4 = state->runtime->band_buffer + 4 * frame_samples;

	for (i = 0; i < MULTI_DYN_BANDS * frame_samples; ++i) {
		state->runtime->band_buffer[i] = 0.0f;
	}

	for (i = 0; i < MULTI_DYN_BANDS; ++i) {
		state->runtime->bands[i].energy = 0.0f;
	}

	for (i = 0; i < frame_samples; ++i) {
		float x = (float)buffer[i] / 32768.0f;
		float low1;
		float low2;
		float low3;
		float low4;
		float high1;
		float high2;
		float high3;
		low1 = lowpass4_process(&state->runtime->crossovers[0], x);
		high1 = x - low1;
		low2 = lowpass4_process(&state->runtime->crossovers[1], high1);
		high2 = high1 - low2;
		low3 = lowpass4_process(&state->runtime->crossovers[2], high2);
		high3 = high2 - low3;
		low4 = lowpass4_process(&state->runtime->crossovers[3], high3);

		band0[i] = low1;
		band1[i] = low2;
		band2[i] = low3;
		band3[i] = low4;
		band4[i] = high3 - low4;

		state->runtime->bands[0].energy += band0[i] * band0[i];
		state->runtime->bands[1].energy += band1[i] * band1[i];
		state->runtime->bands[2].energy += band2[i] * band2[i];
		state->runtime->bands[3].energy += band3[i] * band3[i];
		state->runtime->bands[4].energy += band4[i] * band4[i];
	}

	for (i = 0; i < MULTI_DYN_BANDS; ++i) {
		float rms;
		float level_db;
		float target_gain_db;
		float static_gain_db = state->config.bands[i].gain_db;

		if (!state->config.bands[i].enabled) {
			target_gain_db = 0.0f;
		} else {
			rms = sqrtf(state->runtime->bands[i].energy / (float)frame_samples);
			level_db = linear_to_db(rms);
			target_gain_db = static_gain_db + compressor_gain_db(
				level_db,
				state->config.bands[i].threshold_db,
				state->config.bands[i].ratio);
		}

		state->runtime->bands[i].current_gain_db = smooth_gain_db(
			state->runtime->bands[i].current_gain_db,
			target_gain_db,
			state->config.attack_ms,
			state->config.release_ms,
			state->config.sample_rate,
			(int)frame_samples);
	}

	for (i = 0; i < frame_samples; ++i) {
		float y = 0.0f;
		float g0 = db_to_linear(state->runtime->bands[0].current_gain_db);
		float g1 = db_to_linear(state->runtime->bands[1].current_gain_db);
		float g2 = db_to_linear(state->runtime->bands[2].current_gain_db);
		float g3 = db_to_linear(state->runtime->bands[3].current_gain_db);
		float g4 = db_to_linear(state->runtime->bands[4].current_gain_db);

		y += state->runtime->band_buffer[0 * frame_samples + i] * g0;
		y += state->runtime->band_buffer[1 * frame_samples + i] * g1;
		y += state->runtime->band_buffer[2 * frame_samples + i] * g2;
		y += state->runtime->band_buffer[3 * frame_samples + i] * g3;
		y += state->runtime->band_buffer[4 * frame_samples + i] * g4;

		if (y > 1.0f) {
			y = 1.0f;
		} else if (y < -1.0f) {
			y = -1.0f;
		}

		buffer[i] = (int16_t)(y >= 0.0f ? y * 32767.0f + 0.5f : y * 32767.0f - 0.5f);
	}

	return 0;
}

size_t multidyn_process(MultiDynState *state, size_t samples_read)
{
	if (!state || !state->runtime || !state->pcm_frame) {
		return 0;
	}

	if (samples_read == 0) {
		return 0;
	}

	if (samples_read > state->config.frame_samples) {
		return 0;
	}

	if (state->config.bypass) {
		return samples_read;
	}

	if (samples_read < state->config.frame_samples) {
		memset(state->pcm_frame + samples_read, 0,
			(state->config.frame_samples - samples_read) * sizeof(int16_t));
	}

	if (multidyn_process_frame(state, state->pcm_frame, state->config.frame_samples,
			(size_t)state->config.channel_count) != 0) {
		return 0;
	}

	return samples_read;
}
