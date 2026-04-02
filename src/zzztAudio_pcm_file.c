#include "../include/zzztAudio_pcm_file.h"

int ZPlugin_file_open(FILE **read_file,
		FILE **write_file,
		const char *input_path,
		const char *output_path)
{
	if (!read_file || !write_file || !input_path || !output_path) {
		return -1;
	}

	*read_file = fopen(input_path, "rb");
	if (!*read_file) {
		return -1;
	}

	*write_file = fopen(output_path, "wb");
	if (!*write_file) {
		fclose(*read_file);
		*read_file = NULL;
		return -1;
	}

	return 0;
}

void ZPlugin_file_close(FILE **read_file, FILE **write_file)
{
	if (read_file && *read_file) {
		fclose(*read_file);
		*read_file = NULL;
	}

	if (write_file && *write_file) {
		fclose(*write_file);
		*write_file = NULL;
	}
}
