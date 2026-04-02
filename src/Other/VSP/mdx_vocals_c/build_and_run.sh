#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
LOG="build_run.log"
{
  echo "=== build ==="
  gcc -O2 -std=c11 -Wall -Wextra -Ithird_party/onnxruntime/include \
    -o mdx_vocals_stream mdx_vocals_stream.c \
    -Lthird_party/onnxruntime/lib -lonnxruntime -lfftw3f -lm -lstdc++ \
    -Wl,-rpath,"\$ORIGIN/third_party/onnxruntime/lib"
  echo "=== run ==="
  ./mdx_vocals_stream ../../../test/demo_music.pcm ../../../test/output_file/mdx_vocals_c_out.pcm
  ls -la mdx_vocals_stream ../../../test/output_file/mdx_vocals_c_out.pcm
} 2>&1 | tee "$LOG"
