# Runtime Nativo BR

Este diretório contém o runtime oficial em C++17. O comando `br` deve executar
programas pelo runtime compilado; o interpretador Python da raiz é mantido apenas
para compatibilidade, diagnóstico e ferramentas legadas durante a migração.

## Construção

Linux:
```sh
make build
make test
```

Windows (MinGW-w64/MSYS2):
```bat
build.bat
bin\br.exe runtime\tests\fase1_nativa.br
```

Também é possível usar `python build.py` apenas como ferramenta de compilação.
O executável gerado não importa nem inicia Python.

No Windows, o executável é gerado em `bin/br.exe`. O lançador `br.bat` não
recorre mais ao interpretador Python quando o executável nativo está ausente:
ele informa como compilar e termina com erro.

## Núcleo do runtime

O pipeline de execução em C++ é:

```text
fonte .br → LexerBR → ParserBR → AST → VMBR → serviços nativos
```

O runtime implementa valores nativos, escopos, funções, classes, módulos,
controle de fluxo, acesso a arquivos e rede. A Fase 1 também consolida:

- Retorno antecipado de funções com propagação correta por blocos e laços.
- Verificação de quantidade de argumentos em funções e métodos BR.
- Instâncias de classes com propriedades compartilhadas e herança de métodos.
- Importação com AST mantida viva, ambiente de módulo e cache de carregamento.
- Tarefas assíncronas retornando um valor de tarefa e consumidas por `aguarde`.
- Blocos `contexto` com protocolo opcional `entrar()` / `sair()`.
- Execução paralela com escopos isolados e coleta dos resultados.

JIT, GC, memory pool, inline cache e especialização de tipos **não são carregados
pelo executável oficial nesta fase**: os headers e interfaces existentes ainda
não formam um conjunto compilável e integrado. Eles permanecem fora do alvo do
runtime até serem corrigidos e validados separadamente.

## Compilador e bytecode BRC1

Compile um arquivo usando exatamente o mesmo lexer e parser C++ usados pelo
runtime interpretado:

```bat
bin\\br.exe compilar programa.br -o programa.brc
bin\\br.exe programa.brc
```

Linux:

```sh
./bin/br compilar programa.br -o programa.brc
./bin/br programa.brc
```

O formato BRC1 v1.1 tem assinatura, versão, tamanho do payload e checksum FNV-1a.
Campos numéricos são serializados em big-endian; a VM valida limites, constantes,
opcodes e destinos de salto antes de executar. O leitor continua aceitando arquivos
BRC1 v1.0 da Fase 2 e carrega a seção de metadados de classes da v1.1.

Para testes automatizados sem os banners do lançador, use `br --quiet arquivo`.
O subconjunto do compilador é intencionalmente menor que o interpretador; recursos
não suportados são rejeitados com diagnóstico em vez de serem simulados.

## Sem promessas de recursos incompletos

O compilador e a VM BRC1 fazem parte do executável oficial. A Fase 3 compila a
partir da AST do runtime:

- Funções com parâmetros, retorno e chamadas diretas.
- Variáveis, operações, comparações, condicionais e laços.
- Listas e registros literais, indexação de listas e leitura de propriedades.
- Classes, construtores, métodos de instância, campos via `isto` e herança.
- Métodos nativos de leitura para listas, registros e texto.
- Validação do bytecode e compatibilidade de leitura com arquivos BRC1 v1.0.

O subconjunto ainda não cobre importação/módulos no bytecode, tarefas/async,
contexto, exceções, generators, comprehensions ou atribuição mutável de campos
em registros. Quando encontra uma construção não implementada, o compilador
indica a linha e interrompe a compilação; não gera bytecode parcial.

## Testes nativos

`runtime/tests/fase1_nativa.br` valida o runtime C++; `runtime/tests/fase3_objetos.br`
valida a equivalência `.br`/`.brc` para objetos e coleções. O caminho C++ também valida:

- Funções e retorno antecipado.
- Classes, construtores, métodos e herança.
- Importação de módulo e chamada de função exportada.
- Tarefas e `aguarde`.
- `contexto` com encerramento mesmo diante de erro.
- Execução paralela com coleta de resultados.

