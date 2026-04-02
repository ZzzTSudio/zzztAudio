#ifndef ZZZTAUDIO_DRB_PROCESS_H
#define ZZZTAUDIO_DRB_PROCESS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DEREVERB_SPEC_SAMPLE_RATE 16000
#define DEREVERB_SPEC_FFT_SIZE 512
#define DEREVERB_SPEC_HOP_SIZE 256
#define DEREVERB_SPEC_NUM_BINS (DEREVERB_SPEC_FFT_SIZE / 2 + 1)

/** 与 DES/AFC 等一致，demo 帧长固定 10 ms；每帧样点数 = sample_rate_hz / 100 × channel_count */
#define DRB_FRAME_MS_FIXED 10

/** 兼容旧代码：16 kHz 单声道下 10 ms = 160 样点 */
#define DRB_STREAM_FRAME_SAMPLES 160

typedef struct DRBConfig {
	int sample_rate_hz;
	int channel_count;
	int bypass;
	float strength;
	float noise_smooth;
} DRBConfig;

void drb_config_reset(DRBConfig* config, int sample_rate_hz);

int drb_config_load_from_file(DRBConfig* config, const char* path);

size_t drb_frame_total_samples(const DRBConfig* config);

typedef struct DereverbSpectralState {
	float noise_psd[DEREVERB_SPEC_NUM_BINS];
	float win_sqrt[DEREVERB_SPEC_FFT_SIZE];
	float fft_work[DEREVERB_SPEC_FFT_SIZE][2];
	int bypass;
	float noise_floor_track;
	float alpha_over_sub;
	float beta_floor;
	float noise_smooth;
} DereverbSpectralState;

void dereverb_spectral_init(DereverbSpectralState* state);
void dereverb_spectral_reset(DereverbSpectralState* state);
void dereverb_spectral_set_bypass(DereverbSpectralState* state, int bypass);
void dereverb_spectral_set_strength(DereverbSpectralState* state, float strength);
void dereverb_spectral_set_noise_smooth(DereverbSpectralState* state, float noise_smooth);
void drb_apply_config_to_spec(const DRBConfig* config, DereverbSpectralState* state);
void dereverb_spectral_process(DereverbSpectralState* state, const float* input, float* output, size_t sample_count);

/**
 * 流式处理：内部仍为 512 点窗 + 256 hop，与 dereverb_spectral_process 整段缓冲在数值上等价
 *（需在最后调用 dereverb_spectral_stream_end_input 以送入尾窗零填充，总输出样点数 = 总输入样点数）。
 * 非 bypass 时存在固有延迟：首帧需攒满 512 个输入样点后才开始输出（约 32 ms @ 16 kHz）。
 */
typedef struct DereverbSpectralStreamState {
	DereverbSpectralState spec;
	float ola[DEREVERB_SPEC_FFT_SIZE];
	size_t t;
	size_t in_len;
	float* in_buf;
	size_t in_cap;
	size_t target_out;
	size_t out_pos;
	int eof;
	int fifo_overflow;
	float fifo[65536];
	size_t fifo_head;
	size_t fifo_count;
} DereverbSpectralStreamState;

void dereverb_spectral_stream_init(DereverbSpectralStreamState* stream);
void dereverb_spectral_stream_uninit(DereverbSpectralStreamState* stream);
void dereverb_spectral_stream_reset(DereverbSpectralStreamState* stream);

/**
 * 喂入一段输入（通常为 DRB_STREAM_FRAME_SAMPLES 个 float），从内部队列取出最多 max_out 个 float 写入 out。
 * 返回本次实际写入 out 的样点数（可能为 0..max_out）。
 */
size_t dereverb_spectral_stream_feed(DereverbSpectralStreamState* stream, const float* in, size_t in_samples, float* out,
    size_t max_out);

/** 声明输入结束；之后需继续调用 feed(..., NULL, 0, ...) 或 drain 直到返回 0 */
void dereverb_spectral_stream_end_input(DereverbSpectralStreamState* stream);

/** 仅排空内部输出队列（in_samples 为 0 的 feed 等价于此） */
size_t dereverb_spectral_stream_drain(DereverbSpectralStreamState* stream, float* out, size_t max_out);

#ifdef __cplusplus
}
#endif

#endif
