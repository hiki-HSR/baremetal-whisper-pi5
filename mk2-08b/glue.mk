include $(CIRCLEHOME)/Rules.mk

GLUE_SOURCES := $(MK2_STDLIB_ROOT)/libs/circle-newlib/libgloss/circle
GLUE_CONFIG := $(NEWLIB_BUILD_DIR)/$(NEWLIB_ARCH)/libgloss
GLUE_INSTALLED := $(CIRCLE_STDLIB_INSTALL_DIR)/lib/libcirclenewlib.a
GLUE_OBJECTS := filetable.o io.o pipe.o poll.o select.o socketio.o

# Replace the affected members in a private copy. Both variants must never
# be available to the linker, including during archive group rescans.
libcirclenewlib.a: $(GLUE_OBJECTS) $(GLUE_INSTALLED)
	cp $(GLUE_INSTALLED) $@
	$(AR) r $@ $(GLUE_OBJECTS)

$(GLUE_OBJECTS): %.o: $(GLUE_SOURCES)/%.cpp
	$(CPP) $(CPPFLAGS) -std=c++17 -I$(GLUE_CONFIG) -I$(MK2_STDLIB_ROOT)/include -c -o $@ $<
