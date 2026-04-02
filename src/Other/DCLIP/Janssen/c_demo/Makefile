# Janssen C demo — requires Python 3 + NumPy/SciPy for reference and window generation
WINDOWS := janssen_windows.bin
CC := gcc
CFLAGS := -O2 -std=c11 -Wall -Wextra

.PHONY: all windows demo run clean

all: $(WINDOWS) janssen_declip

$(WINDOWS): gen_windows.py
	python3 gen_windows.py -o $(WINDOWS)

janssen_declip: janssen_declip.c janssen_declip.h
	$(CC) $(CFLAGS) -o $@ janssen_declip.c -lm

# Demo PCM at repo root (../../demo_clip.pcm)
demo:
	python3 gen_demo_pcm.py -o ../../demo_clip.pcm --meta ../../demo_clip.meta

run: all demo
	./janssen_declip -w $(WINDOWS) ../../demo_clip.pcm /tmp/janssen_out.pcm
	@echo "Output: /tmp/janssen_out.pcm (compare: python3 janssen_ref.py --pcm ../../demo_clip.pcm -o /tmp/py.pcm)"

clean:
	rm -f janssen_declip $(WINDOWS)
