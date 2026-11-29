# Fase 15 — geradores preguiçosos

## Sintaxe

```br
função sequencia recebendo inicio
    mostre "produtor iniciou"
    devolva yield inicio
    mostre "produtor retomou"
    devolva yield inicio + 1
fim

itens é sequencia(40)
# A chamada acima não executa o corpo da função.
para cada item em itens
    mostre item
fim
```

Uma função que contém `yield` devolve um valor do tipo `gerador`. A primeira
iteração inicia o produtor; cada `yield` publica exatamente um valor e suspende
a execução. O produtor só continua quando a próxima leitura é solicitada.

## Implementação

- O estado do gerador contém o valor atual, condição de espera, erro terminal e estado de cancelamento.
- A thread produtora é criada sob demanda, na primeira chamada interna de avanço.
- O produtor aguarda o consumidor em cada `yield`; não executa o trecho seguinte enquanto o corpo do laço processa o item atual.
- O interpretador e a VM BRC1 consomem listas e geradores com a mesma construção `para cada`.
- Interromper o laço enquanto o gerador está suspenso sinaliza cancelamento e aguarda o encerramento da thread.
- O bytecode foi atualizado para BRC1 v1.7 com um opcode dedicado à próxima posição do iterador. O leitor mantém compatibilidade com versões anteriores.

## Limites conhecidos

Cada gerador efetivamente consumido usa uma thread de trabalho dedicada. Esta fase
não implementa scheduler cooperativo, método público de avanço manual ou closures.
Geradores não são convertidos automaticamente em listas e não suportam indexação
aleatória.

## Validação

`runtime/tests/fase15_geradores_lazy.br` verifica início adiado, sequência
produtor/consumidor, retomada após `yield`, interrupção antecipada e equivalência
de saída entre interpretador e BRC1. O workflow executa o teste em Linux e
Windows/MinGW.
