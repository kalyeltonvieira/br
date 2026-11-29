# Fase 14 — interpolação dinâmica de strings

## Objetivo

Corrigir a lacuna em que o lexer reconhecia uma string com `${...}`, mas o
parser preservava a expressão como texto literal. A partir desta fase, cada
interpolação é uma expressão real da linguagem BR.

## Sintaxe

```br
nome = "Kalyelton"
idade = 20
mensagem = "Olá, ${nome}! Você tem ${idade} anos."
mostre mensagem

total = 7
mostre "Resultado: ${total + 5}"
```

A expressão entre chaves usa a gramática normal da BR: identificadores,
operações aritméticas, comparações, expressões lógicas e chamadas suportadas
pelo runtime. A expressão é avaliada uma vez, no momento em que a string é
criada. Alterar a variável depois não modifica a string já produzida.

## Implementação

- O parser cria um nó AST próprio para strings interpoladas.
- Trechos literais e expressões ficam separados na AST.
- O interpretador avalia os filhos em ordem e concatena suas representações.
- O compilador BRC1 emite a expressão de cada trecho e concatena os resultados
  pela operação de soma textual da VM.
- O teste compara a saída do interpretador e do BRC1 no CI Linux e Windows/MinGW.

## Limite desta fase

Esta implementação não transforma `yield` em gerador preguiçoso e não adiciona
closures nem expande decorators no BRC1. Esses pontos continuam explicitamente
fora desta entrega, em vez de serem tratados como recursos concluídos.

## Teste

`runtime/tests/fase14_interpolacao_dinamica.br`
