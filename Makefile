CXX := g++
PYTHON ?= python
CPPFLAGS := -Isrc
CXXFLAGS := -std=c++11 -O2 -g -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -MMD -MP
BUILD_DIR := build
TARGET := $(BUILD_DIR)/reqviz.exe
TEST_TARGET := $(BUILD_DIR)/core_tests.exe
LDFLAGS := -static-libstdc++ -static-libgcc
LDLIBS := -lshell32

SOURCES := \
	src/main.cpp \
	src/input.cpp \
	src/validator.cpp \
	src/path.cpp \
	src/system_graph.cpp \
	src/requirement_graph.cpp \
	src/dot_writer.cpp
OBJECTS := $(patsubst src/%.cpp,$(BUILD_DIR)/%.o,$(SOURCES))
TEST_OBJECTS := $(BUILD_DIR)/core_tests.o \
	$(addprefix $(BUILD_DIR)/,input.o path.o system_graph.o requirement_graph.o)
DEPS := $(sort $(OBJECTS:.o=.d) $(TEST_OBJECTS:.o=.d))

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(OBJECTS)
	$(CXX) $(OBJECTS) $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD_DIR)/%.o: src/%.cpp | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/core_tests.o: tests/core_tests.cpp | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

$(TEST_TARGET): $(TEST_OBJECTS)
	$(CXX) $(TEST_OBJECTS) $(LDFLAGS) -o $@

$(BUILD_DIR):
	mkdir "$(subst /,\,$(BUILD_DIR))"

test: all $(TEST_TARGET)
	$(TEST_TARGET)
	$(PYTHON) tests/test_cli.py --exe "$(TARGET)"

clean:
	$(PYTHON) -c "from pathlib import Path; import shutil; root=Path.cwd().resolve(); target=Path('build').resolve(); assert target.parent == root; shutil.rmtree(target) if target.exists() else None"

-include $(DEPS)
