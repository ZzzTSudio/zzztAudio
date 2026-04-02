#ifndef MS2_PLC_PROCESS_H
#define MS2_PLC_PROCESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MS2_PLC_DEFAULT_SAMPLE_RATE 16000
#define MS2_PLC_DEFAULT_FRAME_MS 10
#define MS2_PLC_DEFAULT_TRANSITION_DELAY_MS 5
#define MS2_PLC_DEFAULT_PLC_BUFFER_MS 50
#define MS2_PLC_DEFAULT_PLC_DECREASE_START_MS 100
#define MS2_PLC_DEFAULT_MAX_PLC_MS 150
#define MS2_PLC_DEFAULT_ENERGY_ATTENUATION 0.85f

typedef struct {
	int sample_rate;
	int frame_ms;
	int channel_count;
	bool bypass;
	int transition_delay_ms;
	int plc_buffer_ms;
	int plc_decrease_start_ms;
	int max_plc_ms;
	float energy_attenuation;
} MS2PlcConfig;

typedef struct {
	double re;
	double im;
} MS2Complex;

typedef struct {
	MS2PlcConfig config;
	int16_t *continuity_buffer;
	int16_t *plc_buffer;
	float *hamming_window;
	int16_t *plc_out_buffer;
	size_t continuity_samples;
	size_t plc_buffer_samples;
	size_t plc_out_samples;
	size_t plc_index;
	size_t plc_samples_used;
	/* Fast FFT (Bluestein + radix-2), allocated in ms2_plc_init */
	MS2Complex *fft_hfft_n;
	MS2Complex *fft_hfft_2n;
	MS2Complex *fft_work;
	MS2Complex *fft_line_n;
	MS2Complex *fft_line_2n;
	double *fft_time_2n;
	int16_t *continuity_slide_scratch;
	size_t fft_L_n;
	size_t fft_L_2n;
	size_t fft_L_max;
} MS2PlcState;

void ms2_plc_config_reset(MS2PlcConfig *config, int sample_rate, int frame_ms);
int ms2_plc_config_load_from_file(MS2PlcConfig *config, const char *path);
int ms2_plc_init(MS2PlcState *state, const MS2PlcConfig *config);
void ms2_plc_uninit(MS2PlcState *state);
void ms2_plc_transition_mix(int16_t *inout_buffer, const int16_t *continuity_buffer, uint16_t fading_sample_nbr);
void ms2_plc_update_plc_buffer(MS2PlcState *state, const int16_t *data, size_t sample_count);
void ms2_plc_update_continuity_buffer(MS2PlcState *state, int16_t *data, size_t sample_count);
void ms2_plc_generate_samples(MS2PlcState *state, int16_t *data, uint16_t sample_nbr);
size_t ms2_plc_process_frame(MS2PlcState *state, const int16_t *input_frame, int16_t *output_frame, size_t sample_nbr, int loss_flag);
int ms2_plc_load_loss_flags(const char *path, int **flags, size_t *count);

#endif /* MS2_PLC_PROCESS_H */
