#include "../../include/zzztAudio_algorithm/zzztAudio_aec3_process.h"

#include <cctype>
#include <memory>

#include "api/echo_canceller3_config.h"
#include "api/echo_canceller3_factory.h"
#include "audio_processing/audio_buffer.h"
#include "audio_processing/audio_frame.h"
#include "audio_processing/high_pass_filter.h"
#include "audio_processing/include/audio_processing.h"

extern "C" {
#include "../../include/zzztAudio_param_load.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
}

using namespace webrtc;

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

extern "C" {

static int aec3_equals_ic(const char *a, const char *b) {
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

static int aec3_parse_bool(const char *text, bool *out) {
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
  if (aec3_equals_ic(text, "true") || aec3_equals_ic(text, "on") ||
      aec3_equals_ic(text, "yes")) {
    *out = true;
    return 1;
  }
  if (aec3_equals_ic(text, "false") || aec3_equals_ic(text, "off") ||
      aec3_equals_ic(text, "no")) {
    *out = false;
    return 1;
  }
  return 0;
}

static int aec3_parse_int(const char *text, int *out) {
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

static int aec3_basic_param_apply(const char *key, const char *value,
                                  void *user_data) {
  AEC3Config *config = (AEC3Config *)user_data;
  int int_value;

  if (!key || !value || !user_data) {
    return -1;
  }

  if (aec3_equals_ic(key, "SampleRate")) {
    if (!aec3_parse_int(value, &int_value) || int_value <= 0) {
      return -1;
    }
    config->sample_rate_hz = int_value;
    return 0;
  }

  if (aec3_equals_ic(key, "Channel")) {
    return 0;
  }

  return 0;
}

static int aec3_module_param_apply(const char *key, const char *value,
                                   void *user_data) {
  AEC3Config *config = (AEC3Config *)user_data;
  bool bool_value;
  int int_value;

  if (!key || !value || !user_data) {
    return -1;
  }

  if (aec3_equals_ic(key, "aec3_delay_ms")) {
    if (!aec3_parse_int(value, &int_value) || int_value < 0) {
      return -1;
    }
    config->delay_ms = int_value;
    return 0;
  }

  if (aec3_equals_ic(key, "aec3_buffer_delay_ms")) {
    if (!aec3_parse_int(value, &int_value) || int_value < 0) {
      return -1;
    }
    config->buffer_delay_ms = int_value;
    return 0;
  }

  if (aec3_equals_ic(key, "aec3_bypass")) {
    if (!aec3_parse_bool(value, &bool_value)) {
      return -1;
    }
    config->bypass = bool_value;
    return 0;
  }

  return 0;
}

int aec3_config_load_from_file(AEC3Config *config, const char *path) {
  const zzzt_audio_param_binding_t bindings[] = {
      {"Basic", aec3_basic_param_apply, config},
      {"AEC3", aec3_module_param_apply, config},
  };

  if (!config || !path) {
    return -1;
  }

  return zzzt_audio_param_load_file(
      path, bindings, sizeof(bindings) / sizeof(bindings[0]));
}

} /* extern "C" */

struct Aec3Impl {
  std::unique_ptr<EchoControl> echo;
  std::unique_ptr<HighPassFilter> hp;
  std::unique_ptr<AudioBuffer> ref_buf;
  std::unique_ptr<AudioBuffer> cap_buf;
  AudioFrame ref_frame;
  AudioFrame cap_frame;
};

extern "C" {

void aec3_config_reset(AEC3Config *config, int sample_rate_hz, int frame_ms) {
  if (!config) {
    return;
  }
  memset(config, 0, sizeof(*config));
  config->sample_rate_hz = sample_rate_hz;
  config->frame_ms = frame_ms;
  config->delay_ms = 10;
  config->buffer_delay_ms = 0;
  config->bypass = false;
}

size_t aec3_frame_sample_count(const AEC3Config *config) {
  if (!config || config->sample_rate_hz <= 0 || config->frame_ms <= 0) {
    return 0;
  }
  return (size_t)((config->sample_rate_hz * config->frame_ms) / 1000);
}

static int aec3_validate_config(const AEC3Config *config, size_t *out_samples) {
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
  n = aec3_frame_sample_count(config);
  if (n != 80 && n != 160) {
    return -1;
  }
  if (out_samples) {
    *out_samples = n;
  }
  return 0;
}

int aec3_init(AEC3State *state, const AEC3Config *config) {
  size_t n = 0;

  if (!state || !config) {
    return -1;
  }
  if (aec3_validate_config(config, &n) != 0) {
    return -1;
  }

  memset(state, 0, sizeof(*state));
  state->config = *config;
  state->frame_samples = n;

  Aec3Impl *impl = new (std::nothrow) Aec3Impl();
  if (!impl) {
    return -1;
  }

  if (config->bypass) {
    state->impl = impl;
    return 0;
  }

  EchoCanceller3Config ec3_cfg;
  ec3_cfg.filter.export_linear_aec_output = false;
  EchoCanceller3Factory factory(ec3_cfg);
  impl->echo = factory.Create(config->sample_rate_hz, 1, 1);
  if (!impl->echo) {
    delete impl;
    return -1;
  }

  impl->hp = std::make_unique<HighPassFilter>(config->sample_rate_hz, 1);

  StreamConfig stream_cfg(config->sample_rate_hz, 1, false);
  impl->ref_buf = std::make_unique<AudioBuffer>(
      stream_cfg.sample_rate_hz(), stream_cfg.num_channels(),
      stream_cfg.sample_rate_hz(), stream_cfg.num_channels(),
      stream_cfg.sample_rate_hz(), stream_cfg.num_channels());
  impl->cap_buf = std::make_unique<AudioBuffer>(
      stream_cfg.sample_rate_hz(), stream_cfg.num_channels(),
      stream_cfg.sample_rate_hz(), stream_cfg.num_channels(),
      stream_cfg.sample_rate_hz(), stream_cfg.num_channels());

  state->impl = impl;
  return 0;
}

void aec3_uninit(AEC3State *state) {
  Aec3Impl *impl;

  if (!state) {
    return;
  }
  impl = (Aec3Impl *)state->impl;
  state->impl = NULL;
  delete impl;
}

int aec3_process_frame(AEC3State *state,
                       const int16_t *farend_s16,
                       const int16_t *nearend_s16,
                       int16_t *out_s16,
                       size_t samples) {
  Aec3Impl *impl;

  if (!state || !farend_s16 || !nearend_s16 || !out_s16) {
    return -1;
  }
  if (samples != state->frame_samples) {
    return -1;
  }
  impl = (Aec3Impl *)state->impl;
  if (!impl) {
    return -1;
  }

  if (state->config.bypass) {
    memcpy(out_s16, nearend_s16, samples * sizeof(int16_t));
    return 0;
  }

  if (!impl->echo || !impl->hp || !impl->ref_buf || !impl->cap_buf) {
    return -1;
  }

  impl->ref_frame.UpdateFrame(
      0, farend_s16, samples, state->config.sample_rate_hz,
      AudioFrame::kNormalSpeech, AudioFrame::kVadActive, 1);
  impl->cap_frame.UpdateFrame(
      0, nearend_s16, samples, state->config.sample_rate_hz,
      AudioFrame::kNormalSpeech, AudioFrame::kVadActive, 1);

  impl->ref_buf->CopyFrom(&impl->ref_frame);
  impl->cap_buf->CopyFrom(&impl->cap_frame);

  impl->ref_buf->SplitIntoFrequencyBands();
  impl->echo->AnalyzeRender(impl->ref_buf.get());
  impl->ref_buf->MergeFrequencyBands();

  impl->echo->AnalyzeCapture(impl->cap_buf.get());
  impl->cap_buf->SplitIntoFrequencyBands();
  impl->hp->Process(impl->cap_buf.get(), true);
  impl->echo->SetAudioBufferDelay(state->config.buffer_delay_ms);
  impl->echo->ProcessCapture(impl->cap_buf.get(), false);
  impl->cap_buf->MergeFrequencyBands();

  impl->cap_buf->CopyTo(&impl->cap_frame);
  memcpy(out_s16, impl->cap_frame.data(),
         samples * sizeof(int16_t));
  return 0;
}

int aec3_run_synthetic_self_test(void) {
  const int samplerate = 16000;
  const int frame_ms = 10;
  AEC3Config cfg;
  AEC3State st;
  size_t framesamples;
  int f;
  int sample_idx = 0;
  const double freq = 440.0;

  aec3_config_reset(&cfg, samplerate, frame_ms);
  cfg.delay_ms = 10;
  if (aec3_init(&st, &cfg) != 0) {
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
      aec3_uninit(&st);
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
      if (aec3_process_frame(&st, ref, mic, out, framesamples) != 0) {
        free(ref);
        free(mic);
        free(out);
        aec3_uninit(&st);
        return -1;
      }
    }
    free(ref);
    free(mic);
    free(out);
  }

  aec3_uninit(&st);
  return 0;
}

} /* extern "C" */
