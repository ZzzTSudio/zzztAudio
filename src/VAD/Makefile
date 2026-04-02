CC ?= gcc
TARGET ?= vad_demo
CFLAGS ?= -O3 -std=c11 -Wall -Wextra
CPPFLAGS ?=
LDFLAGS ?=
LDFLAGS += -L../../lib -Wl,-rpath,'$$ORIGIN/../../lib'
LDLIBS ?= -lm -l:libonnxruntime.so.1

CPPFLAGS += -I../../include

SRCS := main.c silero_VAD_process.c ../zzztAudio_param_load.c
OBJS := $(SRCS:.c=.o)

.PHONY: all check clean

all: $(TARGET)

check: $(OBJS)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -o $@

%.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)
