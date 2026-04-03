/*
 * C wrapper for SoundTouch. Implementation in soundtouch_c.cpp.
 * Used by zzztAudio_ps_process.c (流式变调封装).
 */
#ifndef PITCHSHIFT_SOUNDTOUCH_H
#define PITCHSHIFT_SOUNDTOUCH_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PitchShiftST PitchShiftST;

PitchShiftST* pitchshift_st_create(void);
void pitchshift_st_destroy(PitchShiftST* st);

void pitchshift_st_set_sample_rate(PitchShiftST* st, unsigned sample_rate);
void pitchshift_st_set_channels(PitchShiftST* st, unsigned channels);
void pitchshift_st_set_pitch_semitones(PitchShiftST* st, float semitones);

/** 固定 TDStretch 窗口并关闭 quick seek，减轻流式下输出节奏随 pitch 抖动导致的欠载与断层 */
void pitchshift_st_tune_for_streaming(PitchShiftST* st);

void pitchshift_st_put_samples(
    PitchShiftST* st, const float* samples, unsigned num_samples);

unsigned pitchshift_st_num_samples(const PitchShiftST* st);

unsigned pitchshift_st_receive_samples(
    PitchShiftST* st, float* out, unsigned max_samples);

void pitchshift_st_flush(PitchShiftST* st);

#ifdef __cplusplus
}
#endif

#endif /* PITCHSHIFT_SOUNDTOUCH_H */
