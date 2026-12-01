OBJS := main.o kernel.o workers.o runtime.o
GZIP_KERNEL := 0
GC_SECTIONS := 1

all: kernel_2712.img

include $(CIRCLEHOME)/Rules.mk

LIBS := $(GGML_OUT)/libwhisper-4core.a $(subst $(CIRCLE_STDLIB_INSTALL_DIR)/lib/libcirclenewlib.a,$(MK2_GLUE),$(CIRCLE_STDLIB_LIBS))
INCLUDE += -I$(GGML_OUT)/include -I$(GGML_OUT)/../whisper/include -I$(MK2_STDLIB_ROOT)/include
CPPFLAGS += -std=c++17
LDFLAGS += $(addprefix --wrap=,__errno malloc calloc realloc free memalign aligned_alloc posix_memalign __cxa_allocate_exception __cxa_guard_acquire)

-include $(DEPS)
