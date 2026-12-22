CC := $(DEVKITARM)/bin/arm-none-eabi-gcc
CTR := $(DEVKITPRO)/libctru
CFLAGS := -std=gnu11 -O2 -Wall -Wextra -march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfp \
          -mword-relocations -ffunction-sections -fdata-sections -D__3DS__ -I$(CTR)/include \
          -I$(DEVKITPRO)/portlibs/3ds/include

SOURCES := $(wildcard src/*.c)
HEADERS := $(wildcard src/*.h)

EbonHawk.3dsx: build/EbonHawk.elf build/EbonHawk.smdh romfs/scene.shbin romfs/scene.bin
	3dsxtool $< $@ --smdh=build/EbonHawk.smdh --romfs=romfs

.PHONY: public
public: build/Deckwalk.3dsx

build/Deckwalk.3dsx: build/Deckwalk.elf build/deck.smdh build/deck-romfs/scene.shbin
	3dsxtool $< $@ --smdh=build/deck.smdh --romfs=build/deck-romfs

build/deck-romfs/scene.shbin: src/scene.v.pica | build/deck-romfs
	picasso -o $@ $<

build/Deckwalk.elf: CFLAGS += -DSCENE_FROM_SD
build/EbonHawk-Full.elf: CFLAGS += -DBUNDLED_MEDIA
build/EbonHawk-Full.elf: LDLIBS += -lopus
build/EbonHawk.elf build/EbonHawk-Full.elf build/Deckwalk.elf: $(SOURCES) $(HEADERS) Makefile | build
	$(CC) $(CFLAGS) $(filter %.c,$^) -specs=3dsx.specs -Wl,--gc-sections -L$(CTR)/lib \
	    -L$(DEVKITPRO)/portlibs/3ds/lib $(LDLIBS) -ljpeg -lcitro3d -lctru -lm -o $@

build/EbonHawk.smdh: menu/icon.png Makefile | build
	smdhtool --create 'Star Wars: KOTOR II' 'Star Wars: Knights of the Old Republic II - The Sith Lords' 'Unofficial 3DS Port' $< $@

romfs/scene.shbin: src/scene.v.pica | romfs
	picasso -o $@ $<

romfs/scene.bin: $(filter-out tools/bundle.py tools/movies.py tools/soundtrack.py,$(wildcard tools/*.py))
	python3 tools/pack.py

build build/deck-romfs romfs:
	mkdir -p $@
