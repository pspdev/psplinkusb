TARGET = lifecycle
OBJS = main.o
BUILD_PRX = 1
PRX_EXPORTS = exports.exp
CFLAGS = -O2 -Wall -Wextra -Werror
LDFLAGS = -nostartfiles
PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
