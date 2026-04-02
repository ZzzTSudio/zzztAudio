#include "../../include/zzztAudio_algorithm/zzztAudio_aec_process.h"

#include <cctype>
#include <math.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
#include "../../include/zzztAudio_param_load.h"
}

#include "echo_cancellation.h"

using namespace webrtc;

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

extern "C" {

static int aec_equals_ic(const char *a, const char *b) {
  unsigned char ca;
  unsigned char cb;
  if (!a || !b) {
    return 0;
  }
  while (*a && *b) {
    ca = (unsigned char)std::tolower((unsigned char)*a);
    cb = (unsigned char)std::tolower((unsigned char)*b);
    if (ca != cb) {
      return 0;
    }
    ++a;
    ++b;
  }
  return *a == '\0' && *b == '\0';
}

static int aec_parse_bool(const char *text, bool *out) {
  long value;
  char *end = NULL;
  if (!text || !out) {
    return 0;
  }
  value = strtol(text, &end, 10);
  if (end != text) {
    while (end && *end && std::isspace((unsigned char)*end)) {
      ++end;
    }
    if (end && *end == '\0') {
      *out = (value != 0);
      return 1;
    }
  }
  if (aec_equals_ic(text, "true") || aec_equals_ic(text, "on") ||
      aec_equals_ic(text, "yes")) {
    *out = true;
    return 1;
  }
  if (aec_equals_ic(text, "false") || aec_equals_ic(text, "off") ||
      aec_equals_ic(text, "no")) {
    *out = false;
    return 1;
  }
  return 0;
}

static int aec_parse_int(const char *text, int *out) {
  char *end = NULL;
  long value;
  if (!text || !out) {
    return 0;
  }
  value = strtol(text, &end, 10);
  if (end == text) {
    return 0;
  }
  while (end && *end && std::isspace((unsigned char)*end)) {
    ++end;
  }
  if (end && *end != '\0') {
    return 0;
  }
  *out = (int)value;
  return 1;
}

static int aec_basic_param_apply(const char *key, const char *value,
                                 void *user_data) {
  AECConfig *config = (AECConfig *)user_data;
  int int_value;

  if (!key || !value || !user_data) {
    return -1;
  }

  if (aec_equals_ic(key, "SampleRate")) {
    if (!aec_parse_int(value, &int_value) || int_value <= 0) {
      return -1;
    }
    config->sample_rate_hz = int_value;
    return 0;
  }

  if (aec_equals_ic(key, "Channel")) {
    return 0;
  }

  return 0;
}

static int aec_module_param_apply(const char *key, const char *value,
                                  void *user_data) {
  AECConfig *config = (AECConfig *)user_data;
  bool bool_value;
  int int_value;

  if (!key || !value || !user_data) {
    return -1;
  }

  if (aec_equals_ic(key, "aec_delay_ms")) {
    if (!aec_parse_int(value, &int_value) || int_value < 0) {
      return -1;
    }
    config->delay_ms = int_value;
    return 0;
  }

  if (aec_equals_ic(key, "aec_bypass")) {
    if (!aec_parse_bool(value, &bool_value)) {
      return -1;
    }
    config->bypass = bool_value;
    return 0;
  }

  if (aec_equals_ic(key, "aec_skew")) {
    if (!aec_parse_int(value, &int_value)) {
      return -1;
    }
    config->skew = (int32_t)int_value;
    return 0;
  }

  return 0;
}

int aec_config_load_from_file(AECConfig *config, const char *path) {
  const zzzt_audio_param_binding_t bindings[] = {
      {"Basic", aec_basic_param_apply, config},
      {"AEC", aec_module_param_apply, config},
  };

  if (!config || !path) {
    return -1;
  }

  return zzzt_audio_param_load_file(
      path, bindings, sizeof(bindings) / sizeof(bindings[0]));
}

} /* extern "C" */

struct AecImpl {
  void *handle;
  float *farend_f;
  float *nearend_f;
  float *out_f;
};

void aec_config_reset(AECConfig *config, int sample_rate_hz, int frame_ms) {
  if (!config) {
    return;
  }
  memset(config, 0, sizeof(*config));
  config->sample_rate_hz = sample_rate_hz;
  config->frame_ms = frame_ms;
  config->delay_ms = 10;
  config->skew = 0;
  config->bypass = false;
}

size_t aec_frame_sample_count(const AECConfig *config) {
  if (!config || config->sample_rate_hz <= 0 || config->frame_ms <= 0) {
    return 0;
  }
  return (size_t)((config->sample_rate_hz * config->frame_ms) / 1000);
}

static int aec_validate_config(const AECConfig *config, size_t *out_samples) {
  size_t n;
  if (!config) {
    return -1;
  }
  if (config->sample_rate_hz != 8000 && config->sample_rate_hz != 16000) {
    return -1;
  }
  if (config->frame_ms != 10) {
    return -1;
  }
  n = aec_frame_sample_count(config);
  if (n != 80 && n != 160) {
    return -1;
  }
  if (out_samples) {
    *out_samples = n;
  }
  return 0;
}

int aec_init(AECState *state, const AECConfig *config) {
  size_t n = 0;
  AecImpl *impl = NULL;

  if (!state || !config) {
    return -1;
  }
  if (aec_validate_config(config, &n) != 0) {
    return -1;
  }

  memset(state, 0, sizeof(*state));
  state->config = *config;
  state->frame_samples = n;

  impl = (AecImpl *)calloc(1, sizeof(AecImpl));
  if (!impl) {
    return -1;
  }

  if (config->bypass) {
    state->impl = impl;
    return 0;
  }

  impl->farend_f = (float *)malloc(sizeof(float) * n);
  impl->nearend_f = (float *)malloc(sizeof(float) * n);
  impl->out_f = (float *)malloc(sizeof(float) * n);
  if (!impl->farend_f || !impl->nearend_f || !impl->out_f) {
    free(impl->farend_f);
    free(impl->nearend_f);
    free(impl->out_f);
    free(impl);
    return -1;
  }

  impl->handle = WebRtcAec_Create();
  if (!impl->handle) {
    free(impl->farend_f);
    free(impl->nearend_f);
    free(impl->out_f);
    free(impl);
    return -1;
  }

  if (WebRtcAec_Init(impl->handle, config->sample_rate_hz,
                     config->sample_rate_hz) != 0) {
    WebRtcAec_Free(impl->handle);
    free(impl->farend_f);
    free(impl->nearend_f);
    free(impl->out_f);
    free(impl);
    return -1;
  }

  state->impl = impl;
  return 0;
}

void aec_uninit(AECState *state) {
  AecImpl *impl;

  if (!state) {
    return;
  }
  impl = (AecImpl *)state->impl;
  state->impl = NULL;
  if (!impl) {
    return;
  }
  if (impl->handle) {
    WebRtcAec_Free(impl->handle);
  }
  free(impl->farend_f);
  free(impl->nearend_f);
  free(impl->out_f);
  free(impl);
}

int aec_process_frame(AECState *state,
                      const int16_t *farend_s16,
                      const int16_t *nearend_s16,
                      int16_t *out_s16,
                      size_t samples) {
  AecImpl *impl;
  size_t i;

  if (!state || !farend_s16 || !nearend_s16 || !out_s16) {
    return -1;
  }
  if (samples != state->frame_samples) {
    return -1;
  }
  impl = (AecImpl *)state->impl;
  if (!impl) {
    return -1;
  }

  if (state->config.bypass) {
    memcpy(out_s16, nearend_s16, samples * sizeof(int16_t));
    return 0;
  }

  if (!impl->handle) {
    return -1;
  }

  for (i = 0; i < samples; ++i) {
    impl->farend_f[i] = (float)farend_s16[i];
    impl->nearend_f[i] = (float)nearend_s16[i];
  }

  if (WebRtcAec_BufferFarend(impl->handle, impl->farend_f, samples) != 0) {
    return -1;
  }

  {
    float *const pf_mic = impl->nearend_f;
    const float *const *pp_mic = &pf_mic;
    float *const pf_out = impl->out_f;
    float *const *pp_out = &pf_out;
    int32_t st = WebRtcAec_Process(impl->handle, pp_mic, 1, pp_out, samples,
                                   (int16_t)state->config.delay_ms,
                                   state->config.skew);
    if (st != 0 && st != AEC_BAD_PARAMETER_WARNING) {
      return -1;
    }
  }

  for (i = 0; i < samples; ++i) {
    out_s16[i] = (int16_t)impl->out_f[i];
  }
  return 0;
}

int aec_run_synthetic_self_test(void) {
  const int samplerate = 16000;
  const int frame_ms = 10;
  AECConfig cfg;
  AECState st;
  size_t framesamples;
  int f;
  int sample_idx = 0;
  const double freq = 440.0;

  aec_config_reset(&cfg, samplerate, frame_ms);
  cfg.delay_ms = 10;
  if (aec_init(&st, &cfg) != 0) {
    return -1;
  }

  framesamples = st.frame_samples;
  {
    int16_t *ref = (int16_t *)malloc(sizeof(int16_t) * framesamples);
    int16_t *mic = (int16_t *)malloc(sizeof(int16_t) * framesamples);
    int16_t *out = (int16_t *)malloc(sizeof(int16_t) * framesamples);
    if (!ref || !mic || !out) {
      free(ref);
      free(mic);
      free(out);
      aec_uninit(&st);
      return -1;
    }

    for (f = 0; f < 50; ++f) {
      size_t i;
      for (i = 0; i < framesamples; ++i, ++sample_idx) {
        double t = (double)sample_idx / (double)samplerate;
        int32_t rv = (int32_t)(6000.0 * sin(2.0 * M_PI * freq * t));
        int32_t mv =
            (int32_t)(1500.0 * sin(2.0 * M_PI * freq * t) + 0.35 * (double)rv);
        ref[i] = (int16_t)rv;
        mic[i] = (int16_t)mv;
      }
      if (aec_process_frame(&st, ref, mic, out, framesamples) != 0) {
        free(ref);
        free(mic);
        free(out);
        aec_uninit(&st);
        return -1;
      }
    }
    free(ref);
    free(mic);
    free(out);
  }

  aec_uninit(&st);
  return 0;
}
