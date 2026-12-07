# Soup SDK game template.
#   make                 -> build/host/game   (PC, run it with ./build/host/game)
#   make PLATFORM=miyoo  -> build/miyoo/game  (Miyoo)
#   make PLATFORM=miyoo package -> dist/<APP_ID>/ ready for /mnt/SDCARD/App/
#
# To start a new game: copy this folder, change APP_ID and the files in package/.

APP_ID   := SoupCatch
SOUP_DIR ?= ..
include $(SOUP_DIR)/soup.mk

SRC := $(wildcard *.c)
OBJ := $(patsubst %.c,build/$(PLATFORM)/%.o,$(SRC))

all: build/$(PLATFORM)/game

build/$(PLATFORM)/game: $(OBJ) $(SOUP_LIB)
	$(CC) $(SOUP_CFLAGS) -o $@ $(OBJ) $(SOUP_LIB) $(SOUP_LIBS)

build/$(PLATFORM)/%.o: %.c | build/$(PLATFORM)
	$(CC) $(SOUP_CFLAGS) -Wall -Wextra -c -o $@ $<

build/$(PLATFORM):
	mkdir -p $@

$(SOUP_LIB):
	$(MAKE) -C $(SOUP_DIR) PLATFORM=$(PLATFORM)

package: build/miyoo/game
	rm -rf dist && mkdir -p dist/$(APP_ID)
	cp package/* dist/$(APP_ID)/
	$(STRIP) -o dist/$(APP_ID)/game build/miyoo/game

clean:
	rm -rf build dist

.PHONY: all package clean $(SOUP_LIB)
