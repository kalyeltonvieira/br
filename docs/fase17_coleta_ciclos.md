# Fase 17 — Coleta de ciclos de closures

## Objetivo

Evitar que uma função interna e o ambiente que ela captura permaneçam alocados
indefinidamente quando só se referenciam entre si.

## Uso

A função nativa `coletar_lixo()` solicita uma coleta:

```br
função criar_ciclo
    função elo
        devolva elo
    fim
fim

criar_ciclo()
quantidade é coletar_lixo()
mostre quantidade
```

A função devolve a quantidade de objetos de closure cujo ambiente capturado foi
desanexado pelo ciclo de coleta. Ela pode devolver zero quando não houver ciclos
sem raízes ou quando a coleta for adiada por trabalho concorrente.

## Política de alcance

O coletor diferencia referências internas dos ambientes capturados e referências
externas. Referências em variáveis globais, valores retornados, listas, registros,
instâncias, classes e módulos podem manter uma closure viva. A partir dessas
raízes, o coletor preserva também as closures alcançáveis dentro do mesmo grupo
de ambientes.

Quando um grupo não possui referências externas, o coletor remove as ligações
de captura das closures não alcançáveis. Isso rompe o ciclo
`closure → ambiente capturado → closure` e permite que o `shared_ptr` libere os
objetos normalmente.

## Integração e segurança

A implementação é compartilhada pelo interpretador C++ e pela VM BRC1.

A coleta pode ser solicitada explicitamente por `coletar_lixo()`. Ela também é
tentada no fim da execução principal, durante a liberação do runtime
interpretado e quando o último worker termina. Enquanto tarefas, geradores ou
callbacks registrados como workers estiverem executando, a coleta retorna sem
varrer os ambientes; isso evita percorrer mapas capturados durante mutações
concorrentes.

A Fase 17 não altera o formato de bytecode: o BRC1 permanece na versão 1.8 e
mantém a compatibilidade de leitura já existente.

## Limites

Este é um coletor de ciclos de closures, não um coletor geral de lixo. Ciclos
arbitrários entre outros objetos compartilhados — por exemplo, uma instância que
armazena uma referência a si própria — ainda não são coletados. Também não há
compactação do heap nem movimentação de objetos.

## Testes

`runtime/tests/fase17_coleta_ciclos.br` valida:

- ciclo direto de uma função interna;
- ciclo cuja referência também aparece dentro de uma lista;
- preservação de uma closure que continua guardada numa variável global;
- coleta do ambiente depois que a última referência externa é removida;
- equivalência de comportamento entre fonte interpretada e BRC1.

O workflow `BR CI` executa o teste em Linux e Windows/MinGW.
