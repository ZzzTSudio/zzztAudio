# WebRTC NetEQ PLC：动态库 libwebrtc_plc.so 在 AudioPlc-master 内构建
AP := AudioPlc-master
AUDIO_ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../../..)
LIB_DIR := $(AUDIO_ROOT)/lib

CC ?= gcc
CXX ?= g++
TARGET := webrtc_plc_demo

WEBRTC_CPPFLAGS := -I$(AUDIO_ROOT)/include -I$(AP) -I$(AP)/base \
	-DWEBRTC_POSIX -DWEBRTC_LINUX -DNDEBUG

CFLAGS := -O2 -std=c11 -Wall -Wextra $(WEBRTC_CPPFLAGS)
CXXFLAGS := -O2 -std=c++14 -Wall -Wextra -Wno-unused-parameter \
	$(WEBRTC_CPPFLAGS)

.PHONY: all clean

all: $(TARGET)

# 从本目录运行 demo 时，$ORIGIN/../../../lib 指向仓库 lib/
RPATH_LIB := -Wl,-rpath,'$$ORIGIN/../../../lib'

$(LIB_DIR)/libwebrtc_plc.so:
	$(MAKE) -C $(AP) -f Makefile.libwebrtcplc

main.o: main.c
	$(CC) $(CFLAGS) -c -o $@ $<

webrtc_plc_process.o: webrtc_plc_process.cpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<

zzztAudio_param_load.o: ../../zzztAudio_param_load.c
	$(CC) $(CFLAGS) -c -o $@ $<

$(TARGET): main.o webrtc_plc_process.o zzztAudio_param_load.o $(LIB_DIR)/libwebrtc_plc.so
	$(CXX) -o $@ main.o webrtc_plc_process.o zzztAudio_param_load.o \
		-L$(LIB_DIR) -lwebrtc_plc -lm $(RPATH_LIB)

clean:
	rm -f $(TARGET) main.o webrtc_plc_process.o zzztAudio_param_load.o
	$(MAKE) -C $(AP) -f Makefile.libwebrtcplc clean
