# Based on https://matansilver.com/2017/08/29/universal-makefile/
# Modified by MaxXing

# Settings
# Set to 0 to enable C mode
CPP_MODE := 1
ifeq ($(CPP_MODE), 0)
FB_EXT := .c
else
FB_EXT := .cpp
endif

# Flags
CFLAGS := -Wall -std=c11
CXXFLAGS := -Wall -Wno-register -std=c++17
FFLAGS :=
BFLAGS := -d
LDFLAGS :=

# Debug flags
DEBUG ?= 1
ifeq ($(DEBUG), 0)
CFLAGS += -O2
CXXFLAGS += -O2
else
CFLAGS += -g -O0
CXXFLAGS += -g -O0
endif

# Compilers
CC := clang
CXX := $(if $(shell command -v clang++),clang++,g++)
FLEX := flex
BISON := bison

# Directories
TOP_DIR := $(shell pwd)
TARGET_EXEC := compiler
SRC_DIR := $(TOP_DIR)/src
BUILD_DIR ?= $(TOP_DIR)/build
LIB_DIR ?= $(CDE_LIBRARY_PATH)/native
INC_DIR ?= $(CDE_INCLUDE_PATH)
ifneq ($(INC_DIR),)
CFLAGS += -I$(INC_DIR)
CXXFLAGS += -I$(INC_DIR)
endif
LDFLAGS += -L$(LIB_DIR) -lkoopa

# Source files & target files
FB_SRCS := $(BUILD_DIR)/sysy.lex$(FB_EXT) $(BUILD_DIR)/sysy.tab$(FB_EXT)
PARSER_HEADER := sysy.tab$(if $(filter .cpp,$(FB_EXT)),.hpp,.h)
SRCS := $(FB_SRCS) $(shell find $(SRC_DIR) -name "*.c" -or -name "*.cpp" -or -name "*.cc")
OBJS := $(patsubst $(SRC_DIR)/%.c, $(BUILD_DIR)/%.c.o, $(SRCS))
OBJS := $(patsubst $(SRC_DIR)/%.cpp, $(BUILD_DIR)/%.cpp.o, $(OBJS))
OBJS := $(patsubst $(SRC_DIR)/%.cc, $(BUILD_DIR)/%.cc.o, $(OBJS))
OBJS := $(patsubst $(BUILD_DIR)/%.c, $(BUILD_DIR)/%.c.o, $(OBJS))
OBJS := $(patsubst $(BUILD_DIR)/%.cpp, $(BUILD_DIR)/%.cpp.o, $(OBJS))
OBJS := $(patsubst $(BUILD_DIR)/%.cc, $(BUILD_DIR)/%.cc.o, $(OBJS))

# Header directories & dependencies
INC_DIRS := $(shell find $(SRC_DIR) -type d)
INC_DIRS += $(INC_DIRS:$(SRC_DIR)%=$(BUILD_DIR)%)
INC_FLAGS := $(addprefix -I, $(INC_DIRS))
DEPS := $(OBJS:.o=.d)
CPPFLAGS = $(INC_FLAGS) -MMD -MP


# Main target
$(BUILD_DIR)/$(TARGET_EXEC): $(FB_SRCS) $(OBJS)
	$(CXX) $(OBJS) $(LDFLAGS) -lpthread -ldl -o $@

# C source
define c_recipe
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@
endef
$(BUILD_DIR)/%.c.o: $(SRC_DIR)/%.c; $(c_recipe)
$(BUILD_DIR)/%.c.o: $(BUILD_DIR)/%.c; $(c_recipe)

# C++ source
define cxx_recipe
	mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
endef
$(BUILD_DIR)/%.cpp.o: $(SRC_DIR)/%.cpp; $(cxx_recipe)
$(BUILD_DIR)/%.cpp.o: $(BUILD_DIR)/%.cpp; $(cxx_recipe)
$(BUILD_DIR)/%.cc.o: $(SRC_DIR)/%.cc; $(cxx_recipe)

# Flex
$(BUILD_DIR)/sysy.lex$(FB_EXT).o: $(BUILD_DIR)/$(PARSER_HEADER)
$(BUILD_DIR)/%.lex$(FB_EXT): $(SRC_DIR)/front/%.l
	mkdir -p $(dir $@)
	$(FLEX) $(FFLAGS) -o $@ $<

# Bison
$(BUILD_DIR)/sysy.tab$(FB_EXT) $(BUILD_DIR)/$(PARSER_HEADER) &: $(SRC_DIR)/front/sysy.y
	mkdir -p $(dir $@)
	$(BISON) $(BFLAGS) -o $(BUILD_DIR)/sysy.tab$(FB_EXT) $<


.PHONY: clean

clean:
	-rm -rf $(BUILD_DIR)

-include $(DEPS)

# Link the existing standalone test mains against the compiler libraries.
TEST_NAMES := pass_manager constant_cfg peephole schedule dominance block_args \
 use_def verifier promotion mem2reg ssa_lowering ssa_pipeline ssa_liveness \
 ssa_live_interval ssa_allocation parallel_copy ssa_codegen
TEST_DIR := $(BUILD_DIR)/tests
TEST_BINS := $(addprefix $(TEST_DIR)/,$(TEST_NAMES))
CORE := $(filter $(BUILD_DIR)/analysis/% $(BUILD_DIR)/backend/% $(BUILD_DIR)/optimization/%,$(OBJS))
COMPILER := $(BUILD_DIR)/$(TARGET_EXEC)
-include $(addsuffix .d,$(TEST_BINS))

$(TEST_BINS): $(TEST_DIR)/%: tests/%.cpp $(CORE)
	@mkdir -p $(TEST_DIR)
	$(CXX) $(CPPFLAGS) -MF $@.d -MT $@ $(CXXFLAGS) $< $(CORE) $(LDFLAGS) -lpthread -ldl -o $@

.PHONY: test test-full test-sanitize debug release
export PYTHONDONTWRITEBYTECODE := 1
test: $(COMPILER) $(TEST_BINS)
	@set -e; for t in $(TEST_BINS); do echo "TEST $$t"; "$$t"; done
	python3 tests/cli.py $(COMPILER)
	python3 tests/advanced.py $(COMPILER)

COURSE_MODE ?= perf
test-full: test
	python3 tests/advanced.py $(COMPILER) --run
	python3 tests/mem2reg_e2e.py $(COMPILER) --run
	python3 tests/native_ssa_e2e.py $(COMPILER) $(TEST_DIR)/ssa_codegen
	python3 scripts/course.py $(COMPILER) $(COURSE_MODE)

debug release:
	$(MAKE) BUILD_DIR=$(BUILD_DIR)/$@ DEBUG=$(if $(filter release,$@),0,1) all

.PHONY: all
all: $(COMPILER)

test-sanitize:
	ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
	$(MAKE) BUILD_DIR=$(BUILD_DIR)/sanitize SANITIZE=1 test

ifeq ($(SANITIZE),1)
CXXFLAGS += -fsanitize=address,undefined -fno-omit-frame-pointer
LDFLAGS += -fsanitize=address,undefined -no-pie
endif
