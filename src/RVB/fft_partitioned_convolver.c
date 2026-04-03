#include "fft_partitioned_convolver.h"

#include "kiss_fft.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

struct FftPartitionedConvolver {
	size_t block_size;
	size_t seg_size;
	size_t seg_count;
	size_t fft_complex_size;
	kiss_fft_cfg kiss_fwd;
	kiss_fft_cfg kiss_inv;
	kiss_fft_cpx *kiss_in;
	kiss_fft_cpx *kiss_out;
	float *time_buf;
	float *seg_re;
	float *seg_im;
	float *seg_ir_re;
	float *seg_ir_im;
	float *pre_re;
	float *pre_im;
	float *conv_re;
	float *conv_im;
	float *overlap;
	float *input_buffer;
	size_t input_buffer_fill;
	size_t current;
};

static size_t next_power_of_2_sz(size_t v)
{
	size_t p = 1;
	while (p < v) {
		p <<= 1U;
	}
	return p;
}

static void complex_mac(float *re, float *im, const float *ar, const float *ai, const float *br,
			const float *bi, size_t len)
{
	size_t i;
	for (i = 0; i < len; ++i) {
		const float tr = ar[i] * br[i] - ai[i] * bi[i];
		const float ti = ar[i] * bi[i] + ai[i] * br[i];
		re[i] += tr;
		im[i] += ti;
	}
}

static void sum_buffers(float *dst, const float *a, const float *b, size_t len)
{
	size_t i;
	for (i = 0; i < len; ++i) {
		dst[i] = a[i] + b[i];
	}
}

static void copy_and_pad(float *dest, size_t dest_len, const float *src, size_t src_len)
{
	if (src_len > dest_len) {
		src_len = dest_len;
	}
	if (src_len > 0 && src != NULL) {
		memcpy(dest, src, src_len * sizeof(float));
	}
	if (dest_len > src_len) {
		memset(dest + src_len, 0, (dest_len - src_len) * sizeof(float));
	}
}

/* 与 KlangFalter / 原自写复 FFT 一致：实信号 → 取 bins 0..N/2 参与逐点相乘 */
static void rfft_forward_pc(FftPartitionedConvolver *c, const float *timedata, float *out_re,
			  float *out_im)
{
	size_t k;
	const size_t n = c->seg_size;

	for (k = 0; k < n; ++k) {
		c->kiss_in[k].r = timedata[k];
		c->kiss_in[k].i = 0.0f;
	}
	kiss_fft(c->kiss_fwd, c->kiss_in, c->kiss_out);
	for (k = 0; k < c->fft_complex_size; ++k) {
		out_re[k] = c->kiss_out[k].r;
		out_im[k] = c->kiss_out[k].i;
	}
}

static void rfft_inverse_pc(FftPartitionedConvolver *c, const float *in_re, const float *in_im,
			    float *timedata_out)
{
	const size_t n = c->seg_size;
	const size_t nh = n / 2U;
	size_t k;

	c->kiss_in[0].r = in_re[0];
	c->kiss_in[0].i = in_im[0];
	for (k = 1; k < nh; ++k) {
		c->kiss_in[k].r = in_re[k];
		c->kiss_in[k].i = in_im[k];
		c->kiss_in[n - k].r = in_re[k];
		c->kiss_in[n - k].i = -in_im[k];
	}
	c->kiss_in[nh].r = in_re[nh];
	c->kiss_in[nh].i = in_im[nh];
	kiss_fft(c->kiss_inv, c->kiss_in, c->kiss_out);
	/* kiss_fft 逆变换不乘 1/N，与分区卷积常用的「正变换无缩放、逆变换 1/N」约定对齐 */
	{
		const float scale = 1.0f / (float)n;
		for (k = 0; k < n; ++k) {
			timedata_out[k] = c->kiss_out[k].r * scale;
		}
	}
}

static void fft_pc_free_buffers(FftPartitionedConvolver *c)
{
	if (!c) {
		return;
	}
	if (c->kiss_fwd) {
		kiss_fft_free(c->kiss_fwd);
		c->kiss_fwd = NULL;
	}
	if (c->kiss_inv) {
		kiss_fft_free(c->kiss_inv);
		c->kiss_inv = NULL;
	}
	free(c->kiss_in);
	free(c->kiss_out);
	free(c->time_buf);
	free(c->seg_re);
	free(c->seg_im);
	free(c->seg_ir_re);
	free(c->seg_ir_im);
	free(c->pre_re);
	free(c->pre_im);
	free(c->conv_re);
	free(c->conv_im);
	free(c->overlap);
	free(c->input_buffer);
	c->kiss_in = NULL;
	c->kiss_out = NULL;
	c->time_buf = NULL;
	c->seg_re = NULL;
	c->seg_im = NULL;
	c->seg_ir_re = NULL;
	c->seg_ir_im = NULL;
	c->pre_re = NULL;
	c->pre_im = NULL;
	c->conv_re = NULL;
	c->conv_im = NULL;
	c->overlap = NULL;
	c->input_buffer = NULL;
	c->block_size = 0;
	c->seg_size = 0;
	c->seg_count = 0;
	c->fft_complex_size = 0;
	c->input_buffer_fill = 0;
	c->current = 0;
}

FftPartitionedConvolver *fft_pc_create(void)
{
	return (FftPartitionedConvolver *)calloc(1, sizeof(FftPartitionedConvolver));
}

void fft_pc_destroy(FftPartitionedConvolver *c)
{
	if (!c) {
		return;
	}
	fft_pc_free_buffers(c);
	free(c);
}

int fft_pc_init(FftPartitionedConvolver *c, size_t block_size_request, const float *ir, size_t ir_len)
{
	size_t i;
	size_t ir_trim = ir_len;

	if (!c || block_size_request == 0) {
		return -1;
	}

	fft_pc_free_buffers(c);

	while (ir_trim > 0 && ir != NULL && fabsf(ir[ir_trim - 1U]) < 1e-6f) {
		--ir_trim;
	}

	if (ir_trim == 0 || ir == NULL) {
		return 0;
	}

	c->block_size = next_power_of_2_sz(block_size_request);
	c->seg_size = 2U * c->block_size;
	c->seg_count = (size_t)ceilf((float)ir_trim / (float)c->block_size);
	c->fft_complex_size = c->seg_size / 2U + 1U;

	c->kiss_fwd = kiss_fft_alloc((int)c->seg_size, 0, NULL, NULL);
	c->kiss_inv = kiss_fft_alloc((int)c->seg_size, 1, NULL, NULL);
	if (!c->kiss_fwd || !c->kiss_inv) {
		fft_pc_free_buffers(c);
		return -1;
	}

	c->kiss_in = (kiss_fft_cpx *)malloc(sizeof(kiss_fft_cpx) * c->seg_size);
	c->kiss_out = (kiss_fft_cpx *)malloc(sizeof(kiss_fft_cpx) * c->seg_size);
	c->time_buf = (float *)malloc(sizeof(float) * c->seg_size);
	c->seg_re = (float *)calloc(c->seg_count * c->fft_complex_size, sizeof(float));
	c->seg_im = (float *)calloc(c->seg_count * c->fft_complex_size, sizeof(float));
	c->seg_ir_re = (float *)malloc(sizeof(float) * c->seg_count * c->fft_complex_size);
	c->seg_ir_im = (float *)malloc(sizeof(float) * c->seg_count * c->fft_complex_size);
	c->pre_re = (float *)calloc(c->fft_complex_size, sizeof(float));
	c->pre_im = (float *)calloc(c->fft_complex_size, sizeof(float));
	c->conv_re = (float *)malloc(sizeof(float) * c->fft_complex_size);
	c->conv_im = (float *)malloc(sizeof(float) * c->fft_complex_size);
	c->overlap = (float *)calloc(c->block_size, sizeof(float));
	c->input_buffer = (float *)calloc(c->block_size, sizeof(float));

	if (!c->kiss_in || !c->kiss_out || !c->time_buf || !c->seg_re || !c->seg_im || !c->seg_ir_re ||
	    !c->seg_ir_im || !c->pre_re || !c->pre_im || !c->conv_re || !c->conv_im || !c->overlap ||
	    !c->input_buffer) {
		fft_pc_free_buffers(c);
		return -1;
	}

	for (i = 0; i < c->seg_count; ++i) {
		const size_t remaining = ir_trim - i * c->block_size;
		const size_t size_copy = remaining >= c->block_size ? c->block_size : remaining;
		float *dst_re = c->seg_ir_re + i * c->fft_complex_size;
		float *dst_im = c->seg_ir_im + i * c->fft_complex_size;

		copy_and_pad(c->time_buf, c->seg_size, ir + i * c->block_size, size_copy);
		rfft_forward_pc(c, c->time_buf, dst_re, dst_im);
	}

	c->input_buffer_fill = 0;
	c->current = 0;
	return 0;
}

void fft_pc_clear(FftPartitionedConvolver *c)
{
	if (!c || c->seg_count == 0) {
		return;
	}
	memset(c->overlap, 0, c->block_size * sizeof(float));
	memset(c->input_buffer, 0, c->block_size * sizeof(float));
	memset(c->seg_re, 0, c->seg_count * c->fft_complex_size * sizeof(float));
	memset(c->seg_im, 0, c->seg_count * c->fft_complex_size * sizeof(float));
	c->input_buffer_fill = 0;
	c->current = 0;
}

void fft_pc_process(FftPartitionedConvolver *c, const float *input, float *output, size_t len)
{
	size_t processed = 0;

	if (!c || !output) {
		return;
	}

	if (c->seg_count == 0) {
		if (len > 0) {
			memset(output, 0, len * sizeof(float));
		}
		return;
	}

	while (processed < len) {
		const int input_buffer_was_empty = (c->input_buffer_fill == 0);
		const size_t room = c->block_size - c->input_buffer_fill;
		const size_t processing = len - processed < room ? len - processed : room;
		const size_t input_buffer_pos = c->input_buffer_fill;
		size_t j;

		memcpy(c->input_buffer + input_buffer_pos, input + processed, processing * sizeof(float));

		copy_and_pad(c->time_buf, c->seg_size, c->input_buffer, c->block_size);
		rfft_forward_pc(c, c->time_buf, c->seg_re + c->current * c->fft_complex_size,
				c->seg_im + c->current * c->fft_complex_size);

		if (input_buffer_was_empty) {
			memset(c->pre_re, 0, c->fft_complex_size * sizeof(float));
			memset(c->pre_im, 0, c->fft_complex_size * sizeof(float));
			for (j = 1; j < c->seg_count; ++j) {
				const size_t index_ir = j;
				const size_t index_audio = (c->current + j) % c->seg_count;
				complex_mac(c->pre_re, c->pre_im, c->seg_ir_re + index_ir * c->fft_complex_size,
					    c->seg_ir_im + index_ir * c->fft_complex_size,
					    c->seg_re + index_audio * c->fft_complex_size,
					    c->seg_im + index_audio * c->fft_complex_size, c->fft_complex_size);
			}
		}

		memcpy(c->conv_re, c->pre_re, c->fft_complex_size * sizeof(float));
		memcpy(c->conv_im, c->pre_im, c->fft_complex_size * sizeof(float));
		complex_mac(c->conv_re, c->conv_im, c->seg_re + c->current * c->fft_complex_size,
			    c->seg_im + c->current * c->fft_complex_size, c->seg_ir_re, c->seg_ir_im,
			    c->fft_complex_size);

		rfft_inverse_pc(c, c->conv_re, c->conv_im, c->time_buf);

		sum_buffers(output + processed, c->time_buf + input_buffer_pos, c->overlap + input_buffer_pos,
			    processing);

		c->input_buffer_fill += processing;
		if (c->input_buffer_fill == c->block_size) {
			memset(c->input_buffer, 0, c->block_size * sizeof(float));
			c->input_buffer_fill = 0;
			memcpy(c->overlap, c->time_buf + c->block_size, c->block_size * sizeof(float));
			c->current = (c->current > 0) ? (c->current - 1U) : (c->seg_count - 1U);
		}

		processed += processing;
	}
}
