# Relatório de benchmark nativo — BR 3.0.0

**Data:** 03/12/2026  
**Runtime avaliado:** BR 3.0.0 (C++ nativo)  
**Compilador:** GCC 16.2.0 / MSYS2 MinGW-w64  
**Build do runtime:** C++17, `-O2 -Wall -Wextra`

## Ambiente

- Windows 10 Pro 64-bit (build 19041)
- Intel Xeon E5-2670 v3 @ 2.30 GHz
- 12 núcleos físicos / 24 processadores lógicos
- 15,91 GB de RAM visível ao sistema

## Carga comparada

Cada processo executa a mesma carga observável e deve produzir os mesmos checksums:

1. 300.000 incrementos aritméticos.
2. 50.000 chamadas de uma função de incremento.
3. Criação de 250 registros com dois campos (`valor` e `etiqueta`) e inserção em uma lista.

O baseline C++ usa uma função não inline e um vetor de mapas STL com os mesmos dois campos. A representação interna não é idêntica à de BR, portanto a comparação de C++ serve como referência de custo nativo, não como equivalência perfeita de implementação.

## Metodologia

- Um aquecimento por modo, descartado.
- Sete rodadas medidas por modo.
- Medição de parede do lançamento até o encerramento do processo, incluindo inicialização do executável e carregamento/análise do programa.
- Pico de working set aproximado por amostragem do processo a cada 5 ms.
- CPU time obtido pelo contador de processo do Windows.
- Todos os processos tiveram código de saída 0 e os três checksums esperados.
- O CSV contém as sete amostras individuais: `resultados_native.csv`.

## Resultados — medianas

| Modo | Tempo de parede | CPU reportada | Pico de RAM amostrado |
|---|---:|---:|---:|
| BR interpretado | 1.083,614 ms | 1.062,5 ms | 6,05 MB |
| BRC1 bytecode | 578,950 ms | 546,875 ms | 6,07 MB |
| C++ `-O2` | 30,715 ms | abaixo da resolução confiável | 1,92 MB |

### Diferenças observadas

- BRC1 foi **1,87× mais rápido** que a execução interpretada nesta carga.
- BR interpretado levou **35,28×** o tempo do baseline C++.
- BRC1 levou **18,85×** o tempo do baseline C++.
- O working set amostrado de BR/BRC1 ficou em torno de **3,15×** o do baseline C++.

O contador de CPU do Windows quantizou o tempo do executável C++ muito rápido em 0–15,625 ms. Esse valor não representa ausência de consumo de CPU; por isso, a comparação principal usa tempo de parede. O working set é uma estimativa por amostragem de 5 ms, não um pico exato do kernel.

## Conclusões

1. **BRC1 reduz uma parte importante do custo do interpretador**, mas ainda mantém overhead substancial frente ao código C++ otimizado.
2. **O custo da execução e da representação de valores é o foco principal**: o runtime ainda utiliza valores dinâmicos, mapas e dispatch de VM.
3. **O JIT, a especialização de tipos e um GC geral não estão ativos no executável atual.** A saída de `br --stats` informa explicitamente que JIT, GC e especialização permanecem desativados até integração e testes próprios.
4. O módulo `runtime/lib/performance/performance.br` ainda é um placeholder: as funções `tempo`, `benchmark` e `memoria` retornam zero. Não deve ser usado para medir o runtime até receber implementação nativa.
5. Um ensaio preliminar com 5.000 registros não terminou dentro da janela prática e foi interrompido após o processo acumular mais de 26 s de CPU. Esse ensaio **não é um resultado final**, mas aponta a necessidade de investigar crescimento de listas, cópia de valores e inserção de registros sob carga.

## Próximas prioridades técnicas

1. Perfilar append de listas e mutação de registros; verificar cópias profundas acidentais de `Valor` e realocações.
2. Adicionar contadores nativos de alocação, cópia de `Valor`, dispatch de opcode e tempo por função.
3. Implementar um benchmark de escalabilidade em tamanhos 100, 250, 500, 1.000 e 5.000, isolando cada operação.
4. Integrar otimizações apenas depois de medir: cache de chamadas, especialização de tipos e JIT real.
5. Implementar uma API nativa de tempo/memória para que programas BR possam se autoavaliar sem depender do módulo placeholder.

## Reprodução

No PowerShell:

```powershell
Set-Location D:\br
.\benchmarks\run_native_benchmarks.ps1 -Repeticoes 7
```

Artefatos:
- `native_runtime_benchmark.br` — carga BR usada em fonte e bytecode.
- `native_cpp_baseline.cpp` — baseline C++ compilado com `-O2`.
- `run_native_benchmarks.ps1` — harness nativo/PowerShell com checksums, tempo, CPU e RAM.
- `resultados_native.csv` — amostras individuais da coleta.

## Atualização — otimização de transferências na VM BRC1

**Data:** 03/12/2026  
**Estado:** compilada e validada

### Alterações no runtime/src/main.cpp

- VMBRC1::pop transfere o valor do topo da pilha com std::move, em vez de copiar a coleção e depois removê-la.
- A função local push recebe o valor por valor e move-o para a pilha: lvalues mantêm uma cópia semântica; temporários são transferidos.
- BC_HALT transfere o valor final da pilha no retorno.
- BC_SET_PROPERTY_ROOT, BC_SET_INDEX_ROOT e BC_METHOD_ROOT transferem o objeto já mutado para o escopo que o possui.
- BC_METHOD_ROOT também transfere o valor de retorno para a pilha.

Essas alterações não mudam a representação das listas/registros nem tornam atribuições compartilhadas. A cópia de um valor BR continua independente; o movimento ocorre apenas quando a VM consome um valor ou deixa de usar o objeto local depois de gravá-lo de volta.

### Regressão após as alterações

**22 aprovados / 0 falhas.** Os testes cobrem execução .br, compilação e execução BRC1, além dos três casos de rejeição esperada. A saída de fonte e bytecode foi comparada nos 19 casos positivos.

### Benchmark atualizado — medianas de 7 rodadas

| Modo | Antes | Depois |
|---|---:|---:|
| BR interpretado | 1.083,614 ms | 1.073,977 ms |
| BRC1 bytecode | 578,950 ms | 506,550 ms |
| C++ -O2 | 30,715 ms | 29,809 ms |
| Pico RAM BRC1 | 6,07 MB | 5,73 MB |

- O tempo mediano do BRC1 caiu **12,51%** em relação à linha de base anterior.
- O tempo de CPU reportado caiu de 546,875 ms para 468,750 ms (**14,29%**).
- O working set amostrado de BRC1 caiu aproximadamente **5,60%**.
- O BRC1 passou a executar esta carga cerca de **2,12× mais rápido** que o interpretador.
- Ainda fica cerca de **16,99× mais lento** que o baseline C++ nesta carga.

A comparação antes/depois usa a mesma carga de checksums, mesma máquina e mesma metodologia. Os resultados atuais de sete rodadas foram gravados em resultados_native.csv.

### Limitações que permanecem

- O benchmark mistura aritmética, chamadas de função e inserção de registros; ele não mede isoladamente o custo de cada opcode.
- O working set é estimado por amostragem a cada 5 ms.
- O contador de CPU do processo C++ é limitado pela resolução do Windows, por isso não deve ser usado para tirar conclusões sobre esse caso muito curto.
- A VM ainda copia um valor de coleção ao carregar uma variável para preservar semântica de valor. Eliminar esse custo exige um plano explícito de COW/referências ou um caminho seguro de mutação direta; isso permanece como trabalho separado.
- JIT, especialização de tipos e GC geral seguem desativados no executável atual.

## Atualização — preparação segura para Copy-on-Write (COW)

**Data:** 03/12/2026  
**Estado:** testes de semântica adicionados; COW ainda não ativado.

### Novo teste

Arquivo: runtime/tests/fase18_semantica_valor.br

O teste confirma que:
- Copiar uma lista e adicionar elementos à cópia não altera a original.
- Alterar um elemento por índice na cópia não altera a lista original.
- Copiar um registro e alterar propriedades da cópia não altera o registro original.

Validação no runtime atual:
- Compilação BRC1: código 0.
- Execução interpretada: código 0.
- Execução BRC1: código 0.
- Saída de fonte e bytecode idêntica.
- Checksum textual: Fase 18: semantica de valor preservada.

### Bloqueio de arquitetura identificado

O runtime atual armazena listas e registros diretamente em vector/map, logo uma cópia de Valor copia os elementos. O GerenciadorMemoriaBR percorre listas e registros para encontrar closures e possui coletores para ciclos de ambientes de closures do interpretador e do BRC1.

Entretanto, ele ainda não modela explicitamente a identidade e a contagem de propriedade de buffers compartilhados de listas/registros. Introduzir shared_ptr nesses buffers sem atualizar o grafo de coleta poderia criar ciclos de armazenamento que não são contabilizados corretamente.

### Critério para habilitar COW

1. Introduzir armazenamento compartilhado de coleção por trás de uma abstração, sem mudar a semântica observável.
2. Distinguir leitura de mutação; todas as operações que escrevem devem executar detach quando o buffer tiver mais de um proprietário.
3. Ensinar o coletor a percorrer e contabilizar nós de armazenamento compartilhado, inclusive referências a closures dentro de coleções.
4. Testar cópia rasa/profunda observável, aliasing, mutação aninhada, closures dentro de listas/registros e coleta de ciclos.
5. Rodar todos os testes de regressão e o benchmark antes/depois.

Nenhum buffer compartilhado foi introduzido nesta etapa. É uma decisão deliberada de segurança de memória, não uma implementação parcial de COW.


## Implementação — Copy-on-Write seletivo ativo

**Data:** 03/12/2026  
**Estado:** integrado ao Valor e validado no runtime nativo.

### Armazenamento

Novo cabeçalho: runtime/include/colecao_cow.hpp

- CowVector e CowMap usam buffers compartilhados e fazem detach antes de mutações.
- Leituras, iteração e consultas não separam o buffer.
- Listas e registros vazios usam estado nulo, sem criar alocação ou bloco de controle. O armazenamento nasce na primeira escrita.
- Atribuições nativas do runtime foram migradas para mutadores explícitos (definir, push_back, insert, erase, clear, etc.).
- Coleções podem compartilhar buffers apenas quando seus elementos são seguros para compartilhamento: valores escalares ou outras listas/registros também compartilháveis.

### Proteção do coletor de ciclos

Valor::cowCompartilhavel() impede o compartilhamento de buffers que contenham referências gerenciadas, incluindo funções/closures, classes, instâncias, módulos, tarefas e geradores. Ao inserir um valor desse tipo, a coleção torna-se não compartilhável; cópias posteriores duplicam o armazenamento. O mesmo vale recursivamente para listas/registros aninhados.

Essa restrição evita introduzir ciclos de shared_ptr em buffers que o coletor atual não contabiliza. É COW seletivo: coleções com objetos gerenciados ainda fazem cópia profunda do buffer.

### Testes

- runtime/tests/cow_storage_native.cpp: buffers vazios sem alocação, compartilhamento de leitura, detach em primeira escrita, inserção/remoção, mapas, coleções aninhadas e bloqueio de compartilhamento para valores com referência gerenciada. **PASS**.
- runtime/tests/fase18_semantica_valor.br: cópias independentes de listas, registros, listas aninhadas e registros aninhados. Fonte e BRC1: código 0, saída idêntica. **PASS**.
- Fase 17 de coleta de ciclos: interpretador e BRC1 continuaram reportando um ciclo coletado. **PASS**.
- Regressão geral: **23 aprovados / 0 falhas** (20 casos positivos e 3 rejeições esperadas).

### Benchmark geral — após COW

Medianas de 7 rodadas, mesma carga e máquina:

| Modo | Antes do COW | Com COW |
|---|---:|---:|
| BR interpretado | 1.073,977 ms | 983,457 ms |
| BRC1 bytecode | 506,550 ms | 460,596 ms |
| C++ -O2 | 29,809 ms | 30,632 ms |

- Interpretador: redução de aproximadamente **8,43%**.
- BRC1: redução de aproximadamente **9,07%**.
- Pico de working set amostrado: BR 6,11 → 5,64 MB; BRC1 5,73 → 5,76 MB. A variação do BRC1 é pequena e está dentro da natureza aproximada da amostragem de 5 ms; não há evidência de redução de RAM no bytecode.
- BRC1 permanece cerca de **15,03×** atrás do C++ -O2 nessa carga mista.

Amostras completas em resultados_native.csv.

### Microbenchmark dedicado de cópias

Arquivo BR: benchmarks/cow_copy_benchmark.br  
Baseline: benchmarks/cow_copy_baseline.cpp  
Runner: benchmarks/run_cow_copy_benchmark.ps1  
CSV: benchmarks/cow_copy_results.csv

Carga: lista de 4.000 valores, copiada e lida 500 vezes; 7 rodadas medidas após aquecimento.

| Modo | Mediana |
|---|---:|
| BR interpretado com COW | 37,795 ms |
| BRC1 com COW | 36,744 ms |
| C++ simulando cópia profunda do layout antigo | 104,196 ms |

Nesta carga sintética, BRC1 com COW foi aproximadamente **2,84× mais rápido** que a referência C++ de cópia profunda. A referência C++ usa um struct com campos de valor/container e serve para comparar o custo de copiar o vetor inteiro, não para afirmar superioridade geral da linguagem BR.

O working set e o CPU time não foram incluídos neste microbenchmark: a duração é curta demais para a resolução confiável desses contadores no Windows. O CSV registra somente tempo de parede e checksum.

### Limites atuais

- Buffers com closures, instâncias, tarefas, classes, módulos e geradores não são compartilhados; continuam no caminho de cópia profunda.
- COW ainda não é uma otimização geral para qualquer objeto ou estrutura do runtime.
- O coletor de ciclos continua dedicado às closures; não foi substituído por um GC geral.
- JIT e especialização de tipos continuam desativados.
- A otimização não altera o formato do bytecode BRC1.



## Atualização — COW com rastreamento de raízes externas para closures

**Data:** 03/12/2026  
**Estado:** integrado, compilado e validado em interpretador e BRC1.

### O que mudou

O coletor agora reconhece buffers compartilhados de listas e registros como nós de armazenamento do grafo de referências.

Para cada buffer visitado, o rastreador registra:
- Identidade do armazenamento.
- Quantidade atual de proprietários shared_ptr.
- Quantidade de referências encontradas nos ambientes lexicais percorridos.
- Um valor representante para percorrer o conteúdo quando o buffer é considerado uma raiz externa.

Na contagem de referências, o conteúdo de um buffer compartilhado é visitado uma única vez, pois ele contém uma única instância real das referências para closures. Cada wrapper que aponta para esse armazenamento ainda é contado como proprietário distinto.

Se o número de proprietários do buffer superar as referências existentes dentro dos ambientes capturados, o buffer é tratado como raiz externa. As closures contidas nele são marcadas como alcançáveis antes de limpar ambientes cíclicos.

O mesmo mecanismo foi integrado aos dois caminhos:
- Coletor de funções interpretadas (FuncaoBR).
- Coletor de closures BRC1 (ClosureBRC1).

### Política de compartilhamento atual

Passam a poder compartilhar buffers:
- Tipos escalares.
- Listas e registros compostos por valores compartilháveis.
- Referências a funções/closures.
- Classes, módulos e instâncias, cujas referências são percorridas pelo grafo atual.

Tarefas e geradores continuam deliberadamente não compartilháveis. Suas arestas de captura ainda não estão integralmente modeladas pelos dois percursos do coletor; nesses casos, o runtime faz cópia independente do buffer.

### Novo teste de regressão

Arquivo: runtime/tests/fase19_cow_closure_roots.br

O teste cria:
- Uma lista COW com referência a uma closure.
- Uma cópia que compartilha o mesmo buffer.
- Um registro COW com referência à mesma closure.
- Uma cópia do registro que compartilha o buffer.
- Um valor global externo que mantém os dois armazenamentos vivos.

A primeira coleta precisa preservar a closure. Depois de remover as quatro referências globais, a segunda coleta precisa eliminar o ciclo.

Resultado:
- Fonte: PASS.
- Compilação BRC1: PASS.
- Execução BRC1: PASS.

### Regressão geral

**24 aprovados / 0 falhas**:
- 21 cenários positivos, incluindo as fases 17, 18 e 19.
- 3 rejeições negativas esperadas.
- Saídas do interpretador e do BRC1 idênticas nos cenários positivos.

### Benchmark geral após o rastreamento de raízes

Medianas de 7 rodadas:

| Modo | Mediana |
|---|---:|
| BR interpretado | 985,907 ms |
| BRC1 bytecode | 459,143 ms |
| C++ -O2 | 30,674 ms |

Comparação com o benchmark anterior à ativação do COW:
- Interpretador: aproximadamente 8,20% menos tempo.
- BRC1: aproximadamente 9,36% menos tempo.

O custo adicional do rastreamento de identidade dos buffers não anulou o ganho observado no BRC1. A amostragem de memória permanece aproximada (polling de 5 ms).

### Limites ainda explícitos

- Tarefas e geradores continuam sem compartilhamento COW de buffer.
- O coletor continua especializado em ciclos de closures/funções; não é um coletor geral para qualquer objeto.
- Referências internas a tarefas/geradores não foram promovidas para compartilhamento nesta etapa.
- JIT e especialização de tipos continuam desativados.
- Não houve mudança do formato do bytecode BRC1.



## Implementação — rastreamento de tarefas e geradores em buffers COW

**Data:** 03/12/2026  
**Estado:** implementado em interpretador e BRC1; build e regressão aprovados.

### Contextos assíncronos rastreáveis

TarefaBR e GeradorBR agora publicam um callback `rastrearCapturas` para enumerar os valores que mantêm vivos.

O worker e o rastreador compartilham o mesmo contexto de execução, evitando duas cópias independentes dos mesmos valores apenas para fins de contagem.

**Interpretador:** o contexto rastreável contém função chamada, argumentos, ambiente léxico quando não compartilhado pela closure, captura do ambiente, cache de módulos, diretório-base, linha e receptor.

**BRC1:** o contexto contém a VM de execução, bytecode, snapshot de globais, locais e ambientes capturados. O worker e o rastreador acessam esse mesmo contexto.

### Percurso do coletor

Os percursos de FuncaoBR e ClosureBRC1 agora reconhecem:
- TarefaBR e os valores do contexto assíncrono.
- O resultado da tarefa, somente quando o shared_future já está pronto; a coleta nunca espera a tarefa terminar.
- GeradorBR e seus valores capturados.
- O valor atualmente produzido pelo gerador, quando ele já iniciou.
- Identidade e contagem de proprietários de tarefas/geradores para detectar referências externas.
- Raízes de buffers COW usando um conjunto de visitados separado para a fase de marcação. Um buffer percorrido durante a contagem ainda precisa propagar marcação se for raiz externa.

Geradores suspensos mantêm a proteção existente: enquanto o trabalhador está ativo/suspenso no yield, a coleta global é adiada pelo contador de trabalhadores ativos.

### Política de COW

Tarefas e geradores passam a ser compartilháveis somente quando publicam um rastreador. Valores sem rastreador permanecem não compartilháveis e seguem o caminho conservador.

Assim, listas/registros contendo tarefas ou geradores rastreáveis podem compartilhar o buffer, separando-o automaticamente na primeira escrita. A referência para a própria tarefa/gerador continua com a semântica de identidade do objeto.

### Novo teste

Arquivo: runtime/tests/fase20_tarefas_geradores_cow.br

O cenário valida:
- Lista de tarefas copiada e modificada sem alterar o tamanho da original.
- Tarefas que capturam variáveis de uma função externa.
- Coleta explícita antes de aguardar as tarefas; os resultados continuam corretos.
- Lista de geradores copiada e modificada.
- Geradores com closure léxica suspensos em yield, coleta antes do consumo e execução correta em ambas as cópias.
- Liberação das listas e nova chamada ao coletor.

Resultados: interpretador PASS; compilação BRC1 PASS; execução BRC1 PASS.

A coleta após liberar os objetos é executada, mas o teste não exige que todo objeto liberado produza uma contagem de ciclo: objetos sem ciclo podem ser destruídos diretamente por contagem de referências.

### Regressão e build

- **25 aprovados / 0 falhas**: 22 positivos (fases 1–20, incluindo testes de recursos adicionais) e 3 rejeições esperadas.
- Fonte e BRC1 com saídas idênticas nos testes positivos.
- Build: código 0.
- `git diff --check`: código 0.
- Auditoria de escritas diretas em `.lista[index]` e `.registro[key]`: nenhuma ocorrência.

### Limites

- O resultado de uma tarefa só é percorrido depois de o future estar pronto; nunca há espera bloqueante dentro do coletor.
- O coletor continua especializado em ciclos de funções/closures; ainda não é um GC geral por tracing para todo tipo de objeto.
- O contador de trabalhadores ativos adia a coleta durante tarefas em execução e geradores suspensos.
- Não foi executado novo benchmark de desempenho após esta mudança de rastreamento assíncrono. Os benchmarks anteriores do COW permanecem históricos e não devem ser interpretados como medição desta revisão específica.
- JIT e especialização de tipos continuam desativados.

