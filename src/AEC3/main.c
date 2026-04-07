#include "../../include/zzztAudio_algorithm/zzztAudio_aec3_process.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AEC3_DEFAULT_FRAME_MS 10
#define AEC3_DEFAULT_CONFIG "../../audio_param.txt"
#define AEC3_DEFAULT_MIC "../../test/demo_aec_mic.pcm"
#define AEC3_DEFAULT_REF "../../test/demo_aec_ref.pcm"
#define AEC3_DEFAULT_OUTPUT "../../test/output_file/aec3_output.pcm"
#define AEC3_BYPASS_OUTPUT "../../test/output_file/aec3_bypass.pcm"

static void aec3_print_usage(const char *argv0)
{
	fprintf(stderr,
		"Usage: %s [--config path] [--mic path] [--ref path] [--output path] "
		"[--delay-ms N] [--bypass] [--self-test] [--help]\n",
		argv0);
	fprintf(stderr,
		"  [Basic]: SampleRate. [AEC3]: aec3_delay_ms, aec3_buffer_delay_ms, "
		"aec3_bypass.\n"
		"  Frame length is fixed at 10 ms. --delay-ms overrides aec3_delay_ms.\n");
}

int main(int argc, char **argv)
{
	AEC3Config config;
	AEC3State state;
	const char *config_path = AEC3_DEFAULT_CONFIG;
	const char *mic_path = AEC3_DEFAULT_MIC;
	const char *ref_path = AEC3_DEFAULT_REF;
	const char *output_path = AEC3_DEFAULT_OUTPUT;
	bool bypass_cli = false;
	int cli_delay_ms = -1;
	int self_test = 0;
	FILE *mic_file = NULL;
	FILE *ref_file = NULL;
	FILE *out_file = NULL;
	size_t frame_samples;
	int framedelays;
	int framecnt = 0;
	int i;

	aec3_config_reset(&config, 16000, AEC3_DEFAULT_FRAME_MS);

	for (i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
			config_path = argv[++i];
		} else if (strcmp(argv[i], "--mic") == 0 && i + 1 < argc) {
			mic_path = argv[++i];
		} else if (strcmp(argv[i], "--ref") == 0 && i + 1 < argc) {
			ref_path = argv[++i];
		} else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) {
			output_path = argv[++i];
		} else if (strcmp(argv[i], "--delay-ms") == 0 && i + 1 < argc) {
			cli_delay_ms = atoi(argv[++i]);
		} else if (strcmp(argv[i], "--bypass") == 0) {
			bypass_cli = true;
		} else if (strcmp(argv[i], "--self-test") == 0) {
			self_test = 1;
		} else if (strcmp(argv[i], "--help") == 0) {
			aec3_print_usage(argv[0]);
			return 0;
		} else {
			aec3_print_usage(argv[0]);
			return 1;
		}
	}

	if (self_test) {
		if (aec3_run_synthetic_self_test() != 0) {
			fprintf(stderr, "Error: AEC3 self-test failed.\n");
			return 1;
		}
		printf("AEC3 self-test ok.\n");
		return 0;
	}

	if (aec3_config_load_from_file(&config, config_path) != 0) {
		fprintf(stderr, "Error: unable to load AEC3 config from %s.\n",
			config_path);
		return 1;
	}

	if (bypass_cli) {
		config.bypass = true;
	}

	if (cli_delay_ms >= 0) {
		config.delay_ms = cli_delay_ms;
	}

	if (config.bypass &&
	    strcmp(output_path, AEC3_DEFAULT_OUTPUT) == 0) {
		output_path = AEC3_BYPASS_OUTPUT;
	}

	if (config.sample_rate_hz != 8000 && config.sample_rate_hz != 16000) {
		fprintf(stderr,
			"Error: [Basic] SampleRate must be 8000 or 16000 (got %d).\n",
			config.sample_rate_hz);
		return 1;
	}

	if (config.frame_ms != 10) {
		fprintf(stderr,
			"Error: internal frame_ms must be 10 for WebRTC AEC3 (got %d).\n",
			config.frame_ms);
		return 1;
	}

	frame_samples = aec3_frame_sample_count(&config);
	framedelays = (config.delay_ms + (config.frame_ms - 1)) / config.frame_ms;

	if (aec3_init(&state, &config) != 0) {
		fprintf(stderr, "Error: unable to initialize AEC3.\n");
		return 1;
	}

	mic_file = fopen(mic_path, "rb");
	if (!mic_file) {
		perror("Error: unable to open mic PCM");
		aec3_uninit(&state);
		return 1;
	}

	ref_file = fopen(ref_path, "rb");
	if (!ref_file) {
		perror("Error: unable to open ref PCM");
		fclose(mic_file);
		aec3_uninit(&state);
		return 1;
	}

	out_file = fopen(output_path, "wb");
	if (!out_file) {
		perror("Error: unable to open output PCM");
		fclose(ref_file);
		fclose(mic_file);
		aec3_uninit(&state);
		return 1;
	}

	{
		int16_t *sref = (int16_t *)malloc(sizeof(int16_t) * frame_samples);
		int16_t *smic = (int16_t *)malloc(sizeof(int16_t) * frame_samples);
		int16_t *saec = (int16_t *)malloc(sizeof(int16_t) * frame_samples);

		if (!sref || !smic || !saec) {
			fprintf(stderr, "Error: malloc failed.\n");
			free(sref);
			free(smic);
			free(saec);
			fclose(out_file);
			fclose(ref_file);
			fclose(mic_file);
			aec3_uninit(&state);
			return 1;
		}

		while (1) {
			size_t nref;
			size_t nmic;

			nref = fread(sref, sizeof(int16_t), frame_samples, ref_file);
			if (nref != frame_samples) {
				break;
			}

			if (framecnt >= framedelays) {
				nmic = fread(smic, sizeof(int16_t), frame_samples, mic_file);
				if (nmic != frame_samples) {
					break;
				}
			} else {
				memset(smic, 0, sizeof(int16_t) * frame_samples);
			}

			if (aec3_process_frame(&state, sref, smic, saec, frame_samples) !=
			    0) {
				fprintf(stderr, "Error: AEC3 processing failed.\n");
				break;
			}

			if (fwrite(saec, sizeof(int16_t), frame_samples, out_file) !=
			    frame_samples) {
				fprintf(stderr, "Error: failed to write output.\n");
				break;
			}
			framecnt++;
		}

		free(sref);
		free(smic);
		free(saec);
	}

	fclose(out_file);
	fclose(ref_file);
	fclose(mic_file);
	aec3_uninit(&state);
	return 0;
}
