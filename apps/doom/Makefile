# Doom on a computer, for tests: `make`, then build/doom DATA. SANITIZE=1 adds the memory checkers.
BUILD ?= build
ENGINE = $(filter-out %/deh_%.c,$(wildcard engine/src/*.c engine/src/doom/*.c)) \
  engine/opl/opl_api.c engine/opl/opl_pico.c engine/opl/emu8950.c
CXXSRC = engine/src/pd_render.cpp engine/opl/slot_render.cpp
PORT = $(wildcard port/*.c) host/host.c
OBJ = $(patsubst %,$(BUILD)/%.o,$(ENGINE) $(CXXSRC) $(PORT))
CPPFLAGS = -Iport -Iengine/src -Iengine/src/pico -Iengine/src/doom -Iengine/opl @defines.txt -include pico.h -MMD -MP
# The engine reads a variable before it is set, a pixel now and then: zeros keep the picture sum comparable.
CFLAGS = -ftrivial-auto-var-init=zero -O2 -g -w -fcommon -fms-extensions -std=gnu11
CXXFLAGS = -ftrivial-auto-var-init=zero -O2 -g -w -fms-extensions -std=gnu++17 -fno-exceptions -fno-rtti
ifdef SANITIZE
CFLAGS += -fsanitize=address,undefined
CXXFLAGS += -fsanitize=address,undefined
LDFLAGS += -fsanitize=address,undefined
endif
$(BUILD)/doom: $(OBJ)
	$(CXX) $(LDFLAGS) -o $@ $^
$(BUILD)/%.c.o: %.c defines.txt
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@
$(BUILD)/%.cpp.o: %.cpp defines.txt
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
-include $(OBJ:.o=.d)
