OBJS := kernel.o

all: kernel_2712.img

include $(CIRCLEHOME)/Rules.mk

LIBS := $(subst $(CIRCLE_STDLIB_INSTALL_DIR)/lib/libcirclenewlib.a,$(MK2_GLUE),$(CIRCLE_STDLIB_LIBS))
CPPFLAGS += -std=c++17 -fno-exceptions

-include $(DEPS)
