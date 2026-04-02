#ifndef ZZZT_AUDIO_PARAM_LOAD_H
#define ZZZT_AUDIO_PARAM_LOAD_H

#include <stddef.h>

typedef int (*zzzt_audio_param_key_handler_t)(const char *key, const char *value, void *user_data);

typedef struct {
	const char *section;
	zzzt_audio_param_key_handler_t handler;
	void *user_data;
} zzzt_audio_param_binding_t;

int zzzt_audio_param_load_file(const char *path,
		const zzzt_audio_param_binding_t *bindings,
		size_t binding_count);

#endif /* ZZZT_AUDIO_PARAM_LOAD_H */
