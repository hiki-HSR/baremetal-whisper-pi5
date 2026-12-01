OBJS := kernel.o
GZIP_KERNEL := 0
GC_SECTIONS := 1

all: kernel_2712.img

include $(CIRCLEHOME)/Rules.mk

LIBS := $(GGML_OUT)/libggml-test.a $(subst $(CIRCLE_STDLIB_INSTALL_DIR)/lib/libcirclenewlib.a,$(MK2_GLUE),$(CIRCLE_STDLIB_LIBS))
INCLUDE += -I$(GGML_OUT)/include
CPPFLAGS += -std=c++17 -fno-exceptions

-include $(DEPS)
