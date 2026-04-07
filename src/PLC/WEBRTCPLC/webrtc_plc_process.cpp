#include "../../../include/zzztAudio_algorithm/webrtc_plc_process.h"

#include <memory>
#include <vector>

#include "base/audio_frame.h"
#include "neteq/audio_multi_vector.h"
#include "neteq/background_noise.h"
#include "neteq/expand.h"
#include "neteq/merge.h"
#include "neteq/random_vector.h"
#include "neteq/sync_buffer.h"

extern "C" {
#include "../../../include/zzztAudio_param_load.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
}

using namespace webrtc;

namespace {

constexpr int kModeNormal = 0;
constexpr int kModeExpand = 1;

constexpr size_t kSyncBufferMs = 720;

struct WebrtcPlcImpl {
  int sample_rate_hz = 0;
  int last_mode = kModeNormal;
  std::vector<int16_t> frame_copy;
  std::unique_ptr<AudioMultiVector> algorithm_buffer;
  std::unique_ptr<SyncBuffer> sync_buffer;
  std::unique_ptr<BackgroundNoise> background_noise;
  RandomVector random_vector;
  std::unique_ptr<ExpandFactory> expand_factory;
  std::unique_ptr<Expand> expand;
  std::unique_ptr<Merge> merge;
};

static int equals_ic(const char *a, const char *b) {
  unsigned char ca, cb;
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

static int parse_bool(const char *text, bool *out) {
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
  if (equals_ic(text, "true") || equals_ic(text, "on") ||
      equals_ic(text, "yes")) {
    *out = true;
    return 1;
  }
  if (equals_ic(text, "false") || equals_ic(text, "off") ||
      equals_ic(text, "no")) {
    *out = false;
    return 1;
  }
  return 0;
}

static int parse_int(const char *text, int *out) {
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

static int basic_apply(const char *key, const char *value, void *user) {
  WebRtcPlcConfig *cfg = (WebRtcPlcConfig *)user;
  int iv;
  if (!key || !value || !user) {
    return -1;
  }
  if (equals_ic(key, "SampleRate")) {
    if (!parse_int(value, &iv) || iv <= 0) {
      return -1;
    }
    cfg->sample_rate = iv;
    return 0;
  }
  if (equals_ic(key, "Channel")) {
    if (!parse_int(value, &iv) || iv <= 0) {
      return -1;
    }
    cfg->channel_count = iv;
    return 0;
  }
  return 0;
}

static int module_apply(const char *key, const char *value, void *user) {
  WebRtcPlcConfig *cfg = (WebRtcPlcConfig *)user;
  bool bv;
  if (!key || !value || !user) {
    return -1;
  }
  if (equals_ic(key, "webrtc_plc_bypass")) {
    if (!parse_bool(value, &bv)) {
      return -1;
    }
    cfg->bypass = bv;
    return 0;
  }
  return 0;
}

} /* namespace */

extern "C" {

void webrtc_plc_config_reset(WebRtcPlcConfig *config, int sample_rate,
                             int frame_ms) {
  if (!config) {
    return;
  }
  memset(config, 0, sizeof(*config));
  config->sample_rate = sample_rate;
  config->frame_ms = frame_ms;
  config->channel_count = 1;
  config->bypass = false;
}

int webrtc_plc_config_load_from_file(WebRtcPlcConfig *config,
                                     const char *path) {
  const zzzt_audio_param_binding_t bindings[] = {
      {"Basic", basic_apply, config},
      {"WebRTCPLC", module_apply, config},
  };
  if (!config || !path) {
    return -1;
  }
  return zzzt_audio_param_load_file(
      path, bindings, sizeof(bindings) / sizeof(bindings[0]));
}

int webrtc_plc_load_loss_flags(const char *path, int **flags, size_t *count) {
  FILE *fp;
  int *values;
  size_t capacity = 64;
  size_t used = 0;
  int value;

  if (!path || !flags || !count) {
    return -1;
  }

  fp = fopen(path, "r");
  if (!fp) {
    return -1;
  }

  values = (int *)malloc(capacity * sizeof(*values));
  if (!values) {
    fclose(fp);
    return -1;
  }

  while (fscanf(fp, "%d", &value) == 1) {
    if (used == capacity) {
      int *resized;
      capacity *= 2U;
      resized = (int *)realloc(values, capacity * sizeof(*values));
      if (!resized) {
        free(values);
        fclose(fp);
        return -1;
      }
      values = resized;
    }
    values[used++] = value ? 1 : 0;
  }

  fclose(fp);
  *flags = values;
  *count = used;
  return 0;
}

int webrtc_plc_init(WebRtcPlcState *state, const WebRtcPlcConfig *config) {
  if (!state || !config) {
    return -1;
  }
  if (config->sample_rate != 8000 && config->sample_rate != 16000) {
    return -1;
  }
  if (config->frame_ms != 10 || config->channel_count != 1) {
    return -1;
  }

  memset(state, 0, sizeof(*state));
  state->config = *config;
  state->frame_samples =
      (size_t)config->sample_rate * (size_t)config->frame_ms / 1000U;

  if (config->bypass) {
    state->impl = nullptr;
    return 0;
  }

  WebrtcPlcImpl *impl = new (std::nothrow) WebrtcPlcImpl();
  if (!impl) {
    return -1;
  }

  impl->sample_rate_hz = config->sample_rate;
  impl->frame_copy.resize(480 * 6);

  const size_t buf_samples =
      static_cast<size_t>(kSyncBufferMs) *
      static_cast<size_t>(config->sample_rate) / 1000U;

  impl->sync_buffer.reset(new SyncBuffer(1, buf_samples));
  impl->background_noise.reset(new BackgroundNoise(1));
  impl->random_vector.Reset();
  impl->expand_factory.reset(new ExpandFactory());
  impl->expand.reset(impl->expand_factory->Create(
      impl->background_noise.get(), impl->sync_buffer.get(),
      &impl->random_vector, config->sample_rate, 1));
  if (!impl->expand) {
    delete impl;
    return -1;
  }
  impl->merge.reset(
      new Merge(config->sample_rate, 1, impl->expand.get(),
                impl->sync_buffer.get()));
  impl->algorithm_buffer.reset(new AudioMultiVector(1));

  impl->sync_buffer->set_next_index(impl->sync_buffer->next_index() -
                                    impl->expand->overlap_length());

  state->impl = impl;
  return 0;
}

void webrtc_plc_uninit(WebRtcPlcState *state) {
  if (!state) {
    return;
  }
  delete static_cast<WebrtcPlcImpl *>(state->impl);
  state->impl = nullptr;
}

size_t webrtc_plc_process_frame(WebRtcPlcState *state,
                                const int16_t *input_frame,
                                int16_t *output_frame,
                                size_t sample_nbr,
                                int loss_flag) {
  if (!state || !input_frame || !output_frame) {
    return 0;
  }
  if (sample_nbr == 0 ||
      sample_nbr != state->frame_samples) {
    return 0;
  }

  if (state->config.bypass) {
    if (input_frame != output_frame) {
      memcpy(output_frame, input_frame, sample_nbr * sizeof(int16_t));
    }
    return sample_nbr;
  }

  WebrtcPlcImpl *impl = static_cast<WebrtcPlcImpl *>(state->impl);
  if (!impl || !impl->sync_buffer || !impl->expand || !impl->merge ||
      !impl->algorithm_buffer) {
    return 0;
  }

  if (sample_nbr > impl->frame_copy.size()) {
    impl->frame_copy.resize(sample_nbr);
  }
  memcpy(impl->frame_copy.data(), input_frame,
         sample_nbr * sizeof(int16_t));
  int16_t *inmut = impl->frame_copy.data();

  if (!loss_flag) {
    if (impl->last_mode == kModeExpand) {
      /* 与 AudioPlc-master/test_plc.cc 一致：Merge 后 Reset，勿再调
       * SetParametersForNormalAfterExpand（Merge 内部已 SetParametersForMergeAfterExpand） */
      impl->merge->Process(inmut, sample_nbr, impl->algorithm_buffer.get());
      impl->expand->Reset();
    } else {
      impl->algorithm_buffer->Clear();
      (*impl->algorithm_buffer)[0].PushBack(inmut, sample_nbr);
    }
    impl->sync_buffer->PushBack(*impl->algorithm_buffer);
    impl->algorithm_buffer->Clear();
    impl->last_mode = kModeNormal;
  } else {
    /*
     * NetEQ 语义：Expand 直到「可播放未来区」满足一帧 + overlap（见 test_plc.cc）。
     * 仅用「生成样点数累加」会与 SyncBuffer::PushBack 滑动窗口不同步，导致
     * FutureLength 不足时 GetNextAudioInterleaved 只读出部分样点，余下被填零 → 明显杂音。
     */
    const size_t overlap = impl->expand->overlap_length();
    const size_t need_future = sample_nbr + overlap;
    int guard = 0;
    while (impl->sync_buffer->FutureLength() < need_future) {
      if (++guard > 64) {
        break;
      }
      impl->algorithm_buffer->Clear();
      if (impl->expand->Process(impl->algorithm_buffer.get()) < 0) {
        break;
      }
      if (impl->algorithm_buffer->Size() == 0) {
        break;
      }
      impl->sync_buffer->PushBack(*impl->algorithm_buffer);
    }
    impl->last_mode = kModeExpand;
  }

  memset(output_frame, 0, sample_nbr * sizeof(int16_t));
  AudioFrame frame;
  impl->sync_buffer->GetNextAudioInterleaved(sample_nbr, &frame);
  if (frame.data() && frame.samples_per_channel_ > 0) {
    size_t n = frame.samples_per_channel_ * frame.num_channels_;
    if (n > sample_nbr) {
      n = sample_nbr;
    }
    memcpy(output_frame, frame.data(), n * sizeof(int16_t));
  }

  return sample_nbr;
}

} /* extern "C" */
