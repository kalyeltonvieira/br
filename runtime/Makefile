# Runtime C++ nativo da Linguagem BR.
# Execute dentro de runtime/ ou use: make -C runtime build

CXX ?= g++
ROOT := ..
OUT_DIR := $(ROOT)/bin
OBJ_DIR := $(ROOT)/build/runtime
TARGET := $(OUT_DIR)/br$(if $(filter Windows_NT,$(OS)),.exe,)

CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra
CPPFLAGS += -Iinclude
LDLIBS += -lsqlite3

ifeq ($(OS),Windows_NT)
    LDLIBS += -lws2_32 -luser32 -lgdi32
else
    CXXFLAGS += -pthread
    LDLIBS += -pthread
endif

# sqlite_servico.cpp é incluído textualmente por main.cpp.
# Os módulos JIT/GC continuam no repositório, mas não integram este build
# até que suas interfaces e testes estejam estabilizadas.
SOURCES := \
    src/main.cpp \
    src/servico_arquivo.cpp \
    src/servico_rede.cpp \
    src/servico_gui.cpp

OBJECTS := $(patsubst src/%.cpp,$(OBJ_DIR)/%.o,$(SOURCES))

.PHONY: all build clean test help
all: build

build: $(TARGET)

$(TARGET): $(OBJECTS) | $(OUT_DIR)
	$(CXX) $(OBJECTS) -o $@ $(LDLIBS)
	@echo "Runtime nativo BR criado em $(TARGET)"

$(OBJ_DIR)/%.o: src/%.cpp
	@mkdir -p $(OBJ_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

$(OUT_DIR):
	@mkdir -p $(OUT_DIR)

test: build
	$(TARGET) runtime/tests/fase1_nativa.br

clean:
	@rm -rf $(OBJ_DIR) $(TARGET)

help:
	@echo "make build  - compila o runtime C++ nativo"
	@echo "make test   - executa o teste nativo da Fase 1"
	@echo "make clean  - remove os artefatos gerados"
