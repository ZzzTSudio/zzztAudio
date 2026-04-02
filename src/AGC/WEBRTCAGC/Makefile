CC ?= gcc
TARGET ?= agc_demo
CFLAGS ?= -O3 -std=c11 -Wall -Wextra
CPPFLAGS ?=
LDFLAGS ?=
LDLIBS ?= -lm

CPPFLAGS += -I../../../include -I../../../include/zzztAudio_algorithm/WebRTCAGC-master

SRCS := main.c webrtc_agc_process.c WebRTCAGC-master/agc.c ../../zzztAudio_param_load.c
OBJS := $(SRCS:.c=.o)

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -o $@

%.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)
