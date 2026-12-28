WERROR ?= $(if $(filter true 1,$(CI)),1,0)

CC ?= cc
HOST_CFLAGS = -Wall $(if $(filter 1,$(WERROR)),-Werror) -g -O1 -DPC_SIDE -D_FILE_OFFSET_BITS=64 -I../usbhostfs -I../usbhostfs_pc $(shell pkg-config --cflags libusb-1.0)
HOST_LIBS = -lpthread $(shell pkg-config --libs libusb-1.0)

.PHONY: test directory session
test: directory session

.PHONY: bitmap
test: bitmap

bitmap:
	@bin=$$(mktemp /tmp/psplinkusb-bitmap-test.XXXXXX); \
	trap 'rm -f "$$bin"' EXIT; \
	$(CC) -Wall $(if $(filter 1,$(WERROR)),-Werror) -O1 -g -Ipsp_stubs -o "$$bin" bitmap_test.c && "$$bin"

directory session:
	@bin=$$(mktemp /tmp/psplinkusb-hostfs-test.XXXXXX); \
	trap 'rm -f "$$bin"' EXIT; \
	$(CC) $(HOST_CFLAGS) -o "$$bin" hostfs_$@_test.c $(HOST_LIBS) && "$$bin"

.PHONY: idle_exit
test: idle_exit

idle_exit:
	@bin=$$(mktemp /tmp/psplinkusb-idle_exit-test.XXXXXX); \
	trap 'rm -f "$$bin"' EXIT; \
	$(CC) -Wall $(if $(filter 1,$(WERROR)),-Werror) -O1 -g -o "$$bin" idle_exit_test.c && "$$bin"

.PHONY: unwind
test: unwind

unwind:
	@bin=$$(mktemp /tmp/psplinkusb-unwind-test.XXXXXX); \
	trap 'rm -f "$$bin"' EXIT; \
	$(CC) -Wall -Werror -O2 -o "$$bin" unwind_test.c && "$$bin"

.PHONY: client
test: client

client:
	@bin=$$(mktemp /tmp/psplinkusb-client-test.XXXXXX); \
	trap 'rm -f "$$bin"' EXIT; \
	$(CC) -Wall -Werror -O2 -Iclient_stubs -o "$$bin" client_test.c && "$$bin"
