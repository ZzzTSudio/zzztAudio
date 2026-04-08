#include "../../../include/zzztAudio_algorithm/zzztAudio_gtcrn_ns_process.h"
#include "../../../include/zzztAudio_algorithm/onnxruntime_c_api.h"
#include "../../../include/zzztAudio_param_load.h"

#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define GTCRN_NFFT 512
#define GTCRN_HOP_SIZE 256
#define GTCRN_FRAME_SAMPLES GTCRN_HOP_SIZE
#define GTCRN_FREQ_BINS 257

#define GTCRN_CONV_SIZE (2 * 1 * 16 * 16 * 33)
#define GTCRN_TRA_SIZE (2 * 3 * 1 * 1 * 16)
#define GTCRN_INTER_SIZE (2 * 1 * 33 * 16)
#define GTCRN_SPEC_SIZE (GTCRN_FREQ_BINS * 2)

typedef struct {
    float re;
    float im;
} gtcrn_complex;

struct GtcrnNsRuntime {
    const OrtApi* api;
    OrtEnv* env;
    OrtSessionOptions* session_options;
    OrtSession* session;
    OrtMemoryInfo* memory_info;
    OrtValue* input_tensors[4];
    OrtValue* output_tensors[4];

    float window[GTCRN_NFFT];
    float analysis_buffer[GTCRN_NFFT];
    float overlap_buffer[GTCRN_NFFT];
    gtcrn_complex fft_buffer[GTCRN_NFFT];

    float input_spec[GTCRN_SPEC_SIZE];
    float output_spec[GTCRN_SPEC_SIZE];

    float conv_state[GTCRN_CONV_SIZE];
    float tra_state[GTCRN_TRA_SIZE];
    float inter_state[GTCRN_INTER_SIZE];

    float conv_state_out[GTCRN_CONV_SIZE];
    float tra_state_out[GTCRN_TRA_SIZE];
    float inter_state_out[GTCRN_INTER_SIZE];

    char last_error[512];
};

/* 工作目录为仓库根目录时的默认相对路径；也可由 [GtcrnNs] gtcrn_ns_model_path 或 main 覆盖 */
static const char GTCRN_DEFAULT_MODEL[] = "test/models/gtcrn_simple.onnx";

static const char* GTCRN_INPUT_NAMES[4] = {
    "mix",
    "conv_cache",
    "tra_cache",
    "inter_cache",
};

static const char* GTCRN_OUTPUT_NAMES[4] = {
    "enh",
    "conv_cache_out",
    "tra_cache_out",
    "inter_cache_out",
};

static void gtcrn_runtime_set_error(struct GtcrnNsRuntime* ctx, const char* fmt, ...) {
    va_list args;

    if (ctx == NULL) {
        return;
    }

    va_start(args, fmt);
    vsnprintf(ctx->last_error, sizeof(ctx->last_error), fmt, args);
    va_end(args);
}

static void gtcrn_ns_state_set_error(GtcrnNsState* state, const char* fmt, ...) {
    va_list args;

    if (state == NULL) {
        return;
    }

    va_start(args, fmt);
    vsnprintf(state->last_error, sizeof(state->last_error), fmt, args);
    va_end(args);
}

static void gtcrn_ns_copy_ctx_error(GtcrnNsState* state, const struct GtcrnNsRuntime* ctx) {
    size_t n = 0;

    if (state == NULL) {
        return;
    }

    if (ctx == NULL || ctx->last_error[0] == '\0') {
        gtcrn_ns_state_set_error(state, "no error");
        return;
    }

    n = strlen(ctx->last_error);
    if (n >= sizeof(state->last_error)) {
        n = sizeof(state->last_error) - 1;
    }
    memcpy(state->last_error, ctx->last_error, n);
    state->last_error[n] = '\0';
}

static int gtcrn_runtime_fail_ort(struct GtcrnNsRuntime* ctx, OrtStatus* status, const char* op_name) {
    const char* message = NULL;

    if (ctx == NULL || status == NULL) {
        return -1;
    }

    message = ctx->api->GetErrorMessage(status);
    gtcrn_runtime_set_error(
        ctx,
        "%s failed: %s",
        op_name,
        message != NULL ? message : "unknown error");
    ctx->api->ReleaseStatus(status);
    return -1;
}

static int gtcrn_runtime_check_ort(struct GtcrnNsRuntime* ctx, OrtStatus* status, const char* op_name) {
    if (status == NULL) {
        return 0;
    }
    return gtcrn_runtime_fail_ort(ctx, status, op_name);
}

static void gtcrn_fft(gtcrn_complex* data, int inverse) {
    size_t n = GTCRN_NFFT;
    size_t i = 0;
    size_t j = 0;
    size_t len = 0;

    for (i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        while ((j & bit) != 0) {
            j ^= bit;
            bit >>= 1;
        }
        j ^= bit;
        if (i < j) {
            gtcrn_complex tmp = data[i];
            data[i] = data[j];
            data[j] = tmp;
        }
    }

    for (len = 2; len <= n; len <<= 1) {
        double angle = (inverse ? 2.0 : -2.0) * M_PI / (double)len;
        float wlen_re = (float)cos(angle);
        float wlen_im = (float)sin(angle);
        size_t half = len >> 1;
        size_t base = 0;

        for (base = 0; base < n; base += len) {
            float w_re = 1.0f;
            float w_im = 0.0f;
            size_t k = 0;

            for (k = 0; k < half; ++k) {
                gtcrn_complex u = data[base + k];
                gtcrn_complex v = data[base + k + half];
                gtcrn_complex t;
                float next_w_re = w_re * wlen_re - w_im * wlen_im;
                float next_w_im = w_re * wlen_im + w_im * wlen_re;

                t.re = v.re * w_re - v.im * w_im;
                t.im = v.re * w_im + v.im * w_re;

                data[base + k].re = u.re + t.re;
                data[base + k].im = u.im + t.im;
                data[base + k + half].re = u.re - t.re;
                data[base + k + half].im = u.im - t.im;

                w_re = next_w_re;
                w_im = next_w_im;
            }
        }
    }

    if (inverse) {
        float scale = 1.0f / (float)n;
        for (i = 0; i < n; ++i) {
            data[i].re *= scale;
            data[i].im *= scale;
        }
    }
}

static void gtcrn_init_window(struct GtcrnNsRuntime* ctx) {
    size_t i = 0;

    for (i = 0; i < GTCRN_NFFT; ++i) {
        double phase = 2.0 * M_PI * (double)i / (double)GTCRN_NFFT;
        double hann = 0.5 * (1.0 - cos(phase));
        ctx->window[i] = (float)sqrt(hann);
    }
}

static void gtcrn_release_tensors(struct GtcrnNsRuntime* ctx) {
    size_t i = 0;

    if (ctx == NULL || ctx->api == NULL) {
        return;
    }

    for (i = 0; i < 4; ++i) {
        if (ctx->input_tensors[i] != NULL) {
            ctx->api->ReleaseValue(ctx->input_tensors[i]);
            ctx->input_tensors[i] = NULL;
        }
        if (ctx->output_tensors[i] != NULL) {
            ctx->api->ReleaseValue(ctx->output_tensors[i]);
            ctx->output_tensors[i] = NULL;
        }
    }
}

static int gtcrn_create_io_tensors(struct GtcrnNsRuntime* ctx) {
    static const int64_t spec_shape[4] = {1, GTCRN_FREQ_BINS, 1, 2};
    static const int64_t conv_shape[5] = {2, 1, 16, 16, 33};
    static const int64_t tra_shape[5] = {2, 3, 1, 1, 16};
    static const int64_t inter_shape[4] = {2, 1, 33, 16};

    gtcrn_release_tensors(ctx);

    if (gtcrn_runtime_check_ort(ctx,
            ctx->api->CreateTensorWithDataAsOrtValue(
                ctx->memory_info,
                ctx->input_spec,
                sizeof(ctx->input_spec),
                spec_shape,
                4,
                ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,
                &ctx->input_tensors[0]),
            "CreateTensorWithDataAsOrtValue(input_spec)") != 0) {
        return -1;
    }

    if (gtcrn_runtime_check_ort(ctx,
            ctx->api->CreateTensorWithDataAsOrtValue(
                ctx->memory_info,
                ctx->conv_state,
                sizeof(ctx->conv_state),
                conv_shape,
                5,
                ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,
                &ctx->input_tensors[1]),
            "CreateTensorWithDataAsOrtValue(conv_state)") != 0) {
        return -1;
    }

    if (gtcrn_runtime_check_ort(ctx,
            ctx->api->CreateTensorWithDataAsOrtValue(
                ctx->memory_info,
                ctx->tra_state,
                sizeof(ctx->tra_state),
                tra_shape,
                5,
                ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,
                &ctx->input_tensors[2]),
            "CreateTensorWithDataAsOrtValue(tra_state)") != 0) {
        return -1;
    }

    if (gtcrn_runtime_check_ort(ctx,
            ctx->api->CreateTensorWithDataAsOrtValue(
                ctx->memory_info,
                ctx->inter_state,
                sizeof(ctx->inter_state),
                inter_shape,
                4,
                ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,
                &ctx->input_tensors[3]),
            "CreateTensorWithDataAsOrtValue(inter_state)") != 0) {
        return -1;
    }

    if (gtcrn_runtime_check_ort(ctx,
            ctx->api->CreateTensorWithDataAsOrtValue(
                ctx->memory_info,
                ctx->output_spec,
                sizeof(ctx->output_spec),
                spec_shape,
                4,
                ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,
                &ctx->output_tensors[0]),
            "CreateTensorWithDataAsOrtValue(output_spec)") != 0) {
        return -1;
    }

    if (gtcrn_runtime_check_ort(ctx,
            ctx->api->CreateTensorWithDataAsOrtValue(
                ctx->memory_info,
                ctx->conv_state_out,
                sizeof(ctx->conv_state_out),
                conv_shape,
                5,
                ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,
                &ctx->output_tensors[1]),
            "CreateTensorWithDataAsOrtValue(conv_state_out)") != 0) {
        return -1;
    }

    if (gtcrn_runtime_check_ort(ctx,
            ctx->api->CreateTensorWithDataAsOrtValue(
                ctx->memory_info,
                ctx->tra_state_out,
                sizeof(ctx->tra_state_out),
                tra_shape,
                5,
                ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,
                &ctx->output_tensors[2]),
            "CreateTensorWithDataAsOrtValue(tra_state_out)") != 0) {
        return -1;
    }

    if (gtcrn_runtime_check_ort(ctx,
            ctx->api->CreateTensorWithDataAsOrtValue(
                ctx->memory_info,
                ctx->inter_state_out,
                sizeof(ctx->inter_state_out),
                inter_shape,
                4,
                ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,
                &ctx->output_tensors[3]),
            "CreateTensorWithDataAsOrtValue(inter_state_out)") != 0) {
        return -1;
    }

    return 0;
}

static int gtcrn_run_model(struct GtcrnNsRuntime* ctx) {
    if (gtcrn_runtime_check_ort(ctx,
            ctx->api->Run(
                ctx->session,
                NULL,
                GTCRN_INPUT_NAMES,
                (const OrtValue* const*)ctx->input_tensors,
                4,
                GTCRN_OUTPUT_NAMES,
                4,
                ctx->output_tensors),
            "Run") != 0) {
        return -1;
    }

    memcpy(ctx->conv_state, ctx->conv_state_out, sizeof(ctx->conv_state));
    memcpy(ctx->tra_state, ctx->tra_state_out, sizeof(ctx->tra_state));
    memcpy(ctx->inter_state, ctx->inter_state_out, sizeof(ctx->inter_state));
    return 0;
}

static void gtcrn_analyze(struct GtcrnNsRuntime* ctx, const float input[GTCRN_HOP_SIZE]) {
    size_t i = 0;

    memmove(
        ctx->analysis_buffer,
        ctx->analysis_buffer + GTCRN_HOP_SIZE,
        sizeof(float) * (GTCRN_NFFT - GTCRN_HOP_SIZE));
    memcpy(
        ctx->analysis_buffer + (GTCRN_NFFT - GTCRN_HOP_SIZE),
        input,
        sizeof(float) * GTCRN_HOP_SIZE);

    for (i = 0; i < GTCRN_NFFT; ++i) {
        ctx->fft_buffer[i].re = ctx->analysis_buffer[i] * ctx->window[i];
        ctx->fft_buffer[i].im = 0.0f;
    }

    gtcrn_fft(ctx->fft_buffer, 0);

    for (i = 0; i < GTCRN_FREQ_BINS; ++i) {
        ctx->input_spec[i * 2] = ctx->fft_buffer[i].re;
        ctx->input_spec[i * 2 + 1] = ctx->fft_buffer[i].im;
    }
}

static void gtcrn_synthesize(struct GtcrnNsRuntime* ctx, float output[GTCRN_HOP_SIZE]) {
    size_t i = 0;

    for (i = 0; i < GTCRN_FREQ_BINS; ++i) {
        ctx->fft_buffer[i].re = ctx->output_spec[i * 2];
        ctx->fft_buffer[i].im = ctx->output_spec[i * 2 + 1];
    }

    ctx->fft_buffer[0].im = 0.0f;
    ctx->fft_buffer[GTCRN_FREQ_BINS - 1].im = 0.0f;

    for (i = GTCRN_FREQ_BINS; i < GTCRN_NFFT; ++i) {
        size_t mirrored = GTCRN_NFFT - i;
        ctx->fft_buffer[i].re = ctx->fft_buffer[mirrored].re;
        ctx->fft_buffer[i].im = -ctx->fft_buffer[mirrored].im;
    }

    gtcrn_fft(ctx->fft_buffer, 1);

    for (i = 0; i < GTCRN_NFFT; ++i) {
        ctx->overlap_buffer[i] += ctx->fft_buffer[i].re * ctx->window[i];
    }

    memcpy(output, ctx->overlap_buffer, sizeof(float) * GTCRN_HOP_SIZE);
    memmove(
        ctx->overlap_buffer,
        ctx->overlap_buffer + GTCRN_HOP_SIZE,
        sizeof(float) * (GTCRN_NFFT - GTCRN_HOP_SIZE));
    memset(
        ctx->overlap_buffer + (GTCRN_NFFT - GTCRN_HOP_SIZE),
        0,
        sizeof(float) * GTCRN_HOP_SIZE);
}

static void gtcrn_runtime_reset(struct GtcrnNsRuntime* ctx) {
    if (ctx == NULL) {
        return;
    }

    memset(ctx->analysis_buffer, 0, sizeof(ctx->analysis_buffer));
    memset(ctx->overlap_buffer, 0, sizeof(ctx->overlap_buffer));
    memset(ctx->input_spec, 0, sizeof(ctx->input_spec));
    memset(ctx->output_spec, 0, sizeof(ctx->output_spec));
    memset(ctx->conv_state, 0, sizeof(ctx->conv_state));
    memset(ctx->tra_state, 0, sizeof(ctx->tra_state));
    memset(ctx->inter_state, 0, sizeof(ctx->inter_state));
    memset(ctx->conv_state_out, 0, sizeof(ctx->conv_state_out));
    memset(ctx->tra_state_out, 0, sizeof(ctx->tra_state_out));
    memset(ctx->inter_state_out, 0, sizeof(ctx->inter_state_out));
    ctx->last_error[0] = '\0';
}

static int gtcrn_runtime_process_hop(
    struct GtcrnNsRuntime* ctx,
    const float input[GTCRN_HOP_SIZE],
    float output[GTCRN_HOP_SIZE]
) {
    if (ctx == NULL || input == NULL || output == NULL) {
        return -1;
    }

    gtcrn_analyze(ctx, input);
    if (gtcrn_run_model(ctx) != 0) {
        return -1;
    }
    gtcrn_synthesize(ctx, output);
    return 0;
}

static int gtcrn_runtime_init(struct GtcrnNsRuntime* ctx, const char* model_path) {
    const char* resolved_model =
        (model_path != NULL && model_path[0] != '\0') ? model_path : GTCRN_DEFAULT_MODEL;

    if (ctx == NULL) {
        return -1;
    }

    memset(ctx, 0, sizeof(*ctx));
    ctx->api = OrtGetApiBase()->GetApi(ORT_API_VERSION);
    if (ctx->api == NULL) {
        gtcrn_runtime_set_error(ctx, "GetApi returned NULL");
        return -1;
    }

    gtcrn_init_window(ctx);

    if (gtcrn_runtime_check_ort(ctx,
            ctx->api->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "gtcrn_c", &ctx->env),
            "CreateEnv") != 0) {
        return -1;
    }

    if (gtcrn_runtime_check_ort(ctx,
            ctx->api->CreateSessionOptions(&ctx->session_options),
            "CreateSessionOptions") != 0) {
        return -1;
    }

    if (gtcrn_runtime_check_ort(ctx,
            ctx->api->SetIntraOpNumThreads(ctx->session_options, 1),
            "SetIntraOpNumThreads") != 0) {
        return -1;
    }

    if (gtcrn_runtime_check_ort(ctx,
            ctx->api->SetInterOpNumThreads(ctx->session_options, 1),
            "SetInterOpNumThreads") != 0) {
        return -1;
    }

    if (gtcrn_runtime_check_ort(ctx,
            ctx->api->SetSessionGraphOptimizationLevel(ctx->session_options, ORT_ENABLE_ALL),
            "SetSessionGraphOptimizationLevel") != 0) {
        return -1;
    }

    if (gtcrn_runtime_check_ort(ctx,
            ctx->api->CreateSession(ctx->env, resolved_model, ctx->session_options, &ctx->session),
            "CreateSession") != 0) {
        return -1;
    }

    if (gtcrn_runtime_check_ort(ctx,
            ctx->api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &ctx->memory_info),
            "CreateCpuMemoryInfo") != 0) {
        return -1;
    }

    if (gtcrn_create_io_tensors(ctx) != 0) {
        return -1;
    }

    gtcrn_runtime_reset(ctx);
    return 0;
}

static void gtcrn_runtime_destroy(struct GtcrnNsRuntime* ctx) {
    if (ctx == NULL) {
        return;
    }

    if (ctx->api != NULL) {
        gtcrn_release_tensors(ctx);

        if (ctx->memory_info != NULL) {
            ctx->api->ReleaseMemoryInfo(ctx->memory_info);
        }
        if (ctx->session != NULL) {
            ctx->api->ReleaseSession(ctx->session);
        }
        if (ctx->session_options != NULL) {
            ctx->api->ReleaseSessionOptions(ctx->session_options);
        }
        if (ctx->env != NULL) {
            ctx->api->ReleaseEnv(ctx->env);
        }
    }

    free(ctx);
}

static float gtcrn_pcm16_to_float(int16_t sample) {
    return (float)sample / 32768.0f;
}

static int16_t gtcrn_float_to_pcm16(float sample) {
    int32_t q = 0;

    if (sample > 1.0f) {
        sample = 1.0f;
    } else if (sample < -1.0f) {
        sample = -1.0f;
    }

    q = (int32_t)(sample * 32767.0f + (sample >= 0.0f ? 0.5f : -0.5f));
    if (q > 32767) {
        q = 32767;
    } else if (q < -32768) {
        q = -32768;
    }

    return (int16_t)q;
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

static void gtcrn_ns_config_normalize(GtcrnNsConfig *config)
{
	if (!config) {
		return;
	}

	/* 算法固定 16 kHz / 16 ms / 单声道 */
	config->sample_rate = GTCRN_NS_FIXED_SAMPLE_RATE;
	config->frame_ms = GTCRN_NS_FIXED_FRAME_MS;
	config->channel_count = 1;
	config->frame_samples = (size_t)((config->sample_rate * config->frame_ms) / 1000);
}

static int gtcrn_ns_basic_param_apply(const char *key, const char *value, void *user_data)
{
	GtcrnNsConfig *config;
	int int_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	config = (GtcrnNsConfig *)user_data;
	if (equals_ignore_case(key, "SampleRate")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->sample_rate = int_value;
		gtcrn_ns_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "Channel")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->channel_count = int_value;
		gtcrn_ns_config_normalize(config);
		return 0;
	}

	if (equals_ignore_case(key, "FrameMs")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->frame_ms = int_value;
		gtcrn_ns_config_normalize(config);
		return 0;
	}

	return 0;
}

static int gtcrn_ns_algo_param_apply(const char *key, const char *value, void *user_data)
{
	GtcrnNsConfig *config;
	bool bool_value;

	if (!key || !value || !user_data) {
		return -1;
	}

	config = (GtcrnNsConfig *)user_data;
	if (equals_ignore_case(key, "gtcrn_ns_bypass")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->bypass = bool_value;
		return 0;
	}

	if (equals_ignore_case(key, "gtcrn_ns_model_path")) {
		size_t len = strlen(value);
		if (len >= sizeof(config->model_path)) {
			return -1;
		}
		memcpy(config->model_path, value, len + 1);
		return 0;
	}

	return 0;
}

void gtcrn_ns_config_reset(GtcrnNsConfig *config, int sample_rate, int frame_ms)
{
	(void)sample_rate;
	(void)frame_ms;

	if (!config) {
		return;
	}

	memset(config, 0, sizeof(*config));
	config->bypass = false;
	gtcrn_ns_config_normalize(config);
}

int gtcrn_ns_config_load_from_file(GtcrnNsConfig *config, const char *path)
{
	const zzzt_audio_param_binding_t bindings[] = {
		{"Basic", gtcrn_ns_basic_param_apply, config},
		{"GtcrnNs", gtcrn_ns_algo_param_apply, config},
	};

	if (!config || !path) {
		return -1;
	}

	return zzzt_audio_param_load_file(path, bindings, sizeof(bindings) / sizeof(bindings[0]));
}

int gtcrn_ns_init(GtcrnNsState *state, const GtcrnNsConfig *config)
{
	struct GtcrnNsRuntime *runtime = NULL;
	const char *model_path = NULL;
	size_t frame_samples = 0;
	size_t buf_samples = 0;

	if (!state || !config) {
		return -1;
	}

	memset(state, 0, sizeof(*state));
	state->config = *config;
	gtcrn_ns_config_normalize(&state->config);

	if (state->config.sample_rate != GTCRN_NS_FIXED_SAMPLE_RATE ||
			state->config.frame_ms != GTCRN_NS_FIXED_FRAME_MS ||
			state->config.channel_count != 1 ||
			state->config.frame_samples != (size_t)GTCRN_FRAME_SAMPLES) {
		gtcrn_ns_state_set_error(
			state,
			"GTCRN NS requires 16 kHz, 16 ms frames, mono (256 samples/frame)");
		return -1;
	}

	frame_samples = state->config.frame_samples;
	buf_samples = frame_samples * (size_t)state->config.channel_count;
	state->pcm_frame = (int16_t *)malloc(buf_samples * sizeof(int16_t));
	if (!state->pcm_frame) {
		gtcrn_ns_state_set_error(state, "failed to allocate pcm buffer");
		return -1;
	}

	state->work_frame = NULL;

	model_path = state->config.model_path[0] != '\0' ? state->config.model_path : NULL;

	runtime = (struct GtcrnNsRuntime *)calloc(1, sizeof(*runtime));
	if (!runtime) {
		gtcrn_ns_state_set_error(state, "failed to allocate runtime");
		gtcrn_ns_uninit(state);
		return -1;
	}

	if (gtcrn_runtime_init(runtime, model_path) != 0) {
		gtcrn_ns_copy_ctx_error(state, runtime);
		gtcrn_runtime_destroy(runtime);
		gtcrn_ns_uninit(state);
		return -1;
	}

	state->runtime = runtime;
	return 0;
}

void gtcrn_ns_uninit(GtcrnNsState *state)
{
	if (!state) {
		return;
	}

	free(state->pcm_frame);
	state->pcm_frame = NULL;
	state->work_frame = NULL;
	if (state->runtime) {
		gtcrn_runtime_destroy(state->runtime);
		state->runtime = NULL;
	}
	memset(state, 0, sizeof(*state));
}

size_t gtcrn_ns_process(GtcrnNsState *state, size_t samples_read)
{
	struct GtcrnNsRuntime *ctx = NULL;
	float input_block[GTCRN_FRAME_SAMPLES] = {0.0f};
	float output_block[GTCRN_FRAME_SAMPLES] = {0.0f};
	size_t i = 0;

	if (!state || !state->pcm_frame) {
		return 0;
	}

	if (samples_read == 0) {
		return 0;
	}

	if (state->config.bypass) {
		return samples_read;
	}

	if (!state->runtime) {
		gtcrn_ns_state_set_error(state, "runtime is not initialized");
		return 0;
	}

	if (samples_read > state->config.frame_samples) {
		gtcrn_ns_state_set_error(state, "samples_read exceeds frame size");
		return 0;
	}

	ctx = state->runtime;
	state->last_error[0] = '\0';

	for (i = 0; i < samples_read; ++i) {
		input_block[i] = gtcrn_pcm16_to_float(state->pcm_frame[i]);
	}

	if (gtcrn_runtime_process_hop(ctx, input_block, output_block) != 0) {
		gtcrn_ns_copy_ctx_error(state, ctx);
		return 0;
	}

	for (i = 0; i < samples_read; ++i) {
		state->pcm_frame[i] = gtcrn_float_to_pcm16(output_block[i]);
	}
	for (i = samples_read; i < GTCRN_FRAME_SAMPLES; ++i) {
		state->pcm_frame[i] = 0;
	}

	return samples_read;
}

const char *gtcrn_ns_last_error(const GtcrnNsState *state)
{
	if (!state || state->last_error[0] == '\0') {
		return "no error";
	}
	return state->last_error;
}
