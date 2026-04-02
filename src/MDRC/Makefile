CC ?= gcc
TARGET ?= multidyn_demo
CFLAGS ?= -O3 -std=c11 -Wall -Wextra
CPPFLAGS ?=
LDFLAGS ?=
LDLIBS ?= -lm

CPPFLAGS += -I../../include

SRCS := main.c zzztAudio_Multidrc_process.c ../zzztAudio_param_load.c
OBJS := $(SRCS:.c=.o)

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -o $@

%.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)

