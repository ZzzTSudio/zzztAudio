# libaec3.so：AEC3-master 内 WebRTC AEC3；aec3_demo = main.c + zzztAudio_aec3_process.cpp
AEC3_MASTER := AEC3-master
AUDIO_ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
LIB_DIR := $(AUDIO_ROOT)/lib

CC ?= gcc
CXX ?= g++
TARGET := aec3_demo

AEC3_CPPFLAGS := -I$(AUDIO_ROOT)/include -I$(AEC3_MASTER) -I$(AEC3_MASTER)/base \
	-I$(AEC3_MASTER)/base/abseil -I$(AEC3_MASTER)/base/jsoncpp/include \
	-I$(AEC3_MASTER)/audio_processing -I$(AEC3_MASTER)/audio_processing/aec3 \
	-include $(AEC3_MASTER)/build_config.h \
	-DWEBRTC_LINUX -DWEBRTC_POSIX -DWEBRTC_APM_DEBUG_DUMP=0 -DNDEBUG -DNOMINMAX

CFLAGS := -O2 -std=c11 -Wall -Wextra $(AEC3_CPPFLAGS)
CXXFLAGS := -O2 -std=c++14 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare \
	$(AEC3_CPPFLAGS)
RPATH := -Wl,-rpath,'$$ORIGIN/../../lib'

.PHONY: all clean

all: $(TARGET)

$(LIB_DIR)/libaec3.so:
	$(MAKE) -C $(AEC3_MASTER) -f Makefile.libaec3

main.o: main.c
	$(CC) $(CFLAGS) -c -o $@ $<

zzztAudio_aec3_process.o: zzztAudio_aec3_process.cpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<

zzztAudio_param_load.o: ../zzztAudio_param_load.c
	$(CC) $(CFLAGS) -c -o $@ $<

$(TARGET): main.o zzztAudio_aec3_process.o zzztAudio_param_load.o $(LIB_DIR)/libaec3.so
	$(CXX) -o $@ main.o zzztAudio_aec3_process.o zzztAudio_param_load.o \
		-L$(LIB_DIR) -laec3 $(RPATH) -pthread

clean:
	rm -f $(TARGET) main.o zzztAudio_aec3_process.o zzztAudio_param_load.o
	$(MAKE) -C $(AEC3_MASTER) -f Makefile.libaec3 clean
