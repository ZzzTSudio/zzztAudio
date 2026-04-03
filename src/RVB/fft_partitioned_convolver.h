/* Partitioned overlap-add FFT convolution (same structure as KlangFalter FFTConvolver).
 * Real-time safe after init: no allocations in process. */

#ifndef CDEMO_FFT_PARTITIONED_CONVOLVER_H
#define CDEMO_FFT_PARTITIONED_CONVOLVER_H

#include <stddef.h>

typedef struct FftPartitionedConvolver FftPartitionedConvolver;

FftPartitionedConvolver *fft_pc_create(void);
void fft_pc_destroy(FftPartitionedConvolver *c);

/* block_size_request: desired partition; internally rounded up to next power of two.
 * ir may be NULL if ir_len==0 (pass-through of zeros). Returns 0 on success. */
int fft_pc_init(FftPartitionedConvolver *c, size_t block_size_request, const float *ir, size_t ir_len);

/* Zero delay line; keep loaded IR. */
void fft_pc_clear(FftPartitionedConvolver *c);

void fft_pc_process(FftPartitionedConvolver *c, const float *input, float *output, size_t len);

#endif
