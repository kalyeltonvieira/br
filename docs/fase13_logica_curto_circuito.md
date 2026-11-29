# Fase 13 — operadores lógicos e curto-circuito

## Objetivo

Alinhar a semântica dos operadores lógicos nas três camadas do runtime:
lexer/parser, interpretador e compilador/VM BRC1.

## Sintaxe

A linguagem oferece:

- `não expressao` (também aceita `nao`): negação lógica unária.
- `esquerda e direita`: conjunção lógica.
- `esquerda ou direita`: disjunção lógica.

A precedência é, da maior para a menor:

1. `nao` (unário);
2. comparações e operações aritméticas;
3. `e`;
4. `ou`.

Parênteses podem alterar a ordem de avaliação.

## Curto-circuito

Os operadores não avaliam o segundo operando quando o resultado já está
determinado:

- `falso e expressao` resulta em `falso` sem executar `expressao`.
- `verdadeiro ou expressao` resulta em `verdadeiro` sem executar `expressao`.

Os resultados de `e` e `ou` são sempre booleanos. Quando necessário,
operandos não booleanos são convertidos pela regra de verdade já usada pelo
runtime.

## Implementação BRC1

O interpretador avalia o segundo operando somente depois de verificar o primeiro.
O compilador BRC1 produz desvios condicionais (`BC_JUMP_FALSE`) para preservar
o mesmo comportamento no bytecode; não usa uma operação binária que avalia os
dois lados antecipadamente.

## Testes

`runtime/tests/fase13_logica_curto_circuito.br` cobre operadores, precedência,
parênteses, normalização booleana e os dois caminhos de curto-circuito usando
divisão por zero no lado que não deve ser avaliado.

O CI executa a suíte no interpretador e no BRC1 em Linux e Windows/MinGW e
compara a saída integral.
