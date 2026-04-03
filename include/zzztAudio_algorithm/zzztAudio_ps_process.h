#ifndef ZZZTAUDIO_PS_PROCESS_H
#define ZZZTAUDIO_PS_PROCESS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 与 DES/DRB 等一致：demo 帧长固定 10 ms */
#define PS_FRAME_MS_FIXED 10

/** 示例：16 kHz、单声道、10 ms 帧 = 160 样点/帧（实际帧长由 [Basic] 的 SampleRate、Channel 决定） */
#define PS_STREAM_FRAME_SAMPLES_16K_MONO 160

/**
 * SoundTouch 启动缓冲：内部先攒够约 (帧样点数 × 本值) 再开始输出真实数据；
 * 越大越不易在稳态欠载；略增延迟。此前各帧仍输出等长静音。
 */
#define PS_STREAM_PRIME_FRAMES 12

/** 结束启动静音后，对前若干样点做淡入，减轻与静音段的硬接缝 */
#define PS_STREAM_POST_PRIME_FADE_SAMPLES 96

typedef struct PitchShiftST PitchShiftST;

typedef struct PSConfig {
	int sample_rate_hz;
	int channel_count;
	int bypass;
	/** 对应配置文件 ps_pitch_ctl，传给 SoundTouch setPitchSemiTones */
	float pitch_ctl;
} PSConfig;

/** sample_rate_hz<=0 时须由 zzzt_audio_param_load 的 [Basic] 填写；channel_count 默认可为 1，亦可由 [Basic] 覆盖 */
void ps_config_reset(PSConfig* config, int sample_rate_hz);

int ps_config_load_from_file(PSConfig* config, const char* path);

size_t ps_frame_total_samples(const PSConfig* config);

/**
 * ps_stream_feed（非 bypass）：
 * - 当 in_samples>0 时须满足 max_out >= in_samples；返回恒为 in_samples（与本次输入等长）。
 * - 启动阶段（priming）：输出静音，内部攒缓冲；之后每帧从 FIFO 取满 in_samples。
 * - 稳态若 FIFO 不足（underrun）：用上一输出样点保持（多声道按交错序号取上一帧同通道），避免填 0 造成短暂静音与频谱断层。
 * - in_samples==0 时返回 0（不做尾拖）。
 */
#define PS_OUTPUT_FIFO_CAP 65536U

typedef struct PSStreamState {
	PSConfig cfg;
	PitchShiftST* st;
	int fifo_overflow;
	int priming_done;
	size_t priming_target_samples;
	int output_underrun;
	int post_prime_fade_remaining;
	float hold_last[2];
	int hold_valid;
	float fifo[PS_OUTPUT_FIFO_CAP];
	size_t fifo_head;
	size_t fifo_count;
} PSStreamState;

void ps_stream_init(PSStreamState* stream);

int ps_stream_apply_config(PSStreamState* stream, const PSConfig* config);

void ps_stream_reset(PSStreamState* stream);

void ps_stream_uninit(PSStreamState* stream);

size_t ps_stream_feed(PSStreamState* stream, const float* in, size_t in_samples, float* out, size_t max_out);

void ps_stream_end_input(PSStreamState* stream);

size_t ps_stream_drain(PSStreamState* stream, float* out, size_t max_out);

#ifdef __cplusplus
}
#endif

#endif
