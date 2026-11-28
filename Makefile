# Build oficial da Linguagem BR: runtime C++.
# O interpretador Python permanece apenas para compatibilidade e ferramentas legadas.

.PHONY: all build runtime-build run test clean help

all: build

build: runtime-build

runtime-build:
	$(MAKE) -C runtime build

run: runtime-build
	@if [ -z "$(ARQUIVO)" ]; then echo "Use make run ARQUIVO=programa.br"; exit 1; fi
	./bin/br "$(ARQUIVO)"

test: runtime-build
	./bin/br runtime/tests/fase1_nativa.br

clean:
	$(MAKE) -C runtime clean

help:
	@echo "make build  - compila o runtime nativo C++"
	@echo "make run ARQUIVO=programa.br - executa um programa pelo runtime nativo"
	@echo "make test   - executa os testes nativos"
	@echo "make clean  - remove os artefatos de compilação"
