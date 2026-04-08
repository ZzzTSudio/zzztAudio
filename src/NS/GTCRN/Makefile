CC ?= gcc
TARGET ?= gtcrn_ns_demo
CFLAGS ?= -O2 -std=c11 -Wall -Wextra
CPPFLAGS ?=
LDFLAGS ?=
LDFLAGS += -L../../../lib -Wl,-rpath,'$$ORIGIN/../../../lib'
LDLIBS ?= -lm -l:libonnxruntime.so.1

CPPFLAGS += -I../../../include -I../../../include/zzztAudio_algorithm

SRCS := main.c gtcrn_ns_process.c ../../zzztAudio_param_load.c
OBJS := $(SRCS:.c=.o)

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -o $@

%.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)
