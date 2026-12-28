.DEFAULT_GOAL := all
WITH_JOY ?= 1
PREFIX ?= $(shell psp-config --pspdev-path 2>/dev/null || echo /usr/local)
WERROR ?= $(if $(filter true 1,$(CI)),1,0)
CFLAGS ?= -O2 -g
B := build/joy$(WITH_JOY)
ifeq ($(WITH_JOY),1)
include ../pspsdk-headers.mk
$(B)/input.o: override CPPFLAGS += $(PSPCTRL_CPPFLAGS)
$(B)/input.o: $(PSPCTRL_HEADER)
endif
FLAGS := -std=c11 -D_POSIX_C_SOURCE=200809L -D_XOPEN_SOURCE=700 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE \
 -DWITH_JOY=$(WITH_JOY) -I$(B) -Isrc
PKG_CONFIG ?= pkg-config
PACKAGES := jansson libpng
DEPS_CFLAGS := $(shell $(PKG_CONFIG) --cflags $(PACKAGES) 2>/dev/null)
DEPS_LIBS := $(shell $(PKG_CONFIG) --libs $(PACKAGES) 2>/dev/null)
.PHONY: dependencies
dependencies:
	@$(PKG_CONFIG) --print-errors --exists 'jansson >= 2.11' 'libpng >= 1.6' || { echo "Install pkg-config, Jansson and libpng development packages. See mcp/README.md." >&2; exit 1; }
WARN := -Wall -Wextra $(if $(filter 1,$(WERROR)),-Werror)
OBJ := $(patsubst src/%.c,$(B)/%.o,$(wildcard src/*.c))
COMPILE = $(CC) $(CPPFLAGS) $(FLAGS) $(DEPS_CFLAGS) $(CFLAGS) -MMD -MP
.PHONY: all clean install check psplink-mcp
all: psplink-mcp
psplink-mcp: $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS) $(DEPS_LIBS)
$(B):
	mkdir -p $@
$(B)/%.o: src/%.c | $(B) dependencies
	$(COMPILE) $(WARN) -c $< -o $@
$(B)/protocol.o: $(B)/schema.inc
$(B)/schema.inc: tools.json | $(B)
	od -An -v -tu1 $< | awk '{for(i=1;i<=NF;i++) printf "%s,", $$i; print ""}' > $@
$(B)/integration: tests/integration.c src/server.h | $(B) dependencies
	$(COMPILE) $(WARN) $(LDFLAGS) -o $@ $< $(LDLIBS) $(DEPS_LIBS)
check: all $(B)/integration
	$(B)/integration
install: all
	install -d "$(DESTDIR)$(PREFIX)/bin"
	install -m 755 psplink-mcp "$(DESTDIR)$(PREFIX)/bin/"
clean:
	rm -rf build psplink-mcp psplink-mcp.exe
-include $(OBJ:.o=.d) $(B)/integration.d
