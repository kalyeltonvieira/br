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

## Sem promessas de recursos incompletos

O compilador BRC1, JIT, generators com suspensão/retomada real, GUI
multiplataforma e provedores de IA continuam sendo frentes separadas. A presença
de arquivos ou interfaces desses recursos não significa que estejam concluídos
ou integrados ao caminho principal de execução.

## Testes nativos

`runtime/tests/fase1_nativa.br` valida o caminho C++ para:

- Funções e retorno antecipado.
- Classes, construtores, métodos e herança.
- Importação de módulo e chamada de função exportada.
- Tarefas e `aguarde`.
- `contexto` com encerramento mesmo diante de erro.
- Execução paralela com coleta de resultados.

