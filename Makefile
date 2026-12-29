TARGET = padbridge
OBJS = main.o
PRX_EXPORTS = exports.exp
BUILD_PRX = 1
PSP_FW_VERSION = 660
USE_KERNEL_LIBC = 1
USE_KERNEL_LIBS = 1
INCDIR = include
LIBDIR = lib
CFLAGS = -O2 -G0 -Wall
LIBS = -lpspsystemctrl_kernel
PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
