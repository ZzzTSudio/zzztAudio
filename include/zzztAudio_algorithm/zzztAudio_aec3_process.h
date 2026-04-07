#ifndef ZZZT_AUDIO_AEC3_PROCESS_H
#define ZZZT_AUDIO_AEC3_PROCESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * WebRTC AEC3（EchoCanceller3）封装：单声道，帧长 10ms（8k=80 / 16k=160 样点/帧）。
 */
typedef struct {
	int sample_rate_hz;
	int frame_ms;
	/** 与 ref/mic 对齐的帧级延迟（与 AEC 的 aec_delay_ms 语义一致，由 main 先消费 ref 再读 mic） */
	int delay_ms;
	/** 传入 EchoControl::SetAudioBufferDelay（毫秒），默认 0 */
	int buffer_delay_ms;
	bool bypass;
} AEC3Config;

typedef struct AEC3State {
	AEC3Config config;
	size_t frame_samples;
	void *impl;
} AEC3State;

void aec3_config_reset(AEC3Config *config, int sample_rate_hz, int frame_ms);

/**
 * 从 audio_param.txt 读取 [Basic]（SampleRate、Channel）与 [AEC3]（aec3_delay_ms、
 * aec3_buffer_delay_ms、aec3_bypass）。
 */
int aec3_config_load_from_file(AEC3Config *config, const char *path);

size_t aec3_frame_sample_count(const AEC3Config *config);

/** sample_rate_hz 仅支持 8000 / 16000；frame_ms 须为 10。 */
int aec3_init(AEC3State *state, const AEC3Config *config);

/**
 * 处理一帧：farend=参考（扬声器/远端），nearend=麦克风含回声，out 为消除后输出。
 * samples 须等于 aec3_frame_sample_count(&state->config)。
 */
int aec3_process_frame(AEC3State *state,
		     const int16_t *farend_s16,
		     const int16_t *nearend_s16,
		     int16_t *out_s16,
		     size_t samples);

void aec3_uninit(AEC3State *state);

/** 正弦 + 模拟回声，验证链接与调用链。 */
int aec3_run_synthetic_self_test(void);

#ifdef __cplusplus
}
#endif

#endif /* ZZZT_AUDIO_AEC3_PROCESS_H */
