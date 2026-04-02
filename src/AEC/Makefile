# libaec.so → 仓库根 lib/；演示程序 aec_demo（main.c + zzztAudio_aec_process.cpp）
AEC_DIR := webrtc_aec_x86-master
AUDIO_ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
LIB_DIR := $(AUDIO_ROOT)/lib

CC ?= gcc
CXX ?= g++
TARGET := aec_demo

CFLAGS := -O2 -std=c11 -Wall -Wextra -I../../include
CXXFLAGS := -O2 -std=c++11 -I../../include -I$(AEC_DIR)/inc \
            -DWEBRTC_APM_DEBUG_DUMP=0 -DWEBRTC_LINUX -DWEBRTC_POSIX
RPATH := -Wl,-rpath,'$$ORIGIN/../../lib'

.PHONY: all clean

all: $(TARGET)

$(AEC_DIR)/libaec.so:
	$(MAKE) -C $(AEC_DIR) libaec.so

$(LIB_DIR)/libaec.so: $(AEC_DIR)/libaec.so
	mkdir -p $(LIB_DIR)
	cp -f $< $@

main.o: main.c
	$(CC) $(CFLAGS) -c -o $@ $<

zzztAudio_aec_process.o: zzztAudio_aec_process.cpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<

zzztAudio_param_load.o: ../zzztAudio_param_load.c
	$(CC) $(CFLAGS) -c -o $@ $<

$(TARGET): main.o zzztAudio_aec_process.o zzztAudio_param_load.o $(LIB_DIR)/libaec.so
	$(CXX) -o $@ main.o zzztAudio_aec_process.o zzztAudio_param_load.o -L$(LIB_DIR) -laec $(RPATH)

clean:
	rm -f $(TARGET) main.o zzztAudio_aec_process.o zzztAudio_param_load.o
	rm -f webrtc_aec_demo webrtc_aec_process.o
	rm -f $(LIB_DIR)/libaec.so
	$(MAKE) -C $(AEC_DIR) clean
