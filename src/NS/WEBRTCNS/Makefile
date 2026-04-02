CC ?= gcc
TARGET ?= webrtc_ns_demo
CFLAGS ?= -O3 -std=c11 -Wall -Wextra
CPPFLAGS ?=
LDFLAGS ?=
LDLIBS ?= -lm

CPPFLAGS += -I../../../include -I../../../include/zzztAudio_algorithm/WebRTC_NS-master/WebRTC_NS-master

SRCS := main.c webrtc_ns_process.c WebRTC_NS-master/noise_suppression.c ../../zzztAudio_param_load.c
OBJS := $(SRCS:.c=.o)

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -o $@

%.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)
