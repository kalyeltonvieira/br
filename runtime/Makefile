# Runtime C++ nativo da Linguagem BR.
# Execute dentro de runtime/ ou use: make -C runtime build

CXX ?= g++
ROOT := ..
OUT_DIR := $(ROOT)/bin
OBJ_DIR := $(ROOT)/build/runtime
TARGET := $(OUT_DIR)/br$(if $(filter Windows_NT,$(OS)),.exe,)

CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra
CPPFLAGS += -Iinclude
LDLIBS +=

ifeq ($(OS),Windows_NT)
    LDLIBS += -lws2_32 -luser32 -lgdi32
else
    CXXFLAGS += -pthread
    LDLIBS += -pthread
endif

# sqlite_servico.cpp é incluído pelo main.cpp por compatibilidade com a
# implementação embutida existente; não deve ser compilado como outra unidade.
SOURCES := \
    src/main.cpp \
    src/servico_arquivo.cpp \
    src/servico_rede.cpp \
    src/servico_gui.cpp \
    src/jit_compiler.cpp \
    src/garbage_collector.cpp \
    src/memory_pool.cpp \
    src/string_pool.cpp \
    src/jit_optimizing.cpp \
    src/inline_cache.cpp \
    src/type_specialization.cpp \
    src/compilation_cache.cpp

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
