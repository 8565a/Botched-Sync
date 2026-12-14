# zunesync — step one: the zunecheck connection test.
#
# Expects libzune cloned and built next to this folder:
#   ../libzune/libzune.a  and  ../libzune/include/zune.h
# Point elsewhere with:  make LIBZUNE=/path/to/libzune

LIBZUNE ?= ../libzune
CC      ?= cc
CFLAGS  ?= -std=c99 -O2 -Wall -Wextra
# libavcodec is needed by libzune's Zune HD artwork code.
LIBS    := $(shell pkg-config --libs libusb-1.0 libgcrypt libavformat libavcodec libavutil) -lpthread -lm

all: zunecheck

zunecheck: tools/zunecheck.c $(LIBZUNE)/libzune.a
	$(CC) $(CFLAGS) -I$(LIBZUNE)/include $< $(LIBZUNE)/libzune.a $(LIBS) -o $@

$(LIBZUNE)/libzune.a:
	@echo "libzune not found at $(LIBZUNE). Clone and build it first (see README)." && false

clean:
	rm -f zunecheck

.PHONY: all clean
