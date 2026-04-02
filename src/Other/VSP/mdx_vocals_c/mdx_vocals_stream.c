/*
 * MDX vocals (Kim_Vocal_2 ONNX): s16le mono 16 kHz -> vocals s16le mono 16 kHz.
 * Linear resample 16k<->44.1k, chunk STFT (FFTW) -> ONNX -> overlap-add ISTFT.
 */
#include <math.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <fftw3.h>

#include "onnxruntime_c_api.h"

#define SR_IN 16000
#define SR_MD 44100
#define N_FFT 6144
#define HOP 1024
#define DIM_T 256
#define DIM_F 3072
#define N_BINS (N_FFT / 2 + 1)
#define CHUNK (HOP * (DIM_T - 1))
#define TRIM (N_FFT / 2)
#define GEN (CHUNK - 2 * TRIM)

#define ORT_ABORT_IF_NOT_OK(expr)                                                                  \
	do {                                                                                       \
		OrtStatus *st = (expr);                                                            \
		if (st != NULL) {                                                                  \
			const char *msg = g_ort->GetErrorMessage(st);                                  \
			fprintf(stderr, "ONNX error: %s\n", msg ? msg : "?");                          \
			g_ort->ReleaseStatus(st);                                                      \
			exit(1);                                                                       \
		}                                                                                  \
	} while (0)

static const OrtApi *g_ort;

static void hann_periodic(float *w, int n)
{
	for (int i = 0; i < n; i++) {
		w[i] = 0.5f * (1.0f - cosf(2.0f * (float)M_PI * (float)i / (float)n));
	}
}

static void pad_reflect(const float *in, int n, int left, int right, float *out)
{
	for (int k = 0; k < left; k++) {
		out[k] = in[left - k];
	}
	memcpy(out + left, in, (size_t)n * sizeof(float));
	for (int k = 0; k < right; k++) {
		out[left + n + k] = in[n - 2 - k];
	}
}

/* spec: [4][DIM_F][DIM_T] row-major contiguous (NCHW) */
static void stft_one_channel(const float *ch, const float *win, float *padded_tm,
			     float *time_buf, fftwf_complex *freq_buf, fftwf_plan plan_r2c,
			     float *spec, int ch_re, int ch_im)
{
	pad_reflect(ch, CHUNK, TRIM, TRIM, padded_tm);
	for (int t = 0; t < DIM_T; t++) {
		const float *seg = padded_tm + (size_t)t * (size_t)HOP;
		for (int i = 0; i < N_FFT; i++) {
			time_buf[i] = seg[i] * win[i];
		}
		fftwf_execute_dft_r2c(plan_r2c, time_buf, freq_buf);
		for (int f = 0; f < DIM_F; f++) {
			spec[ch_re * DIM_F * DIM_T + f * DIM_T + t] = freq_buf[f][0];
			spec[ch_im * DIM_F * DIM_T + f * DIM_T + t] = freq_buf[f][1];
		}
	}
}

static void precompute_win_acc(const float *win, float *win_acc)
{
	size_t pad_len = (size_t)CHUNK + (size_t)N_FFT;
	memset(win_acc, 0, pad_len * sizeof(float));
	for (int t = 0; t < DIM_T; t++) {
		size_t base = (size_t)t * (size_t)HOP;
		for (int i = 0; i < N_FFT; i++) {
			win_acc[base + i] += win[i] * win[i];
		}
	}
}

static void istft_one_channel(const float *spec, int ch_re, int ch_im, const float *win,
			      const float *win_acc, float *overlap, float *time_buf,
			      fftwf_complex *freq_buf, fftwf_plan plan_c2r, float *out_chunk)
{
	size_t pad_len = (size_t)CHUNK + (size_t)N_FFT;
	memset(overlap, 0, pad_len * sizeof(float));

	for (int t = 0; t < DIM_T; t++) {
		size_t base = (size_t)t * (size_t)HOP;
		memset(freq_buf, 0, (size_t)N_BINS * sizeof(fftwf_complex));
		for (int f = 0; f < DIM_F; f++) {
			freq_buf[f][0] = spec[ch_re * DIM_F * DIM_T + f * DIM_T + t];
			freq_buf[f][1] = spec[ch_im * DIM_F * DIM_T + f * DIM_T + t];
		}
		fftwf_execute_dft_c2r(plan_c2r, freq_buf, time_buf);
		/* fftwf c2r is unnormalized; match torch/np irfft scaling 1/N */
		for (int i = 0; i < N_FFT; i++) {
			float v = time_buf[i] * win[i] / (float)N_FFT;
			overlap[base + i] += v;
		}
	}
	for (size_t i = 0; i < pad_len; i++) {
		float wv = win_acc[i];
		if (wv > 1e-8f) {
			overlap[i] /= wv;
		}
	}
	memcpy(out_chunk, overlap + TRIM, (size_t)CHUNK * sizeof(float));
}

/* Match numpy.linspace(0, n_in-1, n_out) + linear interp (see scripts/run_full_torch.py). */
static void resample_linear(const float *in, size_t n_in, int sr_in, int sr_out, float *out,
			    size_t *n_out)
{
	if (sr_in == sr_out) {
		memcpy(out, in, n_in * sizeof(float));
		*n_out = n_in;
		return;
	}
	double ratio = (double)sr_out / (double)sr_in;
	size_t n = (size_t)ceil((double)n_in * ratio);
	if (n == 0) {
		*n_out = 0;
		return;
	}
	for (size_t i = 0; i < n; i++) {
		double pos = (n == 1) ? 0.0 : (double)i * (double)(n_in - 1) / (double)(n - 1);
		size_t i0 = (size_t)floor(pos);
		size_t i1 = i0 + 1 < n_in ? i0 + 1 : i0;
		float f = (float)(pos - (double)i0);
		float a = in[i0];
		float b = in[i1];
		out[i] = (1.0f - f) * a + f * b;
	}
	*n_out = n;
}

int main(int argc, char **argv)
{
	const char *in_path = "../../../test/demo_music.pcm";
	const char *out_path = "../../../test/output_file/mdx_vocals_c_out.pcm";
	if (argc >= 2) {
		in_path = argv[1];
	}
	if (argc >= 3) {
		out_path = argv[2];
	}

	g_ort = OrtGetApiBase()->GetApi(ORT_API_VERSION);
	OrtEnv *env = NULL;
	ORT_ABORT_IF_NOT_OK(g_ort->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "mdx", &env));
	OrtSessionOptions *so = NULL;
	ORT_ABORT_IF_NOT_OK(g_ort->CreateSessionOptions(&so));
	ORT_ABORT_IF_NOT_OK(g_ort->SetIntraOpNumThreads(so, 1));
	ORT_ABORT_IF_NOT_OK(g_ort->SetInterOpNumThreads(so, 1));

	const char *model_path = getenv("MDX_VOCALS_ONNX") ? getenv("MDX_VOCALS_ONNX") : "models/vocals.onnx";

	OrtSession *session = NULL;
	ORT_ABORT_IF_NOT_OK(g_ort->CreateSession(env, model_path, so, &session));

	OrtMemoryInfo *meminfo = NULL;
	ORT_ABORT_IF_NOT_OK(g_ort->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &meminfo));

	FILE *fin = fopen(in_path, "rb");
	if (!fin) {
		perror(in_path);
		return 1;
	}
	fseek(fin, 0, SEEK_END);
	long fsz = ftell(fin);
	fseek(fin, 0, SEEK_SET);
	if (fsz < 0 || fsz > (long)(100 * 1024 * 1024)) {
		fprintf(stderr, "bad input size\n");
		return 1;
	}
	size_t ns_in = (size_t)fsz / sizeof(int16_t);
	int16_t *raw = (int16_t *)malloc(ns_in * sizeof(int16_t));
	if (!raw) {
		return 1;
	}
	if (fread(raw, sizeof(int16_t), ns_in, fin) != ns_in) {
		fprintf(stderr, "short read\n");
		free(raw);
		fclose(fin);
		return 1;
	}
	fclose(fin);

	float *mono_in = (float *)malloc(ns_in * sizeof(float));
	for (size_t i = 0; i < ns_in; i++) {
		mono_in[i] = (float)raw[i] / 32768.0f;
	}
	free(raw);

	size_t n_md = 0;
	float *up = (float *)malloc((ns_in * 3) * sizeof(float));
	resample_linear(mono_in, ns_in, SR_IN, SR_MD, up, &n_md);
	free(mono_in);

	float *mix_pl = (float *)malloc(n_md * sizeof(float));
	float *mix_pr = (float *)malloc(n_md * sizeof(float));
	for (size_t k = 0; k < n_md; k++) {
		mix_pl[k] = up[k];
		mix_pr[k] = up[k];
	}
	free(up);

	size_t pad_end = (GEN - (n_md % GEN)) % GEN;
	size_t mix_p_len = TRIM + n_md + pad_end + TRIM;
	float *mix_pb_l = (float *)calloc(mix_p_len, sizeof(float));
	float *mix_pb_r = (float *)calloc(mix_p_len, sizeof(float));
	memcpy(mix_pb_l + TRIM, mix_pl, n_md * sizeof(float));
	memcpy(mix_pb_r + TRIM, mix_pr, n_md * sizeof(float));
	free(mix_pl);
	free(mix_pr);

	size_t limit = n_md + pad_end;
	/* Concat length = limit; Python drops last pad_end samples when copying to n_md output. */
	float *voc_l = (float *)calloc(limit, sizeof(float));
	float *voc_r = (float *)calloc(limit, sizeof(float));
	if (!voc_l || !voc_r) {
		free(mix_pb_r);
		free(mix_pb_l);
		return 1;
	}

	float *win = (float *)malloc((size_t)N_FFT * sizeof(float));
	float *padded_tm = (float *)malloc(((size_t)CHUNK + (size_t)N_FFT) * sizeof(float));
	float *overlap_l = (float *)malloc(((size_t)CHUNK + (size_t)N_FFT) * sizeof(float));
	float *overlap_r = (float *)malloc(((size_t)CHUNK + (size_t)N_FFT) * sizeof(float));
	float *win_acc = (float *)malloc(((size_t)CHUNK + (size_t)N_FFT) * sizeof(float));
	float *time_buf = (float *)fftwf_malloc((size_t)N_FFT * sizeof(float));
	fftwf_complex *freq_buf = fftwf_alloc_complex((size_t)N_BINS);
	float *spec = (float *)malloc(4u * (size_t)DIM_F * (size_t)DIM_T * sizeof(float));
	float *chunk_l = (float *)malloc((size_t)CHUNK * sizeof(float));
	float *chunk_r = (float *)malloc((size_t)CHUNK * sizeof(float));
	if (!win || !padded_tm || !overlap_l || !overlap_r || !win_acc || !time_buf || !freq_buf || !spec ||
	    !chunk_l || !chunk_r) {
		free(voc_r);
		free(voc_l);
		free(mix_pb_r);
		free(mix_pb_l);
		return 1;
	}
	hann_periodic(win, N_FFT);
	precompute_win_acc(win, win_acc);

	/* FFTW_MEASURE overwrites buffers during planning and can corrupt heap if plans share memory. */
	fftwf_plan plan_r2c = fftwf_plan_dft_r2c_1d(N_FFT, time_buf, freq_buf, FFTW_ESTIMATE);
	fftwf_plan plan_c2r = fftwf_plan_dft_c2r_1d(N_FFT, freq_buf, time_buf, FFTW_ESTIMATE);

	int64_t in_shape[] = {1, 4, DIM_F, DIM_T};
	size_t spec_elems = 4u * (size_t)DIM_F * (size_t)DIM_T;

	size_t i = 0;
	while (i < limit) {
		stft_one_channel(mix_pb_l + i, win, padded_tm, time_buf, freq_buf, plan_r2c, spec, 0, 1);
		stft_one_channel(mix_pb_r + i, win, padded_tm, time_buf, freq_buf, plan_r2c, spec, 2, 3);

		OrtValue *in_tensor = NULL;
		ORT_ABORT_IF_NOT_OK(g_ort->CreateTensorWithDataAsOrtValue(
			meminfo, spec, spec_elems * sizeof(float), in_shape, 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,
			&in_tensor));
		const char *in_names[] = {"input"};
		const char *out_names[] = {"output"};
		OrtValue *out_tensor = NULL;
		ORT_ABORT_IF_NOT_OK(g_ort->Run(session, NULL, in_names, (const OrtValue *const *)&in_tensor, 1,
					       out_names, 1, &out_tensor));
		g_ort->ReleaseValue(in_tensor);

		float *ort_out = NULL;
		ORT_ABORT_IF_NOT_OK(g_ort->GetTensorMutableData(out_tensor, (void **)&ort_out));

		istft_one_channel(ort_out, 0, 1, win, win_acc, overlap_l, time_buf, freq_buf, plan_c2r, chunk_l);
		istft_one_channel(ort_out, 2, 3, win, win_acc, overlap_r, time_buf, freq_buf, plan_c2r, chunk_r);
		g_ort->ReleaseValue(out_tensor);

		size_t valid = (size_t)(CHUNK - 2 * TRIM);
		memcpy(voc_l + i, chunk_l + TRIM, valid * sizeof(float));
		memcpy(voc_r + i, chunk_r + TRIM, valid * sizeof(float));
		i += GEN;
	}

	fftwf_destroy_plan(plan_r2c);
	fftwf_destroy_plan(plan_c2r);
	fftwf_free(time_buf);
	fftwf_free(freq_buf);

	float *mono_md = (float *)malloc(n_md * sizeof(float));
	for (size_t k = 0; k < n_md; k++) {
		mono_md[k] = 0.5f * (voc_l[k] + voc_r[k]);
	}
	/* tail voc_l[limit-pad_end .. limit) is padding; ignored */
	size_t n_out16 = 0;
	float *mono_16 = (float *)malloc((n_md + 1000) * sizeof(float));
	resample_linear(mono_md, n_md, SR_MD, SR_IN, mono_16, &n_out16);
	free(mono_md);

	size_t n_w = n_out16 < ns_in ? n_out16 : ns_in;
	(void)ns_in;

	FILE *fout = fopen(out_path, "wb");
	if (!fout) {
		perror(out_path);
		return 1;
	}
	for (size_t k = 0; k < n_w; k++) {
		float x = mono_16[k] * 32768.0f;
		if (x > 32767.0f) {
			x = 32767.0f;
		}
		if (x < -32768.0f) {
			x = -32768.0f;
		}
		int16_t s = (int16_t)x;
		fwrite(&s, sizeof(s), 1, fout);
	}
	fclose(fout);

	printf("wrote %s samples %zu\n", out_path, n_w);

	free(mono_16);
	free(chunk_r);
	free(chunk_l);
	free(spec);
	free(win_acc);
	free(overlap_r);
	free(overlap_l);
	free(padded_tm);
	free(win);
	free(voc_r);
	free(voc_l);
	free(mix_pb_r);
	free(mix_pb_l);
	g_ort->ReleaseMemoryInfo(meminfo);
	g_ort->ReleaseSessionOptions(so);
	g_ort->ReleaseSession(session);
	g_ort->ReleaseEnv(env);
	return 0;
}
