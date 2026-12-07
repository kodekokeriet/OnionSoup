# Include from a game's Makefile:  include path/to/soup-sdk/soup.mk
# Gives CC, AR, SOUP_CFLAGS, SOUP_LIBS and SOUP_LIB for the chosen PLATFORM.
SOUP_DIR ?= $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
PLATFORM ?= host

ifeq ($(PLATFORM),miyoo)
  CROSS_COMPILE ?= arm-linux-gnueabihf-
  CC := $(CROSS_COMPILE)gcc
  AR := $(CROSS_COMPILE)ar
  STRIP := $(CROSS_COMPILE)strip
  # Cortex-A7 with NEON and hardware float: the whole CPU, no soft-float.
  SOUP_CFLAGS := -O2 -std=gnu11 -marm -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard \
                 -ffast-math -I$(SOUP_DIR)/include
  # MI_* libraries are on the device (/config/lib, /customer/lib) and in the toolchain sysroot.
  SOUP_LIBS := -lmi_ao -lmi_gfx -lmi_sys -lmi_common -lpthread -ldl -lm \
               -Wl,-rpath-link,$(shell $(CC) -print-sysroot 2>/dev/null)/usr/lib
else
  CC ?= cc
  AR ?= ar
  STRIP ?= strip
  SOUP_CFLAGS := -O2 -g -std=gnu11 -I$(SOUP_DIR)/include $(shell sdl2-config --cflags)
  SOUP_LIBS := $(shell sdl2-config --libs) -lm
endif

SOUP_LIB := $(SOUP_DIR)/build/$(PLATFORM)/libsoup.a
