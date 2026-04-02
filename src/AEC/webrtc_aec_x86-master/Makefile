CC = g++
AR = ar
ROOT = $(shell pwd)
CFLAGS = -O3 -Iinc -DWEBRTC_APM_DEBUG_DUMP=0 -DWEBRTC_LINUX -DWEBRTC_POSIX -std=c++11
TARGET = libaec.a
SHLIB = libaec.so
SRCS = $(shell find $(ROOT)/src/ -name "*.cpp")
OBJS = $(shell find $(ROOT)/src/ -name "*.o")
SRCOBJS = $(SRCS:%.cpp=%.o)
SOBJS = $(SRCS:%.cpp=%.pic.o)

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(SRCOBJS)
	$(AR) -cr $(TARGET) $(SRCOBJS)

# 共享库对象须带 -fPIC
%.pic.o: %.cpp
	$(CC) -c $< -o $@ $(CFLAGS) -fPIC

$(SHLIB): $(SOBJS)
	$(CC) -shared -Wl,-soname,$(SHLIB) -o $(SHLIB) $(SOBJS)

%.o: %.cpp
	$(CC) -c $< -o $@ $(CFLAGS)

clean:
	rm -f $(OBJS) $(TARGET) $(SHLIB) $(SOBJS)
