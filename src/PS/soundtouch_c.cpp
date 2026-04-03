/*
 * Thin C++ glue for SoundTouch — no changes under thirdparty/soundtouch.
 */
#include "pitchshift_soundtouch.h"

#undef PACKAGE_NAME
#undef PACKAGE_STRING
#undef PACKAGE_TARNAME
#undef PACKAGE_VERSION
#undef PACKAGE_BUGREPORT
#undef PACKAGE
#undef VERSION
#include <SoundTouch.h>

struct PitchShiftST {
    soundtouch::SoundTouch impl;
};

extern "C" PitchShiftST* pitchshift_st_create(void)
{
    return new PitchShiftST{};
}

extern "C" void pitchshift_st_destroy(PitchShiftST* st)
{
    delete st;
}

extern "C" void pitchshift_st_set_sample_rate(PitchShiftST* st, unsigned sample_rate)
{
    if (st) {
        st->impl.setSampleRate(sample_rate);
    }
}

extern "C" void pitchshift_st_set_channels(PitchShiftST* st, unsigned channels)
{
    if (st) {
        st->impl.setChannels(channels);
    }
}

extern "C" void pitchshift_st_set_pitch_semitones(PitchShiftST* st, float semitones)
{
    if (st) {
        st->impl.setPitchSemiTones(semitones);
    }
}

extern "C" void pitchshift_st_tune_for_streaming(PitchShiftST* st)
{
    if (!st) {
        return;
    }
    /* SoundTouch.h 文档中语音推荐值；相对 auto 序列在固定帧拉取时更稳定 */
    st->impl.setSetting(SETTING_USE_QUICKSEEK, 0);
    st->impl.setSetting(SETTING_SEQUENCE_MS, 40);
    st->impl.setSetting(SETTING_SEEKWINDOW_MS, 15);
    st->impl.setSetting(SETTING_OVERLAP_MS, 8);
}

extern "C" void pitchshift_st_put_samples(
    PitchShiftST* st, const float* samples, unsigned num_samples)
{
    if (st && samples && num_samples > 0) {
        st->impl.putSamples(samples, num_samples);
    }
}

extern "C" unsigned pitchshift_st_num_samples(const PitchShiftST* st)
{
    if (!st) {
        return 0;
    }
    return st->impl.numSamples();
}

extern "C" unsigned pitchshift_st_receive_samples(
    PitchShiftST* st, float* out, unsigned max_samples)
{
    if (!st || !out || max_samples == 0) {
        return 0;
    }
    return st->impl.receiveSamples(out, max_samples);
}

extern "C" void pitchshift_st_flush(PitchShiftST* st)
{
    if (st) {
        st->impl.flush();
    }
}
