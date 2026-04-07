#ifndef ZZZT_AUDIO_WEBRTC_PLC_PROCESS_H
#define ZZZT_AUDIO_WEBRTC_PLC_PROCESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WEBRTC_PLC_DEFAULT_SAMPLE_RATE 16000
#define WEBRTC_PLC_DEFAULT_FRAME_MS 10

typedef struct {
	int sample_rate;
	int frame_ms;
	int channel_count;
	bool bypass;
} WebRtcPlcConfig;

typedef struct WebRtcPlcState {
	WebRtcPlcConfig config;
	size_t frame_samples;
	void *impl;
} WebRtcPlcState;

void webrtc_plc_config_reset(WebRtcPlcConfig *config, int sample_rate, int frame_ms);

/**
 * [Basic] SampleRate、Channel；[WebRTCPLC] webrtc_plc_bypass
 */
int webrtc_plc_config_load_from_file(WebRtcPlcConfig *config, const char *path);

int webrtc_plc_init(WebRtcPlcState *state, const WebRtcPlcConfig *config);
void webrtc_plc_uninit(WebRtcPlcState *state);

/**
 * 单声道交错：sample_nbr = 每帧样点数（10 ms @16 kHz = 160）。
 * loss_flag 非 0 视为本帧丢包，由 WebRTC Expand/Merge 补偿。
 * 原地处理：可与 input_frame == output_frame。
 */
size_t webrtc_plc_process_frame(WebRtcPlcState *state,
			      const int16_t *input_frame,
			      int16_t *output_frame,
			      size_t sample_nbr,
			      int loss_flag);

/** 与 MS2PLC 相同格式：每帧一个整数 0/1 */
int webrtc_plc_load_loss_flags(const char *path, int **flags, size_t *count);

#ifdef __cplusplus
}
#endif

#endif /* ZZZT_AUDIO_WEBRTC_PLC_PROCESS_H */
