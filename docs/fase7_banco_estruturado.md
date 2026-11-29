# Fase 7 — API de dados estruturados da BR

## Objetivo

Evoluir o SQLite nativo da Fase 6 de uma interface centrada em texto/JSON para
uma API que devolve valores BR reais e torna o CRUD comum seguro por padrão.

## Resultados estruturados

`sqlite_linhas(sql, banco, parametros)` devolve uma lista de registros BR.
Tipos SQLite são convertidos assim:

| SQLite | BR |
| --- | --- |
| NULL | `nulo` |
| INTEGER | inteiro |
| FLOAT | decimal |
| TEXT | texto |
| BLOB | texto hexadecimal `0x...` |

Nomes de colunas duplicados recebem sufixos numéricos determinísticos.
`sqlite_primeiro` e `sqlite_valor` são atalhos para primeira linha e primeira
célula. `sqlite_resultado` fornece status, erro, nomes de colunas, linhas,
quantidade, linhas afetadas e último ID em um registro BR.

## CRUD parametrizado

Os filtros são registros, por exemplo:

```br
registros é sqlite_selecionar("usuarios", {cidade: "Ourilândia", ativo: 1}, banco)
```

Cada chave do registro vira um identificador SQL citado; cada valor não nulo
vira um parâmetro vinculado. Os filtros são unidos por `AND`; valores `nulo`
usam `IS NULL`. Assim, um valor como `"' OR 1=1 --"` continua sendo dado e
não altera a estrutura da consulta.

`sqlite_atualizar` e `sqlite_remover` exigem filtros não vazios. Essa proteção
não substitui permissões no banco, mas reduz o risco de uma chamada acidental
afetar uma tabela inteira. SQL explícito continua disponível para operações
deliberadas e consultas avançadas.

## Biblioteca padrão

- `runtime/lib/sqlite.br`: interface idiomática para consultas, resultados,
  CRUD, migrações, integridade e fechamento.
- `runtime/lib/orm.br`: funções `todos`, `primeiro`, `contar`, `existe`,
  `inserir`, `atualizar` e `remover`, usando os filtros seguros.

## Validação

`runtime/tests/fase7_sqlite_estruturado.br` valida conversão de tipos, NULL,
registros retornados, metadados, valores contendo aspas, tentativas de injeção
como dado, filtros vinculados, CRUD seguro e uso do ORM. O workflow executa o
teste tanto no interpretador quanto no bytecode BRC1, nos runtimes Linux e
Windows/MinGW.
