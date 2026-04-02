# MDX vocals C demo: ONNX Runtime + FFTW3f
ORT_ROOT := $(abspath third_party/onnxruntime)
CC := gcc
CFLAGS := -O2 -std=c11 -Wall -Wextra -I$(ORT_ROOT)/include
LDFLAGS := -L$(ORT_ROOT)/lib -lonnxruntime -lfftw3f -lm -lstdc++
# Prefer bundled ORT; allow override: make ORT_ROOT=/path
RPATH := -Wl,-rpath,$(ORT_ROOT)/lib

.PHONY: all clean run

all: mdx_vocals_stream

mdx_vocals_stream: mdx_vocals_stream.c
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS) $(RPATH)

run: mdx_vocals_stream
	cd $(abspath .) && ./mdx_vocals_stream ../../../test/demo_music.pcm ../../../test/output_file/mdx_vocals_c_out.pcm

clean:
	rm -f mdx_vocals_stream
