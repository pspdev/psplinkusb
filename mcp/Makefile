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
 -DWITH_JOY=$(WITH_JOY) -Ivendor/yyjson -Ivendor/lodepng -I$(B) -Isrc \
 -DYYJSON_READER_DEPTH_LIMIT=32 -DYYJSON_WRITER_DEPTH_LIMIT=48 \
 -DLODEPNG_NO_COMPILE_DISK -DLODEPNG_NO_COMPILE_DECODER -DLODEPNG_NO_COMPILE_CPP
WARN := -Wall -Wextra $(if $(filter 1,$(WERROR)),-Werror)
OBJ := $(patsubst src/%.c,$(B)/%.o,$(wildcard src/*.c))
LIB := $(B)/yyjson.o $(B)/lodepng.o
COMPILE = $(CC) $(CPPFLAGS) $(FLAGS) $(CFLAGS) -MMD -MP
.PHONY: all clean install check psplink-mcp
all: psplink-mcp
psplink-mcp: $(OBJ) $(LIB)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)
$(B):
	mkdir -p $@
$(B)/%.o: src/%.c | $(B)
	$(COMPILE) $(WARN) -c $< -o $@
$(B)/yyjson.o: vendor/yyjson/yyjson.c | $(B)
	$(COMPILE) -c $< -o $@
$(B)/lodepng.o: vendor/lodepng/lodepng.c | $(B)
	$(COMPILE) -c $< -o $@
$(B)/protocol.o: $(B)/schema.inc
$(B)/schema.inc: tools.json | $(B)
	od -An -v -tu1 $< | awk '{for(i=1;i<=NF;i++) printf "%s,", $$i; print ""}' > $@
$(B)/integration: tests/integration.c $(B)/yyjson.o $(B)/decoder.o
	$(COMPILE) -ULODEPNG_NO_COMPILE_DECODER $(WARN) $(LDFLAGS) -o $@ $^ $(LDLIBS)
$(B)/decoder.o: vendor/lodepng/lodepng.c | $(B)
	$(COMPILE) -ULODEPNG_NO_COMPILE_DECODER -c $< -o $@
check: all $(B)/integration
	$(B)/integration
install: all
	install -d "$(DESTDIR)$(PREFIX)/bin" "$(DESTDIR)$(PREFIX)/share/psplink-mcp"
	install -m 755 psplink-mcp "$(DESTDIR)$(PREFIX)/bin/"
	install -m 644 vendor/yyjson/LICENSE "$(DESTDIR)$(PREFIX)/share/psplink-mcp/yyjson.LICENSE"
	install -m 644 vendor/README.md "$(DESTDIR)$(PREFIX)/share/psplink-mcp/"
clean:
	rm -rf build psplink-mcp psplink-mcp.exe
-include $(OBJ:.o=.d) $(LIB:.o=.d)
