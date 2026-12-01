CC := gcc
CPPFLAGS := -Isrc
CFLAGS := -std=c11 -O2 -g -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -MMD -MP
BUILD_DIR := build
OBJ_DIR := $(BUILD_DIR)/obj-c

ifeq ($(OS),Windows_NT)
SHELL := cmd.exe
PYTHON ?= python
EXE := .exe
LDFLAGS := -static
LDLIBS := -lshell32
MAKE_DIRECTORY = mkdir "$(subst /,\,$@)"
else
PYTHON ?= python3
LDLIBS := -lm
MAKE_DIRECTORY = mkdir -p "$@"
endif

TARGET := $(BUILD_DIR)/reqviz$(EXE)
TEST_TARGET := $(BUILD_DIR)/core_tests$(EXE)

SOURCES := \
	src/main.c \
	src/common.c \
	src/input.c \
	src/validator.c \
	src/path.c \
	src/system_graph.c \
	src/requirement_graph.c \
	src/dot_writer.c
OBJECTS := $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(SOURCES))
TEST_OBJECTS := $(OBJ_DIR)/core_tests.o $(filter-out $(OBJ_DIR)/main.o,$(OBJECTS))
DEPS := $(sort $(OBJECTS:.o=.d) $(TEST_OBJECTS:.o=.d))

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(OBJECTS) Makefile
	$(CC) $(LDFLAGS) $(OBJECTS) $(LDLIBS) -o "$@"

$(OBJ_DIR)/%.o: src/%.c | $(OBJ_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c "$<" -o "$@"

$(OBJ_DIR)/core_tests.o: tests/core_tests.c | $(OBJ_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c "$<" -o "$@"

$(TEST_TARGET): $(TEST_OBJECTS) Makefile
	$(CC) $(LDFLAGS) $(TEST_OBJECTS) $(LDLIBS) -o "$@"

$(BUILD_DIR):
	$(MAKE_DIRECTORY)

$(OBJ_DIR): | $(BUILD_DIR)
	$(MAKE_DIRECTORY)

test: all $(TEST_TARGET)
	"$(TEST_TARGET)"
	$(PYTHON) tests/test_cli.py --exe "$(TARGET)"

clean:
	$(PYTHON) -c "from pathlib import Path; import shutil; root=Path.cwd().resolve(); target=Path('build').resolve(); assert target.parent == root; shutil.rmtree(target) if target.exists() else None"

-include $(DEPS)
