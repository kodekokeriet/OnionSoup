# Soup SDK
#   make                  -> build/host/libsoup.a   (PC, SDL2, for development)
#   make PLATFORM=miyoo   -> build/miyoo/libsoup.a  (Miyoo Mini / Mini+, no SDL)
# Games include soup.mk instead of copying flags (see template/Makefile).

SOUP_DIR := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
include $(SOUP_DIR)/soup.mk

SRC := src/soup.c src/soup_soft.c src/soup_neon.c
ifeq ($(PLATFORM),miyoo)
SRC += src/soup_miyoo.c
else
SRC += src/soup_host.c
endif
OBJ := $(patsubst src/%.c,build/$(PLATFORM)/%.o,$(SRC))

all: $(SOUP_LIB)

$(SOUP_LIB): $(OBJ)
	$(AR) rcs $@ $^

build/$(PLATFORM)/%.o: src/%.c include/soup.h src/soup_internal.h src/soup_font.h | build/$(PLATFORM)
	$(CC) $(SOUP_CFLAGS) -Wall -Wextra -Isrc -c -o $@ $<

build/$(PLATFORM):
	mkdir -p $@

clean:
	rm -rf build

.PHONY: all clean

test: $(SOUP_LIB)
	$(CC) $(SOUP_CFLAGS) -Wall -o build/$(PLATFORM)/test_core tests/test_core.c $(SOUP_LIB) $(SOUP_LIBS)
	SOUP_HEADLESS=1 ./build/$(PLATFORM)/test_core

.PHONY: test
