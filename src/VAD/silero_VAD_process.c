#include "../../include/zzztAudio_algorithm/silero_VAD_process.h"
#include "../../include/zzztAudio_algorithm/onnxruntime_c_api.h"
#include "../../include/zzztAudio_param_load.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VAD_DEFAULT_SAMPLE_RATE 16000
#define VAD_DEFAULT_FRAME_MS 10
#define VAD_DEFAULT_THRESHOLD 0.5f
#define VAD_DEFAULT_WINDOW_MS 32
#define VAD_DEFAULT_MIN_SILENCE_MS 100
#define VAD_DEFAULT_MIN_SPEECH_MS 250
#define VAD_DEFAULT_SPEECH_PAD_MS 30
#define VAD_DEFAULT_MODEL_PATH "silero-vad-master/silero-vad-master/src/silero_vad/data/silero_vad_op18_ifless.onnx"
#define VAD_STATE_FLOATS 256

typedef struct {
	float *history;
	size_t history_size;
	size_t history_pos;
	size_t history_filled;
	float *context;
	float *window_input;
	float state[VAD_STATE_FLOATS];
	int64_t sr[1];
	float last_probability;
	bool speech_active;
	size_t silence_samples;
	size_t speech_pad_remaining;
} VADChannelRuntime;

struct VADRuntime {
	const OrtApi *api;
	OrtEnv *env;
	OrtSessionOptions *session_options;
	OrtSession *session;
	OrtMemoryInfo *memory_info;
	size_t channel_count;
	size_t context_samples;
	size_t window_samples;
	size_t input_samples;
	VADChannelRuntime *channels;
};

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

	if (equals_ignore_case(text, "true") || equals_ignore_case(text, "on") || equals_ignore_case(text, "yes")) {
		*out = true;
		return 1;
	}

	if (equals_ignore_case(text, "false") || equals_ignore_case(text, "off") || equals_ignore_case(text, "no")) {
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

static void vad_config_apply_derived(VADConfig *config)
{
	if (!config) {
		return;
	}

	if (config->sample_rate <= 0) {
		config->sample_rate = VAD_DEFAULT_SAMPLE_RATE;
	}
	if (config->frame_ms <= 0) {
		config->frame_ms = VAD_DEFAULT_FRAME_MS;
	}
	if (config->window_ms <= 0) {
		config->window_ms = VAD_DEFAULT_WINDOW_MS;
	}
	if (config->channel_count <= 0) {
		config->channel_count = 1;
	}
	if (config->threshold <= 0.0f) {
		config->threshold = VAD_DEFAULT_THRESHOLD;
	}
	config->threshold = clamp_float(config->threshold, 0.01f, 0.99f);
	config->frame_samples = (size_t)((config->sample_rate * config->frame_ms) / 1000);
	config->window_samples = (size_t)((config->sample_rate * config->window_ms) / 1000);
}

void vad_config_reset(VADConfig *config, int sample_rate, int frame_ms)
{
	if (!config) {
		return;
	}

	memset(config, 0, sizeof(*config));
	config->sample_rate = sample_rate;
	config->frame_ms = frame_ms;
	config->channel_count = 1;
	config->bypass = false;
	config->mute_non_speech = true;
	config->window_ms = VAD_DEFAULT_WINDOW_MS;
	config->threshold = VAD_DEFAULT_THRESHOLD;
	config->min_silence_ms = VAD_DEFAULT_MIN_SILENCE_MS;
	config->min_speech_ms = VAD_DEFAULT_MIN_SPEECH_MS;
	config->speech_pad_ms = VAD_DEFAULT_SPEECH_PAD_MS;
	strncpy(config->model_path, VAD_DEFAULT_MODEL_PATH, sizeof(config->model_path) - 1);
	config->model_path[sizeof(config->model_path) - 1] = '\0';
	vad_config_apply_derived(config);
}

static int vad_basic_param_apply(const char *key, const char *value, void *user_data)
{
	VADConfig *config = (VADConfig *)user_data;
	int int_value;

	if (!config || !key || !value) {
		return -1;
	}

	if (equals_ignore_case(key, "SampleRate")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->sample_rate = int_value;
		vad_config_apply_derived(config);
		return 0;
	}

	if (equals_ignore_case(key, "FrameMs")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->frame_ms = int_value;
		vad_config_apply_derived(config);
		return 0;
	}

	if (equals_ignore_case(key, "Channel")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->channel_count = int_value;
		vad_config_apply_derived(config);
		return 0;
	}

	return 0;
}

static int vad_section_param_apply(const char *key, const char *value, void *user_data)
{
	VADConfig *config = (VADConfig *)user_data;
	int int_value;
	bool bool_value;
	float float_value;

	if (!config || !key || !value) {
		return -1;
	}

	if (equals_ignore_case(key, "vad_enable")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
				return 0;
	}

	if (equals_ignore_case(key, "vad_bypass")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->bypass = bool_value;
		return 0;
	}

	if (equals_ignore_case(key, "vad_mute_non_speech")) {
		if (!parse_bool_text(value, &bool_value)) {
			return -1;
		}
		config->mute_non_speech = bool_value;
		return 0;
	}

	if (equals_ignore_case(key, "vad_threshold")) {
		if (!parse_int_text(value, &int_value) && sscanf(value, "%f", &float_value) != 1) {
			return -1;
		}
		if (parse_int_text(value, &int_value)) {
			config->threshold = (float)int_value;
		} else {
			config->threshold = float_value;
		}
		vad_config_apply_derived(config);
		return 0;
	}

	if (equals_ignore_case(key, "vad_window_ms")) {
		if (!parse_int_text(value, &int_value) || int_value <= 0) {
			return -1;
		}
		config->window_ms = int_value;
		vad_config_apply_derived(config);
		return 0;
	}

	if (equals_ignore_case(key, "vad_min_silence_ms")) {
		if (!parse_int_text(value, &int_value) || int_value < 0) {
			return -1;
		}
		config->min_silence_ms = int_value;
		return 0;
	}

	if (equals_ignore_case(key, "vad_min_speech_ms")) {
		if (!parse_int_text(value, &int_value) || int_value < 0) {
			return -1;
		}
		config->min_speech_ms = int_value;
		return 0;
	}

	if (equals_ignore_case(key, "vad_speech_pad_ms")) {
		if (!parse_int_text(value, &int_value) || int_value < 0) {
			return -1;
		}
		config->speech_pad_ms = int_value;
		return 0;
	}

	if (equals_ignore_case(key, "vad_model_path")) {
		strncpy(config->model_path, value, sizeof(config->model_path) - 1);
		config->model_path[sizeof(config->model_path) - 1] = '\0';
		return 0;
	}

	return 0;
}

int vad_config_load_from_file(VADConfig *config, const char *path)
{
	const zzzt_audio_param_binding_t bindings[] = {
		{"Basic", vad_basic_param_apply, config},
		{"VAD", vad_section_param_apply, config},
	};

	if (!config || !path) {
		return -1;
	}

	return zzzt_audio_param_load_file(path, bindings, sizeof(bindings) / sizeof(bindings[0]));
}

static int ort_check(const OrtApi *api, OrtStatus *status, const char *step)
{
	if (status) {
		const char *message = api->GetErrorMessage(status);
		fprintf(stderr, "VAD ONNX Runtime error in %s: %s\n", step, message ? message : "unknown");
		api->ReleaseStatus(status);
		return -1;
	}

	return 0;
}

static int file_exists(const char *path)
{
	FILE *fp;

	if (!path || *path == '\0') {
		return 0;
	}

	fp = fopen(path, "rb");
	if (!fp) {
		return 0;
	}

	fclose(fp);
	return 1;
}

static void copy_model_path_with_fallback(const char *preferred, char *resolved, size_t resolved_size)
{
	const char *candidates[4];
	size_t i;

	if (!resolved || resolved_size == 0) {
		return;
	}

	resolved[0] = '\0';
	if (!preferred || *preferred == '\0') {
		return;
	}

	candidates[0] = preferred;
	candidates[1] = (strncmp(preferred, "../", 3) == 0) ? preferred + 3 : NULL;
	candidates[2] = (strncmp(preferred, "./", 2) == 0) ? preferred + 2 : NULL;
	candidates[3] = NULL;

	for (i = 0; i < 3; ++i) {
		if (candidates[i] && file_exists(candidates[i])) {
			strncpy(resolved, candidates[i], resolved_size - 1);
			resolved[resolved_size - 1] = '\0';
			return;
		}
	}

	snprintf(resolved, resolved_size, "silero-vad-master/silero-vad-master/src/silero_vad/data/silero_vad_op18_ifless.onnx");
	if (file_exists(resolved)) {
		return;
	}

	strncpy(resolved, preferred, resolved_size - 1);
	resolved[resolved_size - 1] = '\0';
}

static int vad_channel_runtime_init(VADChannelRuntime *channel, const VADRuntime *runtime)
{
	if (!channel || !runtime) {
		return -1;
	}

	memset(channel, 0, sizeof(*channel));
	channel->history_size = runtime->window_samples;
	channel->history = (float *)calloc(channel->history_size, sizeof(float));
	channel->context = (float *)calloc(runtime->context_samples, sizeof(float));
	channel->window_input = (float *)calloc(runtime->input_samples, sizeof(float));
	if (!channel->history || !channel->context || !channel->window_input) {
		free(channel->history);
		free(channel->context);
		free(channel->window_input);
		memset(channel, 0, sizeof(*channel));
		return -1;
	}

	channel->sr[0] = (int64_t)runtime->channel_count; /* placeholder, overwritten by runtime setup */
	return 0;
}

static void vad_channel_runtime_free(const VADRuntime *runtime, VADChannelRuntime *channel)
{
	(void)runtime;
	if (!channel) {
		return;
	}

	free(channel->history);
	free(channel->context);
	free(channel->window_input);
	memset(channel, 0, sizeof(*channel));
}

static int vad_runtime_create(VADState *state, const VADConfig *config)
{
	OrtStatus *status;
	OrtEnv *env = NULL;
	OrtSessionOptions *session_options = NULL;
	OrtSession *session = NULL;
	OrtMemoryInfo *memory_info = NULL;
	VADRuntime *runtime;
	size_t ch;

	runtime = (VADRuntime *)calloc(1, sizeof(*runtime));
	if (!runtime) {
		return -1;
	}

	runtime->api = OrtGetApiBase()->GetApi(ORT_API_VERSION);
	if (!runtime->api) {
		free(runtime);
		return -1;
	}

	status = runtime->api->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "vad", &env);
	if (ort_check(runtime->api, status, "CreateEnv") != 0) {
		free(runtime);
		return -1;
	}

	status = runtime->api->CreateSessionOptions(&session_options);
	if (ort_check(runtime->api, status, "CreateSessionOptions") != 0) {
		runtime->api->ReleaseEnv(env);
		free(runtime);
		return -1;
	}

	status = runtime->api->SetSessionGraphOptimizationLevel(session_options, ORT_ENABLE_ALL);
	if (ort_check(runtime->api, status, "SetSessionGraphOptimizationLevel") != 0) {
		runtime->api->ReleaseSessionOptions(session_options);
		runtime->api->ReleaseEnv(env);
		free(runtime);
		return -1;
	}

	status = runtime->api->SetIntraOpNumThreads(session_options, 1);
	if (ort_check(runtime->api, status, "SetIntraOpNumThreads") != 0) {
		runtime->api->ReleaseSessionOptions(session_options);
		runtime->api->ReleaseEnv(env);
		free(runtime);
		return -1;
	}

	status = runtime->api->SetInterOpNumThreads(session_options, 1);
	if (ort_check(runtime->api, status, "SetInterOpNumThreads") != 0) {
		runtime->api->ReleaseSessionOptions(session_options);
		runtime->api->ReleaseEnv(env);
		free(runtime);
		return -1;
	}

	{
		char resolved_model_path[256];

		copy_model_path_with_fallback(config->model_path, resolved_model_path, sizeof(resolved_model_path));
		status = runtime->api->CreateSession(env, resolved_model_path, session_options, &session);
	}
	if (ort_check(runtime->api, status, "CreateSession") != 0) {
		runtime->api->ReleaseSessionOptions(session_options);
		runtime->api->ReleaseEnv(env);
		free(runtime);
		return -1;
	}

	status = runtime->api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memory_info);
	if (ort_check(runtime->api, status, "CreateCpuMemoryInfo") != 0) {
		runtime->api->ReleaseSession(session);
		runtime->api->ReleaseSessionOptions(session_options);
		runtime->api->ReleaseEnv(env);
		free(runtime);
		return -1;
	}

	runtime->env = env;
	runtime->session_options = session_options;
	runtime->session = session;
	runtime->memory_info = memory_info;
	runtime->channel_count = (size_t)config->channel_count;
	runtime->context_samples = (config->sample_rate == 16000) ? 64U : 32U;
	runtime->window_samples = (config->sample_rate == 16000) ? 512U : 256U;
	runtime->input_samples = runtime->context_samples + runtime->window_samples;
	runtime->channels = (VADChannelRuntime *)calloc(runtime->channel_count, sizeof(VADChannelRuntime));
	if (!runtime->channels) {
		runtime->api->ReleaseMemoryInfo(runtime->memory_info);
		runtime->api->ReleaseSession(runtime->session);
		runtime->api->ReleaseSessionOptions(runtime->session_options);
		runtime->api->ReleaseEnv(runtime->env);
		free(runtime);
		return -1;
	}

	for (ch = 0; ch < runtime->channel_count; ++ch) {
		if (vad_channel_runtime_init(&runtime->channels[ch], runtime) != 0) {
			size_t i;
			for (i = 0; i < ch; ++i) {
				vad_channel_runtime_free(runtime, &runtime->channels[i]);
			}
			free(runtime->channels);
			runtime->api->ReleaseMemoryInfo(runtime->memory_info);
			runtime->api->ReleaseSession(runtime->session);
			runtime->api->ReleaseSessionOptions(runtime->session_options);
			runtime->api->ReleaseEnv(runtime->env);
			free(runtime);
			return -1;
		}
		runtime->channels[ch].sr[0] = (int64_t)config->sample_rate;
	}

	state->runtime = runtime;
	return 0;
}

static void vad_runtime_free(VADRuntime *runtime)
{
	size_t ch;

	if (!runtime) {
		return;
	}

	if (runtime->channels) {
		for (ch = 0; ch < runtime->channel_count; ++ch) {
			vad_channel_runtime_free(runtime, &runtime->channels[ch]);
		}
		free(runtime->channels);
	}

	if (runtime->memory_info) {
		runtime->api->ReleaseMemoryInfo(runtime->memory_info);
	}
	if (runtime->session) {
		runtime->api->ReleaseSession(runtime->session);
	}
	if (runtime->session_options) {
		runtime->api->ReleaseSessionOptions(runtime->session_options);
	}
	if (runtime->env) {
		runtime->api->ReleaseEnv(runtime->env);
	}

	free(runtime);
}

int vad_init(VADState *state, const VADConfig *config)
{
	if (!state || !config) {
		return -1;
	}

	memset(state, 0, sizeof(*state));
	state->config = *config;
	vad_config_apply_derived(&state->config);

	if (state->config.sample_rate != 8000 && state->config.sample_rate != 16000) {
		fprintf(stderr, "VAD only supports 8kHz or 16kHz input.\n");
		return -1;
	}

	if (vad_runtime_create(state, &state->config) != 0) {
		vad_uninit(state);
		return -1;
	}

	return 0;
}

static int vad_run_model(VADState *state, VADChannelRuntime *channel, float *speech_probability)
{
	const OrtApi *api;
	OrtStatus *status;
	OrtValue *input_tensor = NULL;
	OrtValue *state_tensor = NULL;
	OrtValue *sr_tensor = NULL;
	OrtValue *outputs[2] = { NULL, NULL };
	const OrtValue *inputs[3];
	const char *input_names[] = { "input", "state", "sr" };
	const char *output_names[] = { "output", "stateN" };
	int64_t input_shape[2];
	int64_t state_shape[3] = { 2, 1, 128 };
	int64_t sr_shape[1] = { 1 };
	void *prob_data = NULL;
	void *state_data = NULL;
	size_t valid_count;
	size_t pad_count;

	api = state->runtime->api;
	memset(channel->window_input, 0, state->runtime->input_samples * sizeof(float));

	if (channel->history_filled < state->runtime->window_samples) {
		pad_count = state->runtime->window_samples - channel->history_filled;
		valid_count = channel->history_filled;
	} else {
		pad_count = 0;
		valid_count = state->runtime->window_samples;
	}

	memcpy(channel->window_input, channel->context, state->runtime->context_samples * sizeof(float));

	if (valid_count > 0) {
		size_t i;
		size_t start = (channel->history_pos + state->runtime->window_samples - valid_count) % state->runtime->window_samples;
		for (i = 0; i < valid_count; ++i) {
			size_t idx = (start + i) % state->runtime->window_samples;
			channel->window_input[state->runtime->context_samples + pad_count + i] = channel->history[idx];
		}
	}

	input_shape[0] = 1;
	input_shape[1] = (int64_t)state->runtime->input_samples;
	status = api->CreateTensorWithDataAsOrtValue(state->runtime->memory_info,
			channel->window_input,
			state->runtime->input_samples * sizeof(float),
			input_shape,
			2,
			ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,
			&input_tensor);
	if (ort_check(api, status, "CreateTensorWithDataAsOrtValue(input)") != 0) {
		return -1;
	}

	status = api->CreateTensorWithDataAsOrtValue(state->runtime->memory_info,
			channel->state,
			sizeof(channel->state),
			state_shape,
			3,
			ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,
			&state_tensor);
	if (ort_check(api, status, "CreateTensorWithDataAsOrtValue(state)") != 0) {
		api->ReleaseValue(input_tensor);
		return -1;
	}

	status = api->CreateTensorWithDataAsOrtValue(state->runtime->memory_info,
			channel->sr,
			sizeof(channel->sr),
			sr_shape,
			1,
			ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64,
			&sr_tensor);
	if (ort_check(api, status, "CreateTensorWithDataAsOrtValue(sr)") != 0) {
		api->ReleaseValue(input_tensor);
		api->ReleaseValue(state_tensor);
		return -1;
	}

	inputs[0] = input_tensor;
	inputs[1] = state_tensor;
	inputs[2] = sr_tensor;
	status = api->Run(state->runtime->session,
			NULL,
			input_names,
			inputs,
			3,
			output_names,
			2,
			outputs);
	if (ort_check(api, status, "Run") != 0) {
		api->ReleaseValue(input_tensor);
		api->ReleaseValue(state_tensor);
		api->ReleaseValue(sr_tensor);
		return -1;
	}

	status = api->GetTensorMutableData(outputs[0], &prob_data);
	if (ort_check(api, status, "GetTensorMutableData(output)") != 0) {
		api->ReleaseValue(input_tensor);
		api->ReleaseValue(state_tensor);
		api->ReleaseValue(sr_tensor);
		api->ReleaseValue(outputs[0]);
		api->ReleaseValue(outputs[1]);
		return -1;
	}

	status = api->GetTensorMutableData(outputs[1], &state_data);
	if (ort_check(api, status, "GetTensorMutableData(stateN)") != 0) {
		api->ReleaseValue(input_tensor);
		api->ReleaseValue(state_tensor);
		api->ReleaseValue(sr_tensor);
		api->ReleaseValue(outputs[0]);
		api->ReleaseValue(outputs[1]);
		return -1;
	}

	*speech_probability = *((float *)prob_data);
	memcpy(channel->state, state_data, sizeof(channel->state));

	api->ReleaseValue(input_tensor);
	api->ReleaseValue(state_tensor);
	api->ReleaseValue(sr_tensor);
	api->ReleaseValue(outputs[0]);
	api->ReleaseValue(outputs[1]);

	return 0;
}

static void vad_update_context(VADChannelRuntime *channel, const VADRuntime *runtime)
{
	size_t copy_count;

	if (!channel || !runtime) {
		return;
	}

	copy_count = runtime->context_samples;
	if (runtime->window_samples < copy_count) {
		copy_count = runtime->window_samples;
	}
	if (copy_count == 0) {
		return;
	}

	if (runtime->window_samples >= copy_count) {
		memcpy(channel->context,
				channel->window_input + runtime->context_samples + runtime->window_samples - copy_count,
				copy_count * sizeof(float));
	}
}

static void vad_apply_hysteresis(VADConfig *config, VADChannelRuntime *channel, float speech_probability, size_t frame_samples)
{
	float neg_threshold = config->threshold - 0.15f;
	if (neg_threshold < 0.01f) {
		neg_threshold = 0.01f;
	}

	channel->last_probability = speech_probability;
	if (speech_probability >= config->threshold) {
		channel->speech_active = true;
		channel->silence_samples = 0;
		channel->speech_pad_remaining = (size_t)((config->speech_pad_ms > 0) ? (config->sample_rate * config->speech_pad_ms / 1000) : 0);
		return;
	}

	if (channel->speech_pad_remaining > 0) {
		if (frame_samples >= channel->speech_pad_remaining) {
			channel->speech_pad_remaining = 0;
		} else {
			channel->speech_pad_remaining -= frame_samples;
		}
		channel->speech_active = true;
		return;
	}

	if (speech_probability < neg_threshold) {
		channel->silence_samples += frame_samples;
		if (channel->silence_samples >= (size_t)((config->sample_rate * config->min_silence_ms) / 1000)) {
			channel->speech_active = false;
		}
	}
}

int vad_process_frame(VADState *state, int16_t *buffer, size_t frame_samples, size_t channels)
{
	size_t ch;

	if (!state || !state->runtime || !buffer || frame_samples == 0 || channels == 0) {
		return -1;
	}

	if (frame_samples != state->config.frame_samples || channels != (size_t)state->config.channel_count) {
		return -1;
	}

	if (state->config.bypass) {
		return 0;
	}

	for (ch = 0; ch < channels; ++ch) {
		VADChannelRuntime *channel = &state->runtime->channels[ch];
		size_t i;
		float speech_probability = 0.0f;

		for (i = 0; i < frame_samples; ++i) {
			float sample = (float)buffer[i * channels + ch] / 32768.0f;
			channel->history[channel->history_pos] = sample;
			channel->history_pos = (channel->history_pos + 1) % channel->history_size;
			if (channel->history_filled < channel->history_size) {
				++channel->history_filled;
			}
		}

		if (vad_run_model(state, channel, &speech_probability) != 0) {
			return -1;
		}

		vad_update_context(channel, state->runtime);
		vad_apply_hysteresis(&state->config, channel, speech_probability, frame_samples);

		if (state->config.mute_non_speech && !channel->speech_active) {
			for (i = 0; i < frame_samples; ++i) {
				buffer[i * channels + ch] = 0;
			}
		}
	}

	return 0;
}

void vad_uninit(VADState *state)
{
	if (!state) {
		return;
	}

	vad_runtime_free(state->runtime);
	state->runtime = NULL;
}
