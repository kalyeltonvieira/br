# Build oficial da Linguagem BR: runtime C++ nativo.
# O interpretador Python permanece apenas para compatibilidade e ferramentas legadas.

.PHONY: all build runtime-build run test clean help

all: build

build: runtime-build

ifeq ($(OS),Windows_NT)
runtime-build:
	cmd /c build.bat

run: runtime-build
	@if not defined ARQUIVO (echo Use make run ARQUIVO=programa.br & exit /b 1)
	bin\br.exe "$(ARQUIVO)"

test: runtime-build
	bin\br.exe runtime\tests\fase1_nativa.br

clean:
	@if exist build\runtime rmdir /s /q build\runtime
	@if exist bin\br.exe del /q bin\br.exe
else
runtime-build:
	$(MAKE) -C runtime build

run: runtime-build
	@if [ -z "$(ARQUIVO)" ]; then echo "Use make run ARQUIVO=programa.br"; exit 1; fi
	./bin/br "$(ARQUIVO)"

test: runtime-build
	./bin/br runtime/tests/fase1_nativa.br

clean:
	$(MAKE) -C runtime clean
endif

help:
	@echo "make build  - compila o runtime nativo C++"
	@echo "make run ARQUIVO=programa.br - executa um programa pelo runtime nativo"
	@echo "make test   - executa os testes nativos"
	@echo "make clean  - remove os artefatos de compilação"
