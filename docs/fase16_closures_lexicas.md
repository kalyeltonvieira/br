# Fase 16 — Closures léxicas

## Objetivo

Uma função declarada dentro de outra função deve continuar acessando as variáveis
do ambiente em que foi criada, mesmo depois que a função externa terminar.

## Sintaxe

```br
função criar_contador recebendo inicio
    atual é inicio

    função proximo
        atual é atual + 1
        devolva atual
    fim

    devolva proximo
fim

contador é criar_contador(10)
mostre contador()
mostre contador()
```

A saída é:

```text
11
12
```

## Semântica implementada

- A função interna captura o ambiente léxico ativo no momento de sua declaração.
- A captura sobrevive ao retorno da função externa.
- O ambiente é compartilhado entre closures criadas no mesmo escopo. Uma closure
  pode atualizar uma variável e outra closure pode observar a atualização.
- Cada invocação de uma fábrica de closures produz um ambiente independente.
- Closures podem ser retornadas, armazenadas em variáveis ou listas e invocadas
  como valores.
- Chamadas por nome verificam o valor léxico disponível antes de recorrer a
  funções globais ou nativas, respeitando o sombreamento do escopo.

## Implementação

O interpretador mantém a referência ao ambiente capturado em cada função interna
e restaura esse ambiente durante a chamada. As atualizações de variáveis capturadas
são preservadas no ambiente compartilhado.

O BRC1 v1.8 adiciona instruções de criação e chamada indireta de closures. A VM
mantém os mapas de escopo capturados por referência compartilhada e consulta esses
ambientes ao resolver chamadas. O leitor BRC1 continua aceitando bytecode das
versões anteriores.

## Limitação conhecida

Ainda não há coletor de ciclos de referências. Uma closure armazenada no próprio
ambiente que captura pode formar um ciclo de propriedade e manter esse ambiente
alocado até o encerramento do processo.

## Testes

`runtime/tests/fase16_closures_lexicas.br` cobre:

- duas closures compartilhando a mesma variável mutável;
- persistência do ambiente após o retorno da função externa;
- isolamento entre instâncias da fábrica;
- retorno de closures que recebem argumentos;
- equivalência da saída no interpretador e no BRC1.

O workflow `BR CI` executa o teste nos jobs Linux e Windows/MinGW.
