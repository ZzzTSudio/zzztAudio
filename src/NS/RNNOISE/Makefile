CC ?= gcc
TARGET ?= rnnoise_demo
CFLAGS ?= -O3 -std=c11 -Wall -Wextra
CPPFLAGS ?=
LDFLAGS ?=
LDLIBS ?= -lm

CPPFLAGS += -I../../../include -I../../../include/zzztAudio_algorithm/rnnoise_16k/include -I../../../include/zzztAudio_algorithm/rnnoise_16k/src -D_POSIX_C_SOURCE=200809L

SRCS := main.c rnnoise_ns_process.c \
	rnnoise_16k/src/denoise.c rnnoise_16k/src/rnn.c rnnoise_16k/src/rnn_data.c \
	rnnoise_16k/src/pitch.c rnnoise_16k/src/kiss_fft.c rnnoise_16k/src/celt_lpc.c \
	../../zzztAudio_param_load.c
OBJS := $(SRCS:.c=.o)

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -o $@

%.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)
