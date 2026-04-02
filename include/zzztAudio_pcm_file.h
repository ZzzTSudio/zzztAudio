#ifndef ZZZT_AUDIO_PCM_FILE_H
#define ZZZT_AUDIO_PCM_FILE_H

#include <stdio.h>

int ZPlugin_file_open(FILE **read_file,
		FILE **write_file,
		const char *input_path,
		const char *output_path);

void ZPlugin_file_close(FILE **read_file, FILE **write_file);

#endif /* ZZZT_AUDIO_PCM_FILE_H */
