# PS：SoundTouch 变调（C 接口 + C++ 封装 + SoundTouch 源码）
# 与 DRB/DES 一致：main 读参/PCM，zzztAudio_ps_process.c 为算法与流式封装。

CC       ?= gcc
CXX      ?= g++
TARGET   ?= ps_demo
CFLAGS   ?= -O2 -std=c11 -Wall -Wextra
CXXFLAGS ?= -O2 -std=c++17 -Wall -Wextra -Wno-unused-parameter
LDFLAGS  ?=
LDLIBS   ?= -lm

CPPFLAGS += -I../../include -I. -Isoundtouch/include
CPPFLAGS += -DSOUNDTOUCH_FLOAT_SAMPLES=1
CPPFLAGS += -DINPUT_BLOCK_SIZE=2048
CPPFLAGS += -DDECIMATED_BLOCK_SIZE=256

ST_DIR = soundtouch/source/SoundTouch
ST_SRC = $(wildcard $(ST_DIR)/*.cpp)
ST_OBJ = $(ST_SRC:.cpp=.o)

PARAM_OBJ = zzztAudio_param_load.o

SRCS_C = main.c zzztAudio_ps_process.c
OBJS_C = $(SRCS_C:.c=.o)

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(OBJS_C) $(PARAM_OBJ) soundtouch_c.o $(ST_OBJ)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(PARAM_OBJ): ../zzztAudio_param_load.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(ST_DIR)/%.o: $(ST_DIR)/%.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c -o $@ $<

%.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

soundtouch_c.o: soundtouch_c.cpp pitchshift_soundtouch.h
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c -o $@ $<

clean:
	rm -f $(TARGET) $(OBJS_C) $(PARAM_OBJ) soundtouch_c.o $(ST_OBJ)

# 使用工程内 16 kHz 单声道 PCM；输出长度随变调略有变化，由 verify_test.py 检查
test: all
	mkdir -p ../../test/output_file
	./$(TARGET) --config ../../audio_param.txt --input ../../test/demo_music.pcm --output ../../test/output_file/ps_test_out.pcm --pitch 4
	python3 verify_test.py ../../test/demo_music.pcm ../../test/output_file/ps_test_out.pcm
