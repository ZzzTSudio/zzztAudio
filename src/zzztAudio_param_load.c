#include "../include/zzztAudio_param_load.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define ZZZT_AUDIO_PARAM_LINE_MAX 512

static char *trim_inplace(char *text)
{
	char *start;
	char *end;

	if (!text) {
		return text;
	}

	while (*text && isspace((unsigned char)*text)) {
		++text;
	}

	if (*text == '\0') {
		return text;
	}

	start = text;
	end = start + strlen(start) - 1;
	while (end > start && isspace((unsigned char)*end)) {
		*end-- = '\0';
	}

	return start;
}

static int read_section_name(const char *line, char *section, size_t section_size)
{
	const char *start;
	const char *end;
	size_t len;

	if (!line || !section || section_size == 0) {
		return -1;
	}

	start = strchr(line, '[');
	end = strchr(line, ']');
	if (!start || !end || end <= start + 1) {
		return -1;
	}

	++start;
	len = (size_t)(end - start);
	if (len >= section_size) {
		len = section_size - 1;
	}

	memcpy(section, start, len);
	section[len] = '\0';
	trim_inplace(section);
	return (section[0] == '\0') ? -1 : 0;
}

static const zzzt_audio_param_binding_t *find_binding(const zzzt_audio_param_binding_t *bindings,
		size_t binding_count,
		const char *section)
{
	size_t i;

	if (!bindings || !section) {
		return NULL;
	}

	for (i = 0; i < binding_count; ++i) {
		if (bindings[i].section && strcmp(bindings[i].section, section) == 0) {
			return &bindings[i];
		}
	}

	return NULL;
}

int zzzt_audio_param_load_file(const char *path,
		const zzzt_audio_param_binding_t *bindings,
		size_t binding_count)
{
	FILE *fp;
	char line[ZZZT_AUDIO_PARAM_LINE_MAX];
	char current_section[64] = "";

	if (!path || !bindings) {
		return -1;
	}

	fp = fopen(path, "r");
	if (!fp) {
		return -1;
	}

	while (fgets(line, sizeof(line), fp)) {
		char *text = trim_inplace(line);

		if (!text || *text == '\0' || *text == '#' || *text == ';') {
			continue;
		}

		if (*text == '[') {
			if (read_section_name(text, current_section, sizeof(current_section)) != 0) {
				fclose(fp);
				return -1;
			}
			continue;
		}

		{
			char *eq = strchr(text, '=');
			const zzzt_audio_param_binding_t *binding;
			char *key;
			char *value;

			if (!eq) {
				continue;
			}

			*eq = '\0';
			key = trim_inplace(text);
			value = trim_inplace(eq + 1);
			if (!key || !value || *key == '\0' || *value == '\0') {
				continue;
			}

			binding = find_binding(bindings, binding_count, current_section);
			if (!binding || !binding->handler) {
				continue;
			}

			if (binding->handler(key, value, binding->user_data) != 0) {
				fclose(fp);
				return -1;
			}
		}
	}

	fclose(fp);
	return 0;
}
