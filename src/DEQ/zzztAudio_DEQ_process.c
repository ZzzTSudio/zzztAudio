#include "../../include/zzztAudio_algorithm/zzztAudio_DEQ_process.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define DYN_EQ_DEFAULT_SAMPLE_RATE 16000
#define DYN_EQ_DEFAULT_FRAME_MS 10

#define DYN_EQ_EPSILON 1e-12
#define DYN_EQ_DYNAMIC_FLOOR_DB (-60.0)
#define DYN_EQ_DYNAMIC_CEIL_DB 0.0
#define DYN_EQ_ATTACK_MS 15.0
#define DYN_EQ_RELEASE_MS 120.0

typedef struct {
	double b0;
	double b1;
	double b2;
	double a1;
	double a2;
	double z1;
	double z2;
} Biquad;

typedef struct {
	bool enabled;
	DynEQStaticFilterType type;
	float freq_hz;
	float gain_db;
	int order;
	size_t stage_count;
	Biquad stages[3];
} StaticSectionRuntime;

typedef struct {
	bool enabled;
	float freq_hz;
	float q;
	float gain_db;
	bool dynamic_enable;
	float dynamic_range_db;
	Biquad detector;
	Biquad peaking;
	double envelope_db;
	double current_gain_db;
	double detector_energy;
} DynamicBandRuntime;

typedef struct {
	StaticSectionRuntime static_sections[DYN_EQ_MAX_STATIC_SECTIONS];
	DynamicBandRuntime dynamic_bands[DYN_EQ_MAX_DYNAMIC_BANDS];
} DynEQChannelRuntime;

struct DynEQRuntime {
	size_t static_count;
	size_t dynamic_count;
	size_t channel_count;
	bool has_effects;
	DynEQChannelRuntime *channels;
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

static double db_to_linear(double db)
{
	return pow(10.0, db / 20.0);
}

static double linear_to_db(double linear)
{
	if (linear <= DYN_EQ_EPSILON) {
		return DYN_EQ_DYNAMIC_FLOOR_DB;
	}

	return 20.0 * log10(linear);
}

static double sanitize_frequency(double freq_hz, int sample_rate)
{
	double nyquist = 0.5 * (double)sample_rate;
	double min_freq = 10.0;
	double max_freq = nyquist - 20.0;

	if (max_freq <= min_freq) {
		max_freq = min_freq + 1.0;
	}

	return clamp_double((double)freq_hz, min_freq, max_freq);
}

static int sanitize_order(int order)
{
	if (order <= 2) {
		return 2;
	}

	if (order <= 4) {
		return 4;
	}

	return 6;
}

static size_t order_to_stage_count(int order)
{
	return (size_t)(sanitize_order(order) / 2);
}

static void biquad_reset(Biquad *b)
{
	if (!b) {
		return;
	}

	b->b0 = 1.0;
	b->b1 = 0.0;
	b->b2 = 0.0;
	b->a1 = 0.0;
	b->a2 = 0.0;
	b->z1 = 0.0;
	b->z2 = 0.0;
}

static void biquad_set_coeffs(Biquad *b,
		double b0, double b1, double b2,
		double a0, double a1, double a2)
{
	if (!b) {
		return;
	}

	if (fabs(a0) < DYN_EQ_EPSILON) {
		a0 = 1.0;
	}

	b->b0 = b0 / a0;
	b->b1 = b1 / a0;
	b->b2 = b2 / a0;
	b->a1 = a1 / a0;
	b->a2 = a2 / a0;
}

static double biquad_process(Biquad *b, double x)
{
	double y = b->b0 * x + b->z1;

	b->z1 = b->b1 * x - b->a1 * y + b->z2;
	b->z2 = b->b2 * x - b->a2 * y;

	return y;
}

static void biquad_make_lowpass(Biquad *b, double sample_rate, double freq_hz, double q)
{
	double w0 = 2.0 * M_PI * freq_hz / sample_rate;
	double cos_w0 = cos(w0);
	double sin_w0 = sin(w0);
	double alpha = sin_w0 / (2.0 * q);

	biquad_set_coeffs(b,
		(1.0 - cos_w0) * 0.5,
		1.0 - cos_w0,
		(1.0 - cos_w0) * 0.5,
		1.0 + alpha,
		-2.0 * cos_w0,
		1.0 - alpha);
}

static void biquad_make_highpass(Biquad *b, double sample_rate, double freq_hz, double q)
{
	double w0 = 2.0 * M_PI * freq_hz / sample_rate;
	double cos_w0 = cos(w0);
	double sin_w0 = sin(w0);
	double alpha = sin_w0 / (2.0 * q);

	biquad_set_coeffs(b,
		(1.0 + cos_w0) * 0.5,
		-(1.0 + cos_w0),
		(1.0 + cos_w0) * 0.5,
		1.0 + alpha,
		-2.0 * cos_w0,
		1.0 - alpha);
}

static void biquad_make_bandpass(Biquad *b, double sample_rate, double freq_hz, double q)
{
	double w0 = 2.0 * M_PI * freq_hz / sample_rate;
	double cos_w0 = cos(w0);
	double sin_w0 = sin(w0);
	double alpha = sin_w0 / (2.0 * q);

	biquad_set_coeffs(b,
		alpha,
		0.0,
		-alpha,
		1.0 + alpha,
		-2.0 * cos_w0,
		1.0 - alpha);
}

static void biquad_make_peaking(Biquad *b, double sample_rate, double freq_hz, double q, double gain_db)
{
	double w0 = 2.0 * M_PI * freq_hz / sample_rate;
	double cos_w0 = cos(w0);
	double sin_w0 = sin(w0);
	double a = db_to_linear(gain_db);
	double alpha = sin_w0 / (2.0 * q);

	biquad_set_coeffs(b,
		1.0 + alpha * a,
		-2.0 * cos_w0,
		1.0 - alpha * a,
		1.0 + alpha / a,
		-2.0 * cos_w0,
		1.0 - alpha / a);
}

static void biquad_make_low_shelf(Biquad *b, double sample_rate, double freq_hz, double gain_db)
{
	double w0 = 2.0 * M_PI * freq_hz / sample_rate;
	double cos_w0 = cos(w0);
	double sin_w0 = sin(w0);
	double a = db_to_linear(gain_db);
	double sqrt_a = sqrt(a);
	double alpha = sin_w0 * 0.5 * sqrt(2.0);

	biquad_set_coeffs(b,
		a * ((a + 1.0) - (a - 1.0) * cos_w0 + 2.0 * sqrt_a * alpha),
		2.0 * a * ((a - 1.0) - (a + 1.0) * cos_w0),
		a * ((a + 1.0) - (a - 1.0) * cos_w0 - 2.0 * sqrt_a * alpha),
		(a + 1.0) + (a - 1.0) * cos_w0 + 2.0 * sqrt_a * alpha,
		-2.0 * ((a - 1.0) + (a + 1.0) * cos_w0),
		(a + 1.0) + (a - 1.0) * cos_w0 - 2.0 * sqrt_a * alpha);
}

static void biquad_make_high_shelf(Biquad *b, double sample_rate, double freq_hz, double gain_db)
{
	double w0 = 2.0 * M_PI * freq_hz / sample_rate;
	double cos_w0 = cos(w0);
	double sin_w0 = sin(w0);
	double a = db_to_linear(gain_db);
	double sqrt_a = sqrt(a);
	double alpha = sin_w0 * 0.5 * sqrt(2.0);

	biquad_set_coeffs(b,
		a * ((a + 1.0) + (a - 1.0) * cos_w0 + 2.0 * sqrt_a * alpha),
		-2.0 * a * ((a - 1.0) + (a + 1.0) * cos_w0),
		a * ((a + 1.0) + (a - 1.0) * cos_w0 - 2.0 * sqrt_a * alpha),
		(a + 1.0) - (a - 1.0) * cos_w0 + 2.0 * sqrt_a * alpha,
		2.0 * ((a - 1.0) - (a + 1.0) * cos_w0),
		(a + 1.0) - (a - 1.0) * cos_w0 - 2.0 * sqrt_a * alpha);
}

static double stage_q_for_order(int order, size_t stage_index)
{
	static const double q2[] = {0.7071067811865476};
	static const double q4[] = {0.5411961001461969, 1.3065629648763766};
	static const double q6[] = {0.5176380902050415, 0.7071067811865476, 1.9318516525781366};
	const double *values = q2;

	switch (sanitize_order(order)) {
	case 2:
		values = q2;
		break;
	case 4:
		values = q4;
		break;
	case 6:
	default:
		values = q6;
		break;
	}

	return values[stage_index];
}

static void dyn_eq_runtime_free(struct DynEQRuntime *runtime)
{
	if (runtime) {
		free(runtime->channels);
		runtime->channels = NULL;
	}

	free(runtime);
}

static struct DynEQRuntime *dyn_eq_runtime_create(const DynEQConfig *config)
{
	struct DynEQRuntime *runtime = NULL;
	size_t i;
	size_t channel_count;

	if (!config) {
		return NULL;
	}

	channel_count = (config->channel_count > 0) ? (size_t)config->channel_count : 1;
	runtime = (struct DynEQRuntime *)calloc(1, sizeof(*runtime));
	if (!runtime) {
		return NULL;
	}

	runtime->static_count = config->static_count;
	if (runtime->static_count > DYN_EQ_MAX_STATIC_SECTIONS) {
		runtime->static_count = DYN_EQ_MAX_STATIC_SECTIONS;
	}

	runtime->dynamic_count = config->dynamic_count;
	if (runtime->dynamic_count > DYN_EQ_MAX_DYNAMIC_BANDS) {
		runtime->dynamic_count = DYN_EQ_MAX_DYNAMIC_BANDS;
	}

	runtime->channel_count = channel_count;
	runtime->channels = (DynEQChannelRuntime *)calloc(channel_count, sizeof(*runtime->channels));
	if (!runtime->channels) {
		dyn_eq_runtime_free(runtime);
		return NULL;
	}

	for (i = 0; i < channel_count; ++i) {
		DynEQChannelRuntime *channel = &runtime->channels[i];
		size_t section_index;
		size_t band_index;

		for (section_index = 0; section_index < runtime->static_count; ++section_index) {
			const DynEQStaticSection *src = &config->static_sections[section_index];
			StaticSectionRuntime *dst = &channel->static_sections[section_index];
			size_t stage_count;
			size_t stage;
			double sample_rate = (double)config->sample_rate;
			double freq_hz = sanitize_frequency(src->freq_hz, config->sample_rate);
			int order = sanitize_order(src->order);

			if (!src->enabled || freq_hz <= 0.0) {
				continue;
			}

			dst->enabled = src->enabled;
			dst->type = src->type;
			dst->freq_hz = (float)freq_hz;
			dst->gain_db = src->gain_db;
			dst->order = order;
			dst->stage_count = order_to_stage_count(order);

			for (stage = 0; stage < dst->stage_count; ++stage) {
				biquad_reset(&dst->stages[stage]);
			}

			switch (dst->type) {
			case DYN_EQ_FILTER_HIGH_PASS:
				runtime->has_effects = true;
				for (stage = 0; stage < dst->stage_count; ++stage) {
					biquad_make_highpass(&dst->stages[stage], sample_rate, freq_hz,
						stage_q_for_order(order, stage));
				}
				break;
			case DYN_EQ_FILTER_LOW_PASS:
				runtime->has_effects = true;
				for (stage = 0; stage < dst->stage_count; ++stage) {
					biquad_make_lowpass(&dst->stages[stage], sample_rate, freq_hz,
						stage_q_for_order(order, stage));
				}
				break;
			case DYN_EQ_FILTER_LOW_SHELF:
				runtime->has_effects = true;
				stage_count = dst->stage_count;
				for (stage = 0; stage < stage_count; ++stage) {
					biquad_make_low_shelf(&dst->stages[stage], sample_rate, freq_hz,
						(double)dst->gain_db / (double)stage_count);
				}
				break;
			case DYN_EQ_FILTER_HIGH_SHELF:
				runtime->has_effects = true;
				stage_count = dst->stage_count;
				for (stage = 0; stage < stage_count; ++stage) {
					biquad_make_high_shelf(&dst->stages[stage], sample_rate, freq_hz,
						(double)dst->gain_db / (double)stage_count);
				}
				break;
			default:
				break;
			}
		}

		for (band_index = 0; band_index < runtime->dynamic_count; ++band_index) {
			const DynEQDynamicBand *src = &config->dynamic_bands[band_index];
			DynamicBandRuntime *dst = &channel->dynamic_bands[band_index];
			double sample_rate = (double)config->sample_rate;
			double freq_hz = sanitize_frequency(src->freq_hz, config->sample_rate);
			double q = (src->q <= 0.05f) ? 0.05 : (double)src->q;

			if (!src->enabled || freq_hz <= 0.0) {
				continue;
			}

			dst->enabled = src->enabled;
			dst->freq_hz = (float)freq_hz;
			dst->q = (float)q;
			dst->gain_db = src->gain_db;
			dst->dynamic_enable = src->dynamic_enable;
			dst->dynamic_range_db = (float)clamp_double((double)src->dynamic_range_db, -6.0, 6.0);
			dst->envelope_db = DYN_EQ_DYNAMIC_FLOOR_DB;
			dst->current_gain_db = (double)src->gain_db;
			dst->detector_energy = 0.0;
			biquad_reset(&dst->detector);
			biquad_reset(&dst->peaking);

			biquad_make_bandpass(&dst->detector, sample_rate, freq_hz, q);
			biquad_make_peaking(&dst->peaking, sample_rate, freq_hz, q, (double)src->gain_db);
			runtime->has_effects = true;
		}
	}

	return runtime;
}

static void dyn_eq_runtime_rebuild_dynamic_peaks(DynEQChannelRuntime *channel, const DynEQConfig *config)
{
	size_t i;
	double sample_rate = (double)config->sample_rate;

	for (i = 0; i < config->dynamic_count && i < DYN_EQ_MAX_DYNAMIC_BANDS; ++i) {
		DynamicBandRuntime *band = &channel->dynamic_bands[i];

		if (band->freq_hz <= 0.0f) {
			continue;
		}

		biquad_make_peaking(&band->peaking,
			sample_rate,
			(double)band->freq_hz,
			(double)band->q,
			band->current_gain_db);
	}
}

static double process_static_chain(DynEQChannelRuntime *channel, const DynEQConfig *config, double x)
{
	size_t i;

	for (i = 0; i < config->static_count && i < DYN_EQ_MAX_STATIC_SECTIONS; ++i) {
		const StaticSectionRuntime *section = &channel->static_sections[i];
		size_t stage;

		if (!section->enabled || section->freq_hz <= 0.0f) {
			continue;
		}

		for (stage = 0; stage < section->stage_count; ++stage) {
			x = biquad_process((Biquad *)&section->stages[stage], x);
		}
	}

	return x;
}

static double process_dynamic_chain(DynEQChannelRuntime *channel, const DynEQConfig *config, double x)
{
	size_t i;

	for (i = 0; i < config->dynamic_count && i < DYN_EQ_MAX_DYNAMIC_BANDS; ++i) {
		DynamicBandRuntime *band = &channel->dynamic_bands[i];
		if (!band->enabled || band->freq_hz <= 0.0f) {
			continue;
		}

		x = biquad_process(&band->peaking, x);
	}

	return x;
}

static double update_frame_envelope(DynamicBandRuntime *band, int frame_samples, int sample_rate)
{
	double frame_seconds = (double)frame_samples / (double)sample_rate;
	double attack_coeff = exp(-frame_seconds / (DYN_EQ_ATTACK_MS / 1000.0));
	double release_coeff = exp(-frame_seconds / (DYN_EQ_RELEASE_MS / 1000.0));
	double target_db = linear_to_db(sqrt(clamp_double(band->detector_energy / (double)frame_samples, 0.0, 1e9)));
	double coeff;

	if (target_db > band->envelope_db) {
		coeff = attack_coeff;
	} else {
		coeff = release_coeff;
	}

	band->envelope_db = coeff * band->envelope_db + (1.0 - coeff) * target_db;
	return band->envelope_db;
}

static double compute_dynamic_strength(double envelope_db)
{
	double norm = (envelope_db - DYN_EQ_DYNAMIC_FLOOR_DB) /
		(DYN_EQ_DYNAMIC_CEIL_DB - DYN_EQ_DYNAMIC_FLOOR_DB);

	norm = clamp_double(norm, 0.0, 1.0);
	return norm * norm;
}

static int float_to_int16(double x)
{
	double scaled = clamp_double(x, -1.0, 1.0) * 32767.0;

	if (scaled >= 0.0) {
		return (int)(scaled + 0.5);
	}

	return (int)(scaled - 0.5);
}

static char *trim_inplace(char *text)
{
	char *start;
	char *end;

	if (!text) {
		return text;
	}

	while (*text && isspace((unsigned char)*text)) {
		++text;
	}

	if (*text == '\0') {
		return text;
	}

	start = text;
	end = start + strlen(start) - 1;
	while (end > start && isspace((unsigned char)*end)) {
		*end-- = '\0';
	}

	return start;
}

static bool parse_bool_text(const char *text, bool *out)
{
	long value;
	char *end = NULL;

	if (!text || !out) {
		return false;
	}

	value = strtol(text, &end, 10);
	if (end && *trim_inplace(end) == '\0' && end != text) {
		*out = (value != 0);
		return true;
	}

	if (strcmp(text, "true") == 0 || strcmp(text, "on") == 0 || strcmp(text, "yes") == 0) {
		*out = true;
		return true;
	}

	if (strcmp(text, "false") == 0 || strcmp(text, "off") == 0 || strcmp(text, "no") == 0) {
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

static int oct_to_order(int oct)
{
	if (oct <= 2) {
		return DYN_EQ_ORDER_2;
	}

	if (oct <= 4) {
		return DYN_EQ_ORDER_4;
	}

	return DYN_EQ_ORDER_6;
}

static void set_static_slot(DynEQConfig *config,
		size_t slot,
		DynEQStaticFilterType type,
		bool enabled,
		float freq_hz,
		float gain_db,
		int order)
{
	DynEQStaticSection *section;

	if (!config || slot >= DYN_EQ_MAX_STATIC_SECTIONS) {
		return;
	}

	section = &config->static_sections[slot];
	section->enabled = enabled;
	section->type = type;
	section->freq_hz = freq_hz;
	section->gain_db = gain_db;
	section->order = order;
}

static bool parse_point_key(const char *key, int *point_index, const char **field_name)
{
	const char *cursor;
	char *end = NULL;
	long index;

	if (!key || !point_index || !field_name) {
		return false;
	}

	if (strncmp(key, "dyneq_point", 11) != 0) {
		return false;
	}

	cursor = key + 11;
	index = strtol(cursor, &end, 10);
	if (end == cursor || !end || *end != '_') {
		return false;
	}

	if (index < 1 || index > 8) {
		return false;
	}

	*point_index = (int)index - 1;
	*field_name = end + 1;
	return true;
}

static void normalize_config_shape(DynEQConfig *config)
{
	if (!config) {
		return;
	}

	if (config->sample_rate <= 0) {
		config->sample_rate = DYN_EQ_DEFAULT_SAMPLE_RATE;
	}

	if (config->frame_ms <= 0) {
		config->frame_ms = DYN_EQ_DEFAULT_FRAME_MS;
	}

	if (config->channel_count <= 0) {
		config->channel_count = 1;
	}

	config->frame_samples = (size_t)((config->sample_rate * config->frame_ms) / 1000);
}

int dyn_eq_config_load_from_file(DynEQConfig *config, const char *path)
{
	FILE *fp;
	char line[512];

	if (!config || !path) {
		return -1;
	}

	fp = fopen(path, "r");
	if (!fp) {
		return -1;
	}

	while (fgets(line, sizeof(line), fp)) {
		char *text = trim_inplace(line);
		char *eq;
		char *key;
		char *value;

		if (!text || *text == '\0' || *text == '#' || *text == ';') {
			continue;
		}

		eq = strchr(text, '=');
		if (!eq) {
			continue;
		}

		*eq = '\0';
		key = trim_inplace(text);
		value = trim_inplace(eq + 1);
		if (!key || !value || *key == '\0' || *value == '\0') {
			continue;
		}

		if (strcmp(key, "SampleRate") == 0 || strcmp(key, "sample_rate") == 0) {
			int sample_rate = 0;

			if (parse_int_text(value, &sample_rate) && sample_rate > 0) {
				config->sample_rate = sample_rate;
				normalize_config_shape(config);
			}
			continue;
		}

		if (strcmp(key, "Channel") == 0 || strcmp(key, "Channels") == 0 || strcmp(key, "channel") == 0) {
			int channel_count = 0;

			if (parse_int_text(value, &channel_count) && channel_count > 0) {
				config->channel_count = channel_count;
			}
			continue;
		}

		if (strcmp(key, "dyneq_highpass_enable") == 0) {
			bool enabled = false;

			if (parse_bool_text(value, &enabled)) {
				set_static_slot(config, 0, DYN_EQ_FILTER_HIGH_PASS, enabled,
					config->static_sections[0].freq_hz,
					config->static_sections[0].gain_db,
					config->static_sections[0].order);
			}
			continue;
		}

		if (strcmp(key, "dyneq_highpass_freq") == 0) {
			float freq = 0.0f;

			if (parse_float_text(value, &freq)) {
				set_static_slot(config, 0, DYN_EQ_FILTER_HIGH_PASS,
					config->static_sections[0].enabled, freq,
					config->static_sections[0].gain_db,
					config->static_sections[0].order);
			}
			continue;
		}

		if (strcmp(key, "dyneq_highpass_oct") == 0) {
			int oct = 0;

			if (parse_int_text(value, &oct)) {
				set_static_slot(config, 0, DYN_EQ_FILTER_HIGH_PASS,
					config->static_sections[0].enabled,
					config->static_sections[0].freq_hz,
					config->static_sections[0].gain_db,
					oct_to_order(oct));
			}
			continue;
		}

		if (strcmp(key, "dyneq_lowshelf_enable") == 0) {
			bool enabled = false;

			if (parse_bool_text(value, &enabled)) {
				set_static_slot(config, 1, DYN_EQ_FILTER_LOW_SHELF, enabled,
					config->static_sections[1].freq_hz,
					config->static_sections[1].gain_db,
					config->static_sections[1].order);
			}
			continue;
		}

		if (strcmp(key, "dyneq_lowshelf_freq") == 0) {
			float freq = 0.0f;

			if (parse_float_text(value, &freq)) {
				set_static_slot(config, 1, DYN_EQ_FILTER_LOW_SHELF,
					config->static_sections[1].enabled, freq,
					config->static_sections[1].gain_db,
					config->static_sections[1].order);
			}
			continue;
		}

		if (strcmp(key, "dyneq_lowshelf_gain") == 0) {
			float gain = 0.0f;

			if (parse_float_text(value, &gain)) {
				set_static_slot(config, 1, DYN_EQ_FILTER_LOW_SHELF,
					config->static_sections[1].enabled,
					config->static_sections[1].freq_hz, gain,
					config->static_sections[1].order);
			}
			continue;
		}

		if (strcmp(key, "dyneq_lowshelf_oct") == 0) {
			int oct = 0;

			if (parse_int_text(value, &oct)) {
				set_static_slot(config, 1, DYN_EQ_FILTER_LOW_SHELF,
					config->static_sections[1].enabled,
					config->static_sections[1].freq_hz,
					config->static_sections[1].gain_db,
					oct_to_order(oct));
			}
			continue;
		}

		if (strcmp(key, "dyneq_highshelf_enable") == 0) {
			bool enabled = false;

			if (parse_bool_text(value, &enabled)) {
				set_static_slot(config, 2, DYN_EQ_FILTER_HIGH_SHELF, enabled,
					config->static_sections[2].freq_hz,
					config->static_sections[2].gain_db,
					config->static_sections[2].order);
			}
			continue;
		}

		if (strcmp(key, "dyneq_highshelf_freq") == 0) {
			float freq = 0.0f;

			if (parse_float_text(value, &freq)) {
				set_static_slot(config, 2, DYN_EQ_FILTER_HIGH_SHELF,
					config->static_sections[2].enabled, freq,
					config->static_sections[2].gain_db,
					config->static_sections[2].order);
			}
			continue;
		}

		if (strcmp(key, "dyneq_highshelf_gain") == 0) {
			float gain = 0.0f;

			if (parse_float_text(value, &gain)) {
				set_static_slot(config, 2, DYN_EQ_FILTER_HIGH_SHELF,
					config->static_sections[2].enabled,
					config->static_sections[2].freq_hz, gain,
					config->static_sections[2].order);
			}
			continue;
		}

		if (strcmp(key, "dyneq_highshelf_oct") == 0) {
			int oct = 0;

			if (parse_int_text(value, &oct)) {
				set_static_slot(config, 2, DYN_EQ_FILTER_HIGH_SHELF,
					config->static_sections[2].enabled,
					config->static_sections[2].freq_hz,
					config->static_sections[2].gain_db,
					oct_to_order(oct));
			}
			continue;
		}

		if (strcmp(key, "dyneq_lowpass_enable") == 0) {
			bool enabled = false;

			if (parse_bool_text(value, &enabled)) {
				set_static_slot(config, 3, DYN_EQ_FILTER_LOW_PASS, enabled,
					config->static_sections[3].freq_hz,
					config->static_sections[3].gain_db,
					config->static_sections[3].order);
			}
			continue;
		}

		if (strcmp(key, "dyneq_lowpass_freq") == 0) {
			float freq = 0.0f;

			if (parse_float_text(value, &freq)) {
				set_static_slot(config, 3, DYN_EQ_FILTER_LOW_PASS,
					config->static_sections[3].enabled, freq,
					config->static_sections[3].gain_db,
					config->static_sections[3].order);
			}
			continue;
		}

		if (strcmp(key, "dyneq_lowpass_oct") == 0) {
			int oct = 0;

			if (parse_int_text(value, &oct)) {
				set_static_slot(config, 3, DYN_EQ_FILTER_LOW_PASS,
					config->static_sections[3].enabled,
					config->static_sections[3].freq_hz,
					config->static_sections[3].gain_db,
					oct_to_order(oct));
			}
			continue;
		}

		if (strncmp(key, "dyneq_point", 11) == 0) {
			int parsed_point = -1;
			const char *field = NULL;
			DynEQDynamicBand *band;

			if (parse_point_key(key, &parsed_point, &field)) {
				if (parsed_point < 0 || parsed_point >= (int)DYN_EQ_MAX_DYNAMIC_BANDS) {
					continue;
				}

				band = &config->dynamic_bands[parsed_point];
				if (strcmp(field, "enable") == 0) {
					bool enabled = false;

					if (parse_bool_text(value, &enabled)) {
						band->enabled = enabled;
					}
				} else if (strcmp(field, "freq") == 0) {
					float freq = 0.0f;

					if (parse_float_text(value, &freq)) {
						band->freq_hz = freq;
					}
				} else if (strcmp(field, "q") == 0) {
					float q = 0.0f;

					if (parse_float_text(value, &q)) {
						band->q = q;
					}
				} else if (strcmp(field, "gain") == 0) {
					float gain = 0.0f;

					if (parse_float_text(value, &gain)) {
						band->gain_db = gain;
					}
				} else if (strcmp(field, "dyn_enable") == 0) {
					bool enabled = false;

					if (parse_bool_text(value, &enabled)) {
						band->dynamic_enable = enabled;
					}
				} else if (strcmp(field, "dyn_ctl") == 0) {
					float ctl = 0.0f;

					if (parse_float_text(value, &ctl)) {
						band->dynamic_range_db = (float)clamp_double((double)ctl, -6.0, 6.0);
					}
				}

			}
			continue;
		}

		/* Unknown keys are ignored so the config file can be extended safely. */
	}

	fclose(fp);
	config->static_count = DYN_EQ_MAX_STATIC_SECTIONS;
	config->dynamic_count = DYN_EQ_MAX_DYNAMIC_BANDS;
	normalize_config_shape(config);
	return 0;
}

void dyn_eq_config_reset(DynEQConfig *config, int sample_rate, int frame_ms)
{
	if (!config) {
		return;
	}

	memset(config, 0, sizeof(*config));
	config->sample_rate = sample_rate;
	config->frame_ms = frame_ms;
	config->channel_count = 1;
	if (sample_rate > 0 && frame_ms > 0) {
		config->frame_samples = (size_t)((sample_rate * frame_ms) / 1000);
	}
	config->static_count = DYN_EQ_MAX_STATIC_SECTIONS;
	config->dynamic_count = DYN_EQ_MAX_DYNAMIC_BANDS;
}

int dyn_eq_init(DynEQState *state,
		const DynEQConfig *config)
{
	if (!state || !config) {
		return -1;
	}

	memset(state, 0, sizeof(*state));
	state->config = *config;
	if (state->config.sample_rate <= 0 || state->config.frame_ms <= 0) {
		return -1;
	}

	if (state->config.frame_samples == 0) {
		state->config.frame_samples = (size_t)((state->config.sample_rate * state->config.frame_ms) / 1000);
	}

	if (state->config.frame_samples == 0) {
		return -1;
	}

	state->config.channel_count = (state->config.channel_count > 0) ? state->config.channel_count : 1;
	state->pcm_frame = (int16_t *)malloc(state->config.frame_samples * (size_t)state->config.channel_count * sizeof(int16_t));
	state->work_frame = (float *)malloc(state->config.frame_samples * (size_t)state->config.channel_count * sizeof(float));
	if (!state->pcm_frame || !state->work_frame) {
		dyn_eq_uninit(state);
		return -1;
	}

	state->runtime = dyn_eq_runtime_create(&state->config);
	if (!state->runtime) {
		dyn_eq_uninit(state);
		return -1;
	}

	return 0;
}

void dyn_eq_uninit(DynEQState *state)
{
	if (!state) {
		return;
	}

	free(state->pcm_frame);
	free(state->work_frame);
	state->pcm_frame = NULL;
	state->work_frame = NULL;
	dyn_eq_runtime_free(state->runtime);
	state->runtime = NULL;
}

size_t dyn_eq_process(DynEQState *state, size_t samples_read)
{
	size_t total_samples = 0;
	size_t *channel_counts;

	if (!state || !state->runtime || !state->pcm_frame || !state->work_frame) {
		return 0;
	}

	if (samples_read == 0) {
		return 0;
	}

	if (!state->runtime->has_effects) {
		return samples_read;
	}

	channel_counts = (size_t *)calloc((size_t)state->config.channel_count, sizeof(*channel_counts));
	if (!channel_counts) {
		return 0;
	}

	{
		size_t i;
		size_t band_index;
		size_t ch;

		memset(channel_counts, 0, (size_t)state->config.channel_count * sizeof(*channel_counts));

		for (ch = 0; ch < state->runtime->channel_count; ++ch) {
			DynEQChannelRuntime *channel = &state->runtime->channels[ch];

			for (band_index = 0; band_index < state->runtime->dynamic_count; ++band_index) {
				channel->dynamic_bands[band_index].detector_energy = 0.0;
			}
		}

		for (i = 0; i < samples_read; ++i) {
			ch = i % (size_t)state->config.channel_count;
			{
				DynEQChannelRuntime *channel = &state->runtime->channels[ch];
				double x = (double)state->pcm_frame[i] / 32768.0;
				double y = process_static_chain(channel, &state->config, x);

				state->work_frame[i] = (float)y;
				channel_counts[ch]++;

				for (band_index = 0; band_index < state->runtime->dynamic_count; ++band_index) {
					DynamicBandRuntime *band = &channel->dynamic_bands[band_index];
					double detected;

					if (!band->enabled || !band->dynamic_enable || band->freq_hz <= 0.0f) {
						continue;
					}

					detected = biquad_process(&band->detector, y);
					band->detector_energy += detected * detected;
				}
			}
		}

		for (ch = 0; ch < state->runtime->channel_count; ++ch) {
			DynEQChannelRuntime *channel = &state->runtime->channels[ch];
			size_t frame_count = channel_counts[ch];

			if (frame_count == 0) {
				continue;
			}

			for (band_index = 0; band_index < state->runtime->dynamic_count; ++band_index) {
				DynamicBandRuntime *band = &channel->dynamic_bands[band_index];
				double envelope_db;
				double strength;
				double dynamic_gain_db = 0.0;

				if (!band->enabled || !band->dynamic_enable || band->freq_hz <= 0.0f) {
					continue;
				}

				envelope_db = update_frame_envelope(band, (int)frame_count, state->config.sample_rate);
				strength = compute_dynamic_strength(envelope_db);
				dynamic_gain_db = (double)band->dynamic_range_db * strength;

				band->current_gain_db = (double)band->gain_db + dynamic_gain_db;
			}

			dyn_eq_runtime_rebuild_dynamic_peaks(channel, &state->config);
		}

		for (i = 0; i < samples_read; ++i) {
			ch = i % (size_t)state->config.channel_count;
			{
				DynEQChannelRuntime *channel = &state->runtime->channels[ch];
				double y = (double)state->work_frame[i];

				y = process_dynamic_chain(channel, &state->config, y);
				y = clamp_double(y, -1.0, 1.0);
				state->pcm_frame[i] = (int16_t)float_to_int16(y);
			}
		}
	}

	free(channel_counts);
	total_samples = samples_read;
	return total_samples;
}
