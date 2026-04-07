# 位于 src/PLC/MS2PLC：比 src 下一层模块多上一级路径
CC ?= gcc
TARGET ?= plc_demo
CFLAGS ?= -O3 -std=c11 -Wall -Wextra
CPPFLAGS ?=
LDFLAGS ?=
LDLIBS ?= -lm

CPPFLAGS += -I../../../include

SRCS := main.c ms2_plc_process.c
OBJS := main.o ms2_plc_process.o zzztAudio_param_load.o

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -o $@

%.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

zzztAudio_param_load.o: ../../zzztAudio_param_load.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)
