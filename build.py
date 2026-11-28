#!/usr/bin/env python3
"""Build multiplataforma do runtime C++ nativo da Linguagem BR.

Python é usado somente como ferramenta de build; o executável gerado não
depende do interpretador Python para executar programas .br.
"""
from __future__ import annotations

import os
import platform
import shutil
import subprocess
import sys
from pathlib import Path


def executar(comando: list[str], raiz: Path) -> None:
    print("+", " ".join(comando), flush=True)
    resultado = subprocess.run(comando, cwd=raiz, text=True)
    if resultado.returncode:
        raise subprocess.CalledProcessError(resultado.returncode, comando)


def main() -> int:
    raiz = Path(__file__).resolve().parent
    compilador = shutil.which("g++")
    if not compilador:
        print("ERRO: g++ não encontrado. Instale GCC/MinGW-w64.", file=sys.stderr)
        return 9009

    origem = raiz / "runtime" / "src"
    include = raiz / "runtime" / "include"
    objetos_dir = raiz / "build" / "runtime"
    saida_dir = raiz / "bin"
    objetos_dir.mkdir(parents=True, exist_ok=True)
    saida_dir.mkdir(parents=True, exist_ok=True)

    fontes = [
        "main.cpp",
        "servico_arquivo.cpp",
        "servico_rede.cpp",
        "servico_gui.cpp",
    ]
    flags = ["-std=c++17", "-O2", "-Wall", "-Wextra", f"-I{include}"]
    objetos: list[Path] = []

    for nome in fontes:
        fonte = origem / nome
        if not fonte.is_file():
            print(f"ERRO: fonte não encontrada: {fonte}", file=sys.stderr)
            return 1
        objeto = objetos_dir / f"{Path(nome).stem}.o"
        executar([compilador, *flags, "-c", str(fonte), "-o", str(objeto)], raiz)
        objetos.append(objeto)

    windows = platform.system() == "Windows"
    executavel = saida_dir / ("br.exe" if windows else "br")
    comando_link = [compilador, *(str(p) for p in objetos), "-o", str(executavel)]
    if windows:
        comando_link += ["-lws2_32", "-luser32", "-lgdi32"]
    else:
        comando_link += ["-pthread"]
    executar(comando_link, raiz)

    print(f"Runtime C++ nativo criado: {executavel}")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except subprocess.CalledProcessError as exc:
        print(f"ERRO: comando terminou com código {exc.returncode}", file=sys.stderr)
        raise SystemExit(exc.returncode)
