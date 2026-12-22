CC := $(DEVKITARM)/bin/arm-none-eabi-gcc
CTR := $(DEVKITPRO)/libctru
CFLAGS := -std=gnu11 -O2 -Wall -Wextra -march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfp \
          -mword-relocations -ffunction-sections -fdata-sections -D__3DS__ -I$(CTR)/include \
          -I$(DEVKITPRO)/portlibs/3ds/include

CAMPAIGN := plot creation creator world engine area progression commands ncs talks members effects movies gallery soundtrack cinema \
            cast swoop turret pazaak skirmish logbook sheets director journey

EbonHawk.3dsx: build/EbonHawk.elf build/EbonHawk.smdh romfs/scene.shbin romfs/scene.bin
	3dsxtool $< $@ --smdh=build/EbonHawk.smdh --romfs=romfs

.PHONY: public
public: build/Deckwalk.3dsx

build/Deckwalk.3dsx: build/Deckwalk.elf build/deck.smdh build/deck-romfs/scene.shbin
	3dsxtool $< $@ --smdh=build/deck.smdh --romfs=build/deck-romfs

build/deck-romfs/scene.shbin: scene.v.pica
	picasso -o $@ $<

build/Deckwalk.elf: CFLAGS += -DSCENE_FROM_SD
build/EbonHawk-Full.elf: CFLAGS += -DBUNDLED_MEDIA
build/EbonHawk-Full.elf: LDLIBS += -lopus
build/EbonHawk.elf build/EbonHawk-Full.elf build/Deckwalk.elf: main.c walk.c render.c story.c ui.c medical.c campaign.c journal.c save.c \
    party.c squad.c gear.c language.c battle.c actors.c field.c sector.c nav.c title.c \
    party.h squad.h gear.h formation.h language.h battle.h actors.h field.h sector.h nav.h title.h \
    scene.h story.h ui.h medical.h campaign.h journal.h save.h members_types.h combat_types.h media.h \
    $(addsuffix .c,$(CAMPAIGN)) $(wildcard $(addsuffix .h,$(CAMPAIGN))) Makefile | build
	$(CC) $(CFLAGS) $(filter %.c,$^) -specs=3dsx.specs -Wl,--gc-sections -L$(CTR)/lib \
	    -L$(DEVKITPRO)/portlibs/3ds/lib $(LDLIBS) -ljpeg -lcitro3d -lctru -lm -o $@

build/EbonHawk.smdh: menu/icon.png Makefile | build
	smdhtool --create 'Star Wars: KOTOR II' 'Star Wars: Knights of the Old Republic II - The Sith Lords' 'Unofficial 3DS Port' $< $@

romfs/scene.shbin: scene.v.pica | romfs
	picasso -o $@ $<

romfs/scene.bin: pack.py module.py story.py prompts.py typography.py ui.py resources.py medical.py campaign.py party.py gear.py language.py battle.py fighters.py stages.py \
    plot.py creation.py objects.py talks.py members.py effects.py cinema.py cast.py skirmish.py logbook.py sheets.py swoop.py turret.py pazaak.py
	python3 pack.py

build romfs:
	mkdir -p $@
