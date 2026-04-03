# 卷积混响流式演示；kissfft 见 ../base/kissfft-master（BSD-3-Clause）
CC ?= gcc
TARGET ?= conv_reverb_stream_demo
CFLAGS ?= -O3 -std=c11 -Wall -Wextra
CPPFLAGS ?=
LDFLAGS ?=
LDLIBS ?= -lm

CPPFLAGS += -I../../include
CPPFLAGS += -I../base/kissfft-master

SRCS := main.c zzztAudio_reverb_process.c fft_partitioned_convolver.c ../zzztAudio_param_load.c ../base/kissfft-master/kiss_fft.c
OBJS := $(SRCS:.c=.o)

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -o $@

%.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)
