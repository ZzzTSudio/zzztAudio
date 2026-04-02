CC ?= gcc
TARGET ?= des_demo
CFLAGS ?= -O3 -std=c11 -Wall -Wextra
CPPFLAGS += -I../../include

SRCS := main.c zzztAudio_des_process.c nebula_deesser.c ../zzztAudio_param_load.c
OBJS := $(SRCS:.c=.o)

.PHONY: all clean validate

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -lm -o $@

%.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET) validate_pcm

# demo_vcdee.pcm 为 48 kHz：使用 test/audio_param_des_validate.txt（[Basic] SampleRate=48000），避免改全局 audio_param
validate: $(TARGET)
	mkdir -p ../../test/output_file
	./$(TARGET) --config ../../test/audio_param_des_validate.txt \
		--input ../../test/demo_vcdee.pcm \
		--output ../../test/output_file/des_output.pcm
	python3 validate_metrics.py ../../test/demo_vcdee.pcm ../../test/output_file/des_output.pcm
