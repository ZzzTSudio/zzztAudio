/* 流式卷积混响演示：10 ms 帧、交错 int16 PCM（对齐 voice-algo-structure 契约）。
 * 核心 DSP 为 KlangFalter 风格分区 FFT 卷积（见 fft_partitioned_convolver.c）。 */

#ifndef DEMO_CONV_REVERB_PROCESS_H
#define DEMO_CONV_REVERB_PROCESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DEMO_CONV_REVERB_IR_PATH_MAX 512

typedef struct DemoConvReverbConfig {
	int sample_rate;
	int frame_ms;
	int channel_count;
	int bypass;
	size_t frame_samples;
	/** 干湿比：0 = 纯干声，1 = 纯湿声（混响）；域外值在 process 内钳位到 [0,1] */
	float mix;
	/** Little-endian float32 单声道原始文件；空字符串则使用内置合成 IR */
	char ir_path[DEMO_CONV_REVERB_IR_PATH_MAX];
} DemoConvReverbConfig;

typedef struct DemoConvReverbRuntime DemoConvReverbRuntime;

typedef struct DemoConvReverbState {
	DemoConvReverbConfig config;
	int16_t *pcm_frame;
	float *work_l;
	float *work_r;
	float *wet_l;
	float *wet_r;
	struct DemoConvReverbRuntime *runtime;
} DemoConvReverbState;

void demo_conv_reverb_config_reset(DemoConvReverbConfig *config, int sample_rate, int frame_ms);

int demo_conv_reverb_init(DemoConvReverbState *state, const DemoConvReverbConfig *config);
void demo_conv_reverb_uninit(DemoConvReverbState *state);

/** samples_read 为本帧读入的交错 int16 总数；成功时返回值等于 samples_read，失败返回 0。
 * 原地写入 state->pcm_frame。 */
size_t demo_conv_reverb_process(DemoConvReverbState *state, size_t samples_read);

#ifdef __cplusplus
}
#endif

#endif
