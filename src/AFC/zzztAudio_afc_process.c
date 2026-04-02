#include "../../include/zzztAudio_algorithm/zzztAudio_afc_process.h"
#include "../../include/zzztAudio_param_load.h"

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define FRAME_MS 10
#define MAX_NOTCHES 4
#define MAX_CANDIDATES 3
#define DETECT_SCORE_DB 5.0f
#define DETECT_DOMINANCE 1.05f
#define DETECT_CONFIRM_FRAMES 2
#define FILTER_HOLD_FRAMES 80
#define FILTER_ATTACK_STEP 0.08f
#define FILTER_RELEASE_STEP 0.04f
#define FILTER_RAMP_FRAMES 28

typedef struct {
    int active;
    int bin;
    float freq_hz;
    float q;
    float score_db;
    float target_mix;
    float current_mix;
    int active_frames;
    int frames_since_seen;
    float b0;
    float b1;
    float b2;
    float a1;
    float a2;
    float x1;
    float x2;
    float y1;
    float y2;
} NotchFilter;

typedef struct {
    int sample_rate;
    int frame_samples;
    int fft_bins;
    float *window;
    float *twiddle_cos;
    float *twiddle_sin;
    float *mag;
    int *tone_frames;
    NotchFilter filters[MAX_NOTCHES];
} HowlingSuppressor;

struct AFCRuntime {
    HowlingSuppressor suppressor;
    int16_t *io_buffer;
    float *float_frame;
};

static float clampf(float x, float lo, float hi) {
    if (x < lo) {
        return lo;
    }
    if (x > hi) {
        return hi;
    }
    return x;
}

static int supported_sample_rate(int sample_rate) {
    return sample_rate == 8000 || sample_rate == 16000 || sample_rate == 32000 ||
           sample_rate == 48000;
}

static float staged_target_mix(const NotchFilter *filter) {
    float score_term = clampf((filter->score_db - DETECT_SCORE_DB) / 5.0f, 0.0f, 1.0f);
    float ramp_frames = (float)FILTER_RAMP_FRAMES - 10.0f * score_term;
    float progress = clampf((float)filter->active_frames / ramp_frames, 0.0f, 1.0f);

    if (progress < 0.25f) {
        return filter->target_mix * (0.20f * (progress / 0.25f));
    }
    if (progress < 0.60f) {
        float local = (progress - 0.25f) / 0.35f;
        return filter->target_mix * (0.20f + 0.45f * local);
    }

    return filter->target_mix * (0.65f + 0.35f * (progress - 0.60f) / 0.40f);
}

static void design_notch(NotchFilter *filter, int sample_rate) {
    float omega = 2.0f * (float)M_PI * filter->freq_hz / (float)sample_rate;
    float alpha = sinf(omega) / (2.0f * filter->q);
    float a0 = 1.0f + alpha;

    filter->b0 = 1.0f / a0;
    filter->b1 = -2.0f * cosf(omega) / a0;
    filter->b2 = 1.0f / a0;
    filter->a1 = -2.0f * cosf(omega) / a0;
    filter->a2 = (1.0f - alpha) / a0;
}

static void activate_filter(HowlingSuppressor *hs, int slot, int bin, float freq_hz,
                            float score_db) {
    NotchFilter *filter = &hs->filters[slot];
    int was_active = filter->active;

    if (!was_active) {
        memset(filter, 0, sizeof(*filter));
    }

    filter->active = 1;
    filter->bin = bin;
    filter->freq_hz = freq_hz;
    filter->score_db = score_db;
    filter->target_mix = 1.0f;
    filter->current_mix = 0.0f;
    filter->active_frames = 0;
    filter->frames_since_seen = 0;
    filter->q = clampf(6.0f - score_db * 0.2f, 2.5f, 6.0f);
    design_notch(filter, hs->sample_rate);

    if (!was_active) {
        fprintf(stderr, "activate notch: %.1f Hz, Q=%.1f, score=%.1f dB, ramp=%.2f\n",
                freq_hz, filter->q, score_db, filter->target_mix);
    }
}

static float process_filter(NotchFilter *filter, float x) {
    float y = filter->b0 * x + filter->b1 * filter->x1 + filter->b2 * filter->x2 -
              filter->a1 * filter->y1 - filter->a2 * filter->y2;

    filter->x2 = filter->x1;
    filter->x1 = x;
    filter->y2 = filter->y1;
    filter->y1 = y;
    return y;
}

static void destroy_suppressor(HowlingSuppressor *hs) {
    if (hs == NULL) {
        return;
    }
    free(hs->window);
    free(hs->twiddle_cos);
    free(hs->twiddle_sin);
    free(hs->mag);
    free(hs->tone_frames);
    memset(hs, 0, sizeof(*hs));
}

static int init_suppressor(HowlingSuppressor *hs, int sample_rate) {
    int n;
    int bins;
    size_t table_size;

    memset(hs, 0, sizeof(*hs));
    hs->sample_rate = sample_rate;
    hs->frame_samples = sample_rate / (1000 / FRAME_MS);
    hs->fft_bins = hs->frame_samples / 2 + 1;

    n = hs->frame_samples;
    bins = hs->fft_bins;
    table_size = (size_t)n * (size_t)bins;

    hs->window = (float *)malloc(sizeof(float) * (size_t)n);
    hs->twiddle_cos = (float *)malloc(sizeof(float) * table_size);
    hs->twiddle_sin = (float *)malloc(sizeof(float) * table_size);
    hs->mag = (float *)malloc(sizeof(float) * (size_t)bins);
    hs->tone_frames = (int *)calloc((size_t)bins, sizeof(int));

    if (hs->window == NULL || hs->twiddle_cos == NULL || hs->twiddle_sin == NULL ||
        hs->mag == NULL || hs->tone_frames == NULL) {
        destroy_suppressor(hs);
        return 0;
    }

    for (int i = 0; i < n; ++i) {
        hs->window[i] = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * (float)i / (float)(n - 1));
    }

    for (int k = 0; k < bins; ++k) {
        for (int i = 0; i < n; ++i) {
            float angle = 2.0f * (float)M_PI * (float)k * (float)i / (float)n;
            size_t idx = (size_t)k * (size_t)n + (size_t)i;
            hs->twiddle_cos[idx] = cosf(angle);
            hs->twiddle_sin[idx] = -sinf(angle);
        }
    }

    return 1;
}

static void compute_magnitude_spectrum(HowlingSuppressor *hs, const float *frame) {
    int n = hs->frame_samples;

    for (int k = 0; k < hs->fft_bins; ++k) {
        float re = 0.0f;
        float im = 0.0f;
        size_t base = (size_t)k * (size_t)n;

        for (int i = 0; i < n; ++i) {
            float sample = frame[i] * hs->window[i];
            re += sample * hs->twiddle_cos[base + (size_t)i];
            im += sample * hs->twiddle_sin[base + (size_t)i];
        }

        hs->mag[k] = sqrtf(re * re + im * im);
    }
}

static float frame_rms(const float *frame, int n) {
    float acc = 0.0f;

    for (int i = 0; i < n; ++i) {
        acc += frame[i] * frame[i];
    }

    return sqrtf(acc / (float)n);
}

static int choose_candidate_slot(const float *scores, const int *bins, int candidate_count,
                                 float score, int bin) {
    int insert_at = -1;

    for (int i = 0; i < candidate_count; ++i) {
        if (scores[i] < 0.0f) {
            insert_at = i;
            break;
        }
        if (abs(bins[i] - bin) <= 3) {
            if (score > scores[i]) {
                insert_at = i;
            } else {
                return -1;
            }
            break;
        }
    }

    if (insert_at >= 0) {
        return insert_at;
    }

    int worst = 0;
    for (int i = 1; i < candidate_count; ++i) {
        if (scores[i] < scores[worst]) {
            worst = i;
        }
    }
    return score > scores[worst] ? worst : -1;
}

static void update_filters(HowlingSuppressor *hs, const int *candidate_bins,
                           const float *candidate_scores, int candidate_count) {
    float bin_hz = (float)hs->sample_rate / (float)hs->frame_samples;

    for (int i = 0; i < MAX_NOTCHES; ++i) {
        if (hs->filters[i].active) {
            hs->filters[i].active_frames++;
            hs->filters[i].frames_since_seen++;
        }
    }

    for (int c = 0; c < candidate_count; ++c) {
        int bin = candidate_bins[c];
        float score = candidate_scores[c];
        int match = -1;
        int free_slot = -1;

        if (bin < 0 || score < 0.0f) {
            continue;
        }

        for (int i = 0; i < MAX_NOTCHES; ++i) {
            if (!hs->filters[i].active) {
                if (free_slot < 0) {
                    free_slot = i;
                }
                continue;
            }

            if (abs(hs->filters[i].bin - bin) <= 2) {
                match = i;
                break;
            }
        }

        if (match >= 0) {
            hs->filters[match].bin = bin;
            hs->filters[match].freq_hz = bin * bin_hz;
            hs->filters[match].score_db = score;
            hs->filters[match].frames_since_seen = 0;
            hs->filters[match].target_mix = 1.0f;
            hs->filters[match].q = clampf(6.0f - score * 0.2f, 2.5f, 6.0f);
            design_notch(&hs->filters[match], hs->sample_rate);
        } else if (free_slot >= 0) {
            activate_filter(hs, free_slot, bin, bin * bin_hz, score);
        }
    }

    for (int i = 0; i < MAX_NOTCHES; ++i) {
        if (!hs->filters[i].active) {
            continue;
        }

        if (hs->filters[i].frames_since_seen > FILTER_HOLD_FRAMES) {
            hs->filters[i].target_mix = 0.0f;
        }

        float desired_mix = staged_target_mix(&hs->filters[i]);
        if (hs->filters[i].frames_since_seen > FILTER_HOLD_FRAMES) {
            desired_mix = 0.0f;
        }

        if (hs->filters[i].current_mix < desired_mix) {
            hs->filters[i].current_mix =
                fminf(hs->filters[i].current_mix + FILTER_ATTACK_STEP,
                      desired_mix);
        } else {
            hs->filters[i].current_mix =
                fmaxf(hs->filters[i].current_mix - FILTER_RELEASE_STEP,
                      desired_mix);
        }

        if (hs->filters[i].frames_since_seen > FILTER_HOLD_FRAMES &&
            hs->filters[i].current_mix <= 0.001f) {
            fprintf(stderr, "release notch: %.1f Hz\n", hs->filters[i].freq_hz);
            memset(&hs->filters[i], 0, sizeof(hs->filters[i]));
        }
    }
}

static void analyze_frame(HowlingSuppressor *hs, const float *frame) {
    const float min_freq_hz = 250.0f;
    const float max_freq_hz = (float)hs->sample_rate * 0.45f;
    float rms = frame_rms(frame, hs->frame_samples);
    float noise_floor = fmaxf(rms * 4.0f, 1e-5f);
    float candidate_scores[MAX_CANDIDATES];
    int candidate_bins[MAX_CANDIDATES];

    for (int i = 0; i < MAX_CANDIDATES; ++i) {
        candidate_scores[i] = -1.0f;
        candidate_bins[i] = -1;
    }

    compute_magnitude_spectrum(hs, frame);

    for (int k = 2; k < hs->fft_bins - 2; ++k) {
        float freq_hz = (float)k * (float)hs->sample_rate / (float)hs->frame_samples;
        float neighborhood = (hs->mag[k - 2] + hs->mag[k - 1] + hs->mag[k + 1] +
                              hs->mag[k + 2]) *
                             0.25f;
        float score_db;
        int slot;

        if (freq_hz < min_freq_hz || freq_hz > max_freq_hz) {
            hs->tone_frames[k] = 0;
            continue;
        }

        if (hs->mag[k] < noise_floor) {
            hs->tone_frames[k] = hs->tone_frames[k] > 0 ? hs->tone_frames[k] - 1 : 0;
            continue;
        }

        score_db = 20.0f * log10f((hs->mag[k] + 1e-6f) / (neighborhood + 1e-6f));
        if (score_db > DETECT_SCORE_DB &&
            hs->mag[k] > hs->mag[k - 1] * DETECT_DOMINANCE &&
            hs->mag[k] > hs->mag[k + 1] * DETECT_DOMINANCE) {
            hs->tone_frames[k]++;
        } else {
            hs->tone_frames[k] = hs->tone_frames[k] > 0 ? hs->tone_frames[k] - 1 : 0;
        }

        if (hs->tone_frames[k] < DETECT_CONFIRM_FRAMES) {
            continue;
        }

        slot = choose_candidate_slot(candidate_scores, candidate_bins, MAX_CANDIDATES,
                                     score_db, k);
        if (slot >= 0) {
            candidate_scores[slot] = score_db;
            candidate_bins[slot] = k;
        }
    }

    update_filters(hs, candidate_bins, candidate_scores, MAX_CANDIDATES);
}

static void process_frame(HowlingSuppressor *hs, float *frame, int valid_samples) {
    analyze_frame(hs, frame);

    for (int i = 0; i < valid_samples; ++i) {
        float y = frame[i];

        for (int f = 0; f < MAX_NOTCHES; ++f) {
            if (hs->filters[f].active) {
                float notch_y = process_filter(&hs->filters[f], y);
                y += hs->filters[f].current_mix * (notch_y - y);
            }
        }

        frame[i] = clampf(y, -1.0f, 1.0f);
    }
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

static void afc_config_apply_derived(AFCConfig *config)
{
    if (!config) {
        return;
    }

    if (config->sample_rate <= 0) {
        config->sample_rate = 16000;
    }

    if (config->channel_count <= 0) {
        config->channel_count = 1;
    }

    config->frame_samples = (size_t)config->sample_rate / 100U;
    if (config->frame_samples == 0) {
        config->frame_samples = 1;
    }
}

void afc_config_reset(AFCConfig *config, int sample_rate, int channel_count)
{
    if (!config) {
        return;
    }

    memset(config, 0, sizeof(*config));
    config->sample_rate = sample_rate;
    config->channel_count = channel_count;
    config->bypass = false;
    afc_config_apply_derived(config);
}

static int afc_basic_param_apply(const char *key, const char *value, void *user_data)
{
    AFCConfig *config = (AFCConfig *)user_data;
    int int_value;

    if (!config || !key || !value) {
        return -1;
    }

    if (equals_ignore_case(key, "SampleRate")) {
        if (!parse_int_text(value, &int_value) || int_value <= 0) {
            return -1;
        }
        config->sample_rate = int_value;
        afc_config_apply_derived(config);
        return 0;
    }

    if (equals_ignore_case(key, "Channel")) {
        if (!parse_int_text(value, &int_value) || int_value <= 0) {
            return -1;
        }
        config->channel_count = int_value;
        afc_config_apply_derived(config);
        return 0;
    }

    return 0;
}

static int afc_section_param_apply(const char *key, const char *value, void *user_data)
{
    AFCConfig *config = (AFCConfig *)user_data;
    bool bool_value;

    if (!config || !key || !value) {
        return -1;
    }

    if (equals_ignore_case(key, "afc_bypass")) {
        if (!parse_bool_text(value, &bool_value)) {
            return -1;
        }
        config->bypass = bool_value;
        return 0;
    }

    return 0;
}

static AFCRuntime *afc_runtime_create(const AFCConfig *config)
{
    AFCRuntime *runtime;

    if (!config) {
        return NULL;
    }

    runtime = (AFCRuntime *)calloc(1, sizeof(*runtime));
    if (!runtime) {
        return NULL;
    }

    if (!init_suppressor(&runtime->suppressor, config->sample_rate)) {
        free(runtime);
        return NULL;
    }

    runtime->io_buffer = (int16_t *)malloc(sizeof(int16_t) * (size_t)runtime->suppressor.frame_samples);
    runtime->float_frame = (float *)malloc(sizeof(float) * (size_t)runtime->suppressor.frame_samples);
    if (runtime->io_buffer == NULL || runtime->float_frame == NULL) {
        destroy_suppressor(&runtime->suppressor);
        free(runtime->io_buffer);
        free(runtime->float_frame);
        free(runtime);
        return NULL;
    }

    return runtime;
}

static void afc_runtime_free(AFCRuntime *runtime)
{
    if (!runtime) {
        return;
    }

    free(runtime->io_buffer);
    free(runtime->float_frame);
    destroy_suppressor(&runtime->suppressor);
    free(runtime);
}

int afc_prepare(AFCState *state, const AFCConfig *config)
{
    if (!state || !config) {
        return -1;
    }

    memset(state, 0, sizeof(*state));
    state->config = *config;
    afc_config_apply_derived(&state->config);

    if (!supported_sample_rate(state->config.sample_rate)) {
        fprintf(stderr, "Error: AFC supports sample rates 8000, 16000, 32000, 48000.\n");
        return -1;
    }

    if (state->config.channel_count != 1) {
        fprintf(stderr, "Error: AFC currently supports mono input only.\n");
        return -1;
    }

    state->runtime = afc_runtime_create(&state->config);
    if (!state->runtime) {
        return -1;
    }

    return 0;
}

int afc_config_load_from_file(AFCConfig *config, const char *path)
{
    const zzzt_audio_param_binding_t bindings[] = {
        {"Basic", afc_basic_param_apply, config},
        {"AFC", afc_section_param_apply, config},
    };

    if (!config || !path) {
        return -1;
    }

    return zzzt_audio_param_load_file(path, bindings, sizeof(bindings) / sizeof(bindings[0]));
}

int afc_init(AFCState *state, const AFCConfig *config)
{
    if (!state || !config) {
        return -1;
    }

    if (afc_prepare(state, config) != 0) {
        return -1;
    }

    return 0;
}

void afc_uninit(AFCState *state)
{
    if (!state) {
        return;
    }

    afc_runtime_free(state->runtime);
    state->runtime = NULL;
}

int afc_process_frame(AFCState *state, int16_t *buffer, size_t frame_samples, size_t channels)
{
    size_t i;

    if (!state || !state->runtime || !buffer || frame_samples == 0 || channels == 0) {
        return -1;
    }

    if (channels != 1 || frame_samples != (size_t)state->runtime->suppressor.frame_samples) {
        return -1;
    }

    for (i = 0; i < frame_samples; ++i) {
        state->runtime->float_frame[i] = (float)buffer[i] / 32768.0f;
    }

    process_frame(&state->runtime->suppressor, state->runtime->float_frame, (int)frame_samples);

    for (i = 0; i < frame_samples; ++i) {
        float scaled = clampf(state->runtime->float_frame[i], -1.0f, 1.0f) * 32767.0f;
        if (scaled >= 0.0f) {
            buffer[i] = (int16_t)(scaled + 0.5f);
        } else {
            buffer[i] = (int16_t)(scaled - 0.5f);
        }
    }

    return 0;
}

size_t afc_process(AFCState *state, size_t samples_read)
{
    if (!state || !state->runtime || !state->runtime->io_buffer) {
        return 0;
    }

    if (samples_read == 0) {
        return 0;
    }

    if (state->config.bypass) {
        return samples_read;
    }

    if (afc_process_frame(state, state->runtime->io_buffer, samples_read, 1) != 0) {
        return 0;
    }

    return samples_read;
}

