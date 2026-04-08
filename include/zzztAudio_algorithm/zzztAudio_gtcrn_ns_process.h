#ifndef ZZZTAUDIO_GTCRN_NS_PROCESS_H
#define ZZZTAUDIO_GTCRN_NS_PROCESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* GTCRN 流式 ONNX 降噪：固定 16 kHz、单声道、帧长 16 ms（256 样点），与 STFT hop 一致。 */
#define GTCRN_NS_FIXED_SAMPLE_RATE 16000
#define GTCRN_NS_FIXED_FRAME_MS 16

typedef struct {
	int sample_rate;
	int frame_ms;
	int channel_count;
	bool bypass;
	size_t frame_samples;
	char model_path[512];
} GtcrnNsConfig;

struct GtcrnNsRuntime;

typedef struct GtcrnNsState {
	GtcrnNsConfig config;
	int16_t *pcm_frame;
	float *work_frame;
	struct GtcrnNsRuntime *runtime;
	char last_error[256];
} GtcrnNsState;

void gtcrn_ns_config_reset(GtcrnNsConfig *config, int sample_rate, int frame_ms);

int gtcrn_ns_config_load_from_file(GtcrnNsConfig *config, const char *path);

int gtcrn_ns_init(GtcrnNsState *state, const GtcrnNsConfig *config);

size_t gtcrn_ns_process(GtcrnNsState *state, size_t samples_read);

void gtcrn_ns_uninit(GtcrnNsState *state);

const char *gtcrn_ns_last_error(const GtcrnNsState *state);

#ifdef __cplusplus
}
#endif

#endif /* ZZZTAUDIO_GTCRN_NS_PROCESS_H */
