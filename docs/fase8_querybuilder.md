# Fase 8 — Construtor de consultas estruturadas

## Objetivo

Completar o módulo padrão `querybuilder` com uma API para construir SELECTs
com filtros, joins e paginação sem interpolar valores de usuário no SQL.

## API BR

```br
importar "../lib/querybuilder" como consulta

q é consulta.nova("usuarios")
q é consulta.filtrar(q, {idade: {operador: "maior_igual", valor: 18}})
q é consulta.ordenar(q, "idade", "DESC")
q é consulta.limitar(q, 20)
linhas é consulta.executar(q, "dados.sqlite")
```

O builder mantém um registro BR com tabela, alias, campos, filtros, junções,
agrupamento, ordenação, limite, deslocamento e DISTINCT.

## Operadores de filtro

`igual`, `diferente`, `maior`, `maior_igual`, `menor`, `menor_igual`,
`como`, `nao_como`, `em`, `nao_em`, `entre`, `nulo`, `nao_nulo`.
Os filtros são ligados por AND por padrão ou OR quando a consulta usa `OU`.

## Segurança

- Identificadores são divididos por ponto e citados individualmente.
- Alias e direção de ordenação são validados/citados.
- Valores, listas, limites e deslocamentos usam parâmetros SQLite vinculados.
- Junções permitem somente INNER e LEFT, com identificadores nos dois lados do ON.
- Atualização/remoção não fazem parte deste builder de leitura; usam os helpers
  CRUD com filtros da Fase 7 e recusam filtros vazios.

## Validação

`runtime/tests/fase8_querybuilder.br` cobre filtros, operadores, combinação E/OU,
NULL, IN, BETWEEN, LIKE, joins, aliases, DISTINCT, GROUP BY, paginação e uma
string de tentativa de injeção tratada como dado. O workflow executa em Linux e
Windows no interpretador e no BRC1, comparando as saídas.
