WERROR ?= $(if $(filter true 1,$(CI)),1,0)

VERSION := $(shell awk -F '"' '/define PSPLINK_VERSION_NUMBER / {print $$2}' ../psplink/version.h)

release: all
	@test -n "$(VERSION)" || { echo "Missing PSPLink version"; exit 1; }
	mksfoex -d MEMSIZE=1 'PSPLink v$(VERSION)' PARAM.SFO
	pack-pbp EBOOT.PBP PARAM.SFO psplink.png NULL NULL NULL NULL psplink_boot.prx NULL

main.o: ../psplink/version.h

clean_release:
	rm -f PARAM.SFO
	rm -f EBOOT.PBP

TARGET = psplink_boot
OBJS = main.o

INCDIR =
CFLAGS = -O2 -mno-gpopt -Wall $(if $(filter 1,$(WERROR)),-Werror) -g
CXXFLAGS = $(CFLAGS) -fno-exceptions -fno-rtti
ASFLAGS = $(CFLAGS)

LIBDIR =
LDFLAGS =

PSP_LARGE_MEMORY = 1
BUILD_PRX = 1

EXTRA_CLEAN = clean_release

PSPSDK=$(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build_prx.mak
