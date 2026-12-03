# Fase 25 — Grafemas Unicode e iteração de texto

A Fase 25 amplia a semântica de texto do runtime nativo.

## Unidades de texto

- `texto.tamanho` e `texto.comprimento`: número de grafemas reconhecidos.
- `texto.pontos_codigo`: número de pontos de código Unicode.
- `texto.bytes`: número de bytes UTF-8.
- `texto.vazio`: informa se o texto está vazio.
- Índices, fatias e atribuições por fatia de texto usam os limites de grafemas.
- `para cada item em texto` produz um grafema por iteração.

A segmentação trata combinações comuns de marcas diacríticas, Hangul, sinais de espaçamento, controles CR/LF, modificadores de emoji, pares de indicadores regionais e sequências pictográficas ligadas por ZWJ. A tabela de propriedades está incorporada ao runtime C++ e não adiciona uma dependência Python ou de biblioteca externa.

## Limites conhecidos

A implementação cobre regras frequentes de grafemas estendidos, mas ainda não declara conformidade integral com todas as tabelas e versões do Unicode UAX #29. Comparação e busca de texto continuam exatas sobre a sequência UTF-8: não aplicam normalização canônica NFC/NFD. Portanto, um caractere pré-composto e a sequência visualmente equivalente formada por letra + marca combinante ainda podem comparar como diferentes.
