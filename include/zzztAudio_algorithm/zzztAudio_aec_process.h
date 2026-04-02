#ifndef ZZZT_AUDIO_AEC_PROCESS_H
#define ZZZT_AUDIO_AEC_PROCESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * WebRTC AEC 封装配置（单声道，帧长须满足 WebRTC：10ms → 8k=80 点 / 16k=160 点）。
 */
typedef struct {
	int sample_rate_hz;
	int frame_ms;
	int delay_ms;
	int32_t skew;
	bool bypass;
} AECConfig;

/**
 * 算法状态。impl 为内部句柄，勿直接访问。
 */
typedef struct AECState {
	AECConfig config;
	size_t frame_samples;
	void *impl;
} AECState;

/** 默认 delay_ms=10、frame_ms=10、skew=0、bypass=false（帧长固定 10ms；delay 可由 [AEC] aec_delay_ms 覆盖） */
void aec_config_reset(AECConfig *config, int sample_rate_hz, int frame_ms);

/** 从 audio_param.txt 读取 [Basic]（SampleRate、Channel）与 [AEC]（aec_delay_ms、aec_bypass、aec_skew） */
int aec_config_load_from_file(AECConfig *config, const char *path);

/** 当前配置下一帧采样点数 */
size_t aec_frame_sample_count(const AECConfig *config);

/**
 * 初始化 AEC。sample_rate_hz 仅支持 8000 / 16000；frame_ms 须为 10。
 * 返回 0 成功，非 0 失败。
 */
int aec_init(AECState *state, const AECConfig *config);

/**
 * 处理一帧：先送入远端参考 farend，再对近端 nearend 做回声消除写入 out。
 * samples 须等于 aec_frame_sample_count(&state->config)。
 * 返回 0 成功；负值失败。
 */
int aec_process_frame(AECState *state,
		      const int16_t *farend_s16,
		      const int16_t *nearend_s16,
		      int16_t *out_s16,
		      size_t samples);

void aec_uninit(AECState *state);

/**
 * 不依赖文件的快速自检（正弦 + 模拟回声），用于验证库链接与调用链。
 * 返回 0 成功。
 */
int aec_run_synthetic_self_test(void);

#ifdef __cplusplus
}
#endif

#endif /* ZZZT_AUDIO_AEC_PROCESS_H */
