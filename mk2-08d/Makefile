OBJS := main.o kernel.o
GZIP_KERNEL := 0
GC_SECTIONS := 1

all: kernel_2712.img

include $(CIRCLEHOME)/Rules.mk

LIBS := $(GGML_OUT)/libwhisper-baseline.a $(subst $(CIRCLE_STDLIB_INSTALL_DIR)/lib/libcirclenewlib.a,$(MK2_GLUE),$(CIRCLE_STDLIB_LIBS))
INCLUDE += -I$(GGML_OUT)/include -I$(GGML_OUT)/../whisper/include -I$(MK2_STDLIB_ROOT)/include
CPPFLAGS += -std=c++17

-include $(DEPS)
