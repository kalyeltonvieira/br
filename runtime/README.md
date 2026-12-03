# Runtime Nativo BR

Este diretório contém o runtime oficial em C++17. O executável `br` executa os
programas usando o lexer, parser, interpretador e a VM BRC1 nativos. Python fica
restrito às ferramentas legadas e ao processo auxiliar de build.

## Dependências

O runtime nativo usa a biblioteca oficial SQLite3. Instale os headers e a biblioteca
de desenvolvimento antes de compilar:

- Ubuntu/Debian: `sudo apt-get install build-essential libsqlite3-dev`
- Windows/MSYS2 MINGW64: `pacman -S mingw-w64-x86_64-gcc mingw-w64-x86_64-sqlite3`

No Windows, `build.bat` copia `libsqlite3-0.dll` e as DLLs de runtime MinGW
necessárias para `bin`, mantendo as versões compatíveis com o compilador utilizado.

## Construção

Linux:

```sh
make -C runtime build
./bin/br runtime/tests/fase1_nativa.br
```

Windows (MinGW-w64/MSYS2):

```bat
build.bat
bin\br.exe runtime\tests\fase1_nativa.br
```

Compilar e executar bytecode:

```sh
./bin/br compilar programa.br -o programa.brc
./bin/br programa.brc
```

No Windows, use `bin\br.exe`. O executável gerado não inicia nem importa Python.

## Arquitetura

O caminho interpretado é:

```text
fonte .br → LexerBR → ParserBR → AST → VMBR → serviços nativos
```

A compilação BRC1 reutiliza o mesmo lexer e parser C++:

```text
fonte .br → LexerBR → ParserBR → AST → CompiladorBRC1 → arquivo .brc → VMBRC1
```

## Bytecode BRC1 v1.8

O formato v1.8 possui assinatura, versão, tamanho do payload e checksum FNV-1a. A revisão inclui opcodes para criar e chamar closures.
Campos numéricos são serializados em big-endian. Antes da execução, o leitor
valida limites, constantes, opcodes, destinos de salto e referências a módulos.
O leitor mantém compatibilidade com arquivos BRC1 v1.0 a v1.7.

### Recursos compilados e validados

- Variáveis e constantes, operações, comparações, chamadas, retorno e escopos léxicos. Atribuições atualizam a variável existente mais próxima; declarações criam nomes no escopo atual.
- Closures léxicas: funções internas capturam o ambiente em que foram declaradas, podem escapar da função externa, compartilhar variáveis mutáveis e ser chamadas como valores.
- Coleta de ciclos de closures: o runtime identifica referências internas nos ambientes capturados, preserva closures alcançáveis por raízes externas e libera ambientes de ciclos sem raízes.
- Condicionais, `enquanto`, `repita`, `para cada` sobre listas e geradores lazy, além de `conte` em intervalos numéricos.
- Listas e registros literais, indexação, leitura de propriedades e mutação.
- Métodos de lista: `adicionar`, `definir`, `inserir`, `remover`, `limpar`, `contem`, `obter`, `primeiro`, `ultimo`, `tamanho` e `comprimento`.
- Atribuição por índice (`itens[0] é valor`) e atribuição de campos em registros e instâncias.
- Classes, construtores, métodos de instância, campos dinâmicos via `isto` e herança.
- Módulos embutidos no `.brc`, dependências transitivas, imports relativos ao módulo importador, aliases, imports seletivos e cache de inicialização.
- Imports seletivos com `de "modulo" importe simbolo`, inclusive dentro de blocos e funções; detecção de ciclos.
- Tarefas declaradas com `tarefa`, inclusive como métodos de classe (com herança), executadas em thread de trabalho, e sincronização com `aguarde`.
- Controle de fluxo de laços com `interrompa` (encerra o laço mais interno) e `prossiga` (avança para a próxima iteração), nos quatro tipos de laço. O compilador valida o contexto e desenrola escopos e recursos `contexto` ao sair.
- `execute em paralelo`: compila cada instrução do bloco como uma unidade independente, executa em threads com snapshot dos escopos e coleta os resultados em ordem de declaração.
- Generators com `yield` suspenso; cada chamada interna de avanço libera apenas um item.
- List comprehensions com filtro: `[expressao para item em colecao se condicao]`.
- `tente/capture` e lançamento explícito com `lance`.
- `contexto` com protocolo `entrar()` / `sair()`, incluindo encerramento quando ocorre erro.

### Limitações atuais do BRC1

O BRC1 continua sendo um subconjunto deliberado da linguagem. Os pontos abaixo
não devem ser confundidos com suporte integral do runtime interpretado:

- `aguarde` bloqueia até a tarefa terminar; ainda não existe scheduler cooperativo, cancelamento ou integração com I/O assíncrono.
- Declarações de tarefa aninhadas dentro de funções ou de outras tarefas ainda não são suportadas.
- `execute em paralelo` usa snapshots isolados: mutações realizadas pelas threads não são mescladas de volta ao escopo original. A ordem de escrita concorrente no terminal pode variar. O bloco continua sendo uma instrução, não uma expressão que expõe a lista de resultados.
- Decorators, pattern matching e outras construções da gramática ainda não fazem parte do subconjunto compilado.
- A coleta é específica para ciclos que envolvem closures e seus ambientes capturados. Ela reconhece referências em listas, registros, instâncias, classes e módulos, mas ainda não é um coletor geral para ciclos arbitrários entre instâncias, tarefas, geradores e todos os objetos compartilhados.
- O protocolo `contexto` reconhece `entrar` e `sair`; ainda não implementa supressão de exceções pelo retorno do método de saída.
- Campos tipados declarados diretamente no corpo da classe ainda não fazem parte do subconjunto; campos dinâmicos podem ser criados com `isto.campo é valor`.

Recursos não suportados são rejeitados com diagnóstico quando o compilador
consegue identificá-los. O BRC1 não deve ser tratado como cobertura integral da
gramática BR.

## Banco de dados SQLite nativo

O módulo `runtime/src/sqlite_servico.cpp` usa a API C oficial `sqlite3`; não
mantém tabelas em estruturas próprias nem grava arquivos no formato `BRDB1`.
Cada caminho de banco mantém uma conexão nativa reutilizável; `:memory:` persiste
enquanto a conexão estiver aberta no processo. Conexões são serializadas por banco
e usam timeout para contenção entre operações.

Funções disponíveis em fonte e BRC1:

- `sqlite_executar(sql, banco, parametros)`, `sqlite_consultar(...)` e
  `sqlite_json(...)`. O caminho do banco é opcional.
- Use marcadores `?` no SQL e passe os valores numa lista BR. Inteiros, decimais,
  booleanos, textos e `nulo` são vinculados por tipo; não concatene dados ao SQL.
- SQL SQLite nativo completo: consultas, joins, agregações, índices, chaves
  estrangeiras, `PRAGMA`, `BEGIN`, `COMMIT` e `ROLLBACK`.
- `sqlite_migrar(versao, script, banco)`: executa scripts versionados em
  transação, registra checksum e rejeita reutilização de versão com conteúdo alterado.
- `sqlite_versao()`, `sqlite_integridade(banco)`, `sqlite_fechar_todos()` e
  `fechar_banco(banco)`.
- Helpers CRUD `criar_tabela`, `inserir_registro`, `buscar_registros`,
  `atualizar_registro`, `remover_registro`, `listar_tabelas` e
  `descrever_tabela`. Os valores de registro são vinculados como parâmetros;
  as condições informadas aos helpers são fragmentos SQL e devem ser confiáveis.

### Fase 7: resultados nativos e camada ORM

As novas funções entregam valores BR diretamente, sem exigir decodificação de JSON:

- `sqlite_linhas(sql, banco, parametros)`: lista de registros, um por linha.
  Colunas repetidas recebem sufixos (`id`, `id_2`); valores NULL viram `nulo`,
  inteiros/decimais mantêm seus tipos, textos permanecem textos e BLOBs viram
  texto hexadecimal com prefixo `0x`.
- `sqlite_primeiro(...)` devolve o primeiro registro ou `nulo`.
- `sqlite_valor(...)` devolve a primeira célula ou `nulo`.
- `sqlite_resultado(...)` devolve um registro com `sucesso`, `erro`,
  `colunas`, `linhas`, `quantidade`, `linhas_afetadas` e `ultimo_id`.
  Diferentemente de `sqlite_linhas`, ele preserva erros no próprio registro.
- `sqlite_selecionar(tabela, filtros, banco)` recebe filtros como registro.
  Os identificadores são citados e os valores são vinculados com prepared
  statements; filtros são combinados por AND e `nulo` gera `IS NULL`.
- `sqlite_inserir`, `sqlite_atualizar` e `sqlite_remover` oferecem CRUD
  estruturado. Atualizar/remover recusam filtros vazios para evitar alterações
  acidentais em toda a tabela. Para operações em massa deliberadas, use SQL
  explícito com parâmetros.
- `sqlite_contar`, `sqlite_existe` e `sqlite_tabela_info` complementam a API.

A biblioteca padrão oferece `runtime/lib/sqlite.br` e `runtime/lib/orm.br`.
Exemplo:

```br
importar "../lib/orm" como orm

banco é "dados.sqlite"
sqlite_executar("CREATE TABLE IF NOT EXISTS usuarios (id INTEGER PRIMARY KEY, nome TEXT)", banco)
orm.inserir("usuarios", {nome: "Ana"}, banco)
usuarios é orm.todos("usuarios", {nome: "Ana"}, banco)
```

Os helpers antigos que recebem condições SQL textuais permanecem disponíveis
para compatibilidade; trate esses fragmentos como SQL confiável. Prefira a nova
API de filtros em registro para consultas comuns.

### Fase 8: construtor de consultas

O módulo `runtime/lib/querybuilder.br` monta consultas SELECT a partir de
registros BR, sem concatenar valores de filtros ao SQL. O builder oferece:

- seleção de campos, `DISTINCT`, alias de tabela e junções `INNER`/`LEFT`, configuradas por registro;
- filtros com comparadores `igual`, `diferente`, `maior`, `maior_igual`,
  `menor`, `menor_igual`, `como`, `nao_como`, `em`, `nao_em`,
  `entre`, `nulo` e `nao_nulo`;
- combinação dos filtros por `E` ou `OU`;
- agrupamento, ordenação ASC/DESC, limite e deslocamento (paginação).

Exemplo:

```br
importar "../lib/querybuilder" como consulta

q é consulta.nova("usuarios")
q é consulta.filtrar(q, {
    idade: {operador: "maior_igual", valor: 18},
    cidade: "Belém"
})
q é consulta.ordenar(q, "idade", "DESC")
q é consulta.limitar(q, 20)
usuarios é consulta.executar(q, "dados.sqlite")
```

Os nomes de tabela/campo/alias são identificadores citados individualmente.
Os valores dos filtros, limites e deslocamentos são enviados por prepared
statements. A gramática não aceita expressões SQL livres como campos ou direção
de ordenação; para SQL avançado explícito, use `sqlite_linhas(sql, banco, params)`.

As migrações recebem DDL/DML sem comandos explícitos de transação; a própria função
abre, confirma ou reverte a transação. Para controle transacional manual, use SQL
direto com `sqlite_executar`.

## Testes

Os testes de equivalência executam cada programa como fonte e como BRC1, comparando
a saída:

- `runtime/tests/fase2_bytecode.br`: funções, expressões e fluxo básico.
- `runtime/tests/fase3_objetos.br`: classes, herança e coleções.
- `runtime/tests/fase4_modulos.br`: módulos e dependências transitivas.
- `runtime/tests/fase4_ciclo.br`: rejeição de importação circular.
- `runtime/tests/fase4_recursos_adicionais.br`: imports seletivos/aninhados, async,
  paralelo, generators, comprehensions, mutação de listas/registros, captura e contexto.
- `runtime/tests/fase4_tarefas_em_classes.br`: métodos de tarefa em classes e herança,
  resultados assíncronos e propagação de exceções.
- `runtime/tests/fase5_fluxo_lacos.br`: interrupção, avanço de iteração, laços aninhados e equivalência entre fonte e BRC1.
- `runtime/tests/fase5_interrompa_fora_laco.br` e `fase5_prossiga_fora_laco.br`: rejeição de controle de laço fora de laços.
- `runtime/tests/fase6_sqlite_real.br`: SQL real, parâmetros tipados, JOIN, índice,
  rollback, migrações e equivalência entre interpretador e BRC1.
- `runtime/tests/fase7_sqlite_estruturado.br`: linhas tipadas, filtros vinculados,
  CRUD seguro, ORM e equivalência entre interpretador e BRC1.
- `runtime/tests/fase8_querybuilder.br`: operadores, filtros E/OU, joins, aliases,
  DISTINCT, agrupamento, ordenação, paginação e resistência a injeção SQL.
- `runtime/tests/fase9_http_servidor.br`: servidor HTTP, handlers BR, parâmetros,
  query strings, respostas estruturadas, porta efêmera e encerramento.
- `runtime/tests/fase10_middleware_http.br`: cadeia de middlewares BR, passagem,
  bloqueio, respostas antecipadas, ordem e curto-circuito.
- `runtime/tests/fase11_websocket.br`: servidor/cliente WebSocket RFC 6455, texto UTF-8,
  ping/pong e encerramento.
- `runtime/tests/fase12_gui.br`: janela, rótulos, campos editáveis, callbacks de botões
  e equivalência entre interpretador e BRC1.
- `runtime/tests/fase14_interpolacao_dinamica.br`: expressões interpoladas avaliadas no escopo atual e equivalência entre interpretador e BRC1.
- `runtime/tests/fase15_geradores_lazy.br`: início adiado, suspensão/retomada em `yield`, interrupção antecipada e equivalência entre fonte e BRC1.
- `runtime/tests/fase13_logica_curto_circuito.br`: precedência lógica, `nao`, `e`, `ou`, curto-circuito e equivalência entre interpretador e BRC1.
- `runtime/tests/fase1_nativa.br`: runtime nativo e serviços.

O workflow `BR CI` valida o build e a equivalência BRC1 em Linux e Windows/MinGW,
além da suíte de ferramentas legadas. JIT, GC e outras interfaces ainda não
integradas não fazem parte do executável oficial.


### Fase 9: servidor HTTP nativo

O módulo runtime/lib/http_servidor.br conecta o servidor de sockets C++ às
funções BR. Rotas são registradas antes de iniciar o servidor. Cada manipulador
recebe um registro com metodo, caminho, protocolo, corpo, cabecalhos,
parametros e query.

O bind padrão é 127.0.0.1. Para expor explicitamente em outras interfaces IPv4,
use criar_em(porta, "0.0.0.0"). A porta 0 solicita uma porta efêmera do sistema,
consultável por http.obter_porta(servidor).

Um manipulador pode devolver texto simples ou um registro com codigo, corpo,
tipo_conteudo e cabecalhos. O parser limita requisições a 1 MiB, aplica timeout
de leitura e rejeita Transfer-Encoding chunked. HTTPS/TLS, WebSockets, multipart,
streaming, keep-alive e pool limitado de workers permanecem fora desta fase.


### Fase 10: cadeia de middlewares HTTP

`http.middleware(servidor, "nome_da_funcao")` registra interceptadores BR que
recebem o registro da requisição antes de qualquer rota. Retorne `verdadeiro`
para continuar; `falso` bloqueia com HTTP 403; texto ou registro de resposta
interrompe a cadeia e responde imediatamente. Middlewares executam em ordem de
registro, inclusive antes do tratamento OPTIONS. Exceções são convertidas em
HTTP 500. Registre os middlewares antes de iniciar o servidor.


## Fase 11 — WebSockets nativos

O runtime oferece servidor WebSocket RFC 6455 e cliente ws:// sem biblioteca de terceiros. A API BR está em runtime/lib/http_servidor.br:

- http.registrar_websocket(servidor, caminho, "manipulador")
- http.conectar_websocket("ws://127.0.0.1:porta/caminho")
- http.enviar_websocket(conexao, mensagem)
- http.receber_websocket(conexao)
- http.ping_websocket(conexao, mensagem)
- http.fechar_websocket(conexao)

O manipulador recebe a requisição e o texto da mensagem e devolve o texto de resposta. A implementação valida handshake, máscaras, UTF-8 e fragmentação; responde a ping com pong e encerra sessões com códigos WebSocket. Mensagens têm limite de 64 KiB. Esta fase aceita texto e URLs ws://; TLS/wss://, frames binários e extensões não fazem parte do escopo.

Teste integrado: runtime/tests/fase11_websocket.br, executado em source e BRC1 no CI Linux e Windows/MinGW.


## Fase 12: GUI nativa

A biblioteca `runtime/lib/gui.br` expõe o serviço gráfico ao código BR e funciona
no interpretador e no BRC1. No Windows, a implementação cria uma janela Win32
real com controles nativos:

- `gui.criar_janela(titulo, largura, altura)`
- `gui.adicionar_rotulo(id, texto, x, y)`
- `gui.adicionar_campo(id, texto_inicial, x, y, largura)`
- `gui.obter_valor_campo(id)` e `gui.definir_valor_campo(id, valor)`
- `gui.adicionar_botao(id, texto, x, y)`
- `gui.adicionar_botao_ao_clicar(id, texto, x, y, "nome_da_funcao")`
- `gui.acionar_botao(id)`, `gui.mostrar()`, `gui.fechar()` e
  `gui.esta_visivel()`

Cada botão recebe um identificador nativo próprio. Campos leem e escrevem o
conteúdo real do controle Win32. A camada converte UTF-8 para UTF-16 e vice-versa,
preservando acentos. Callbacks são funções BR sem parâmetros, identificadas pelo
nome e executadas numa VM isolada com o estado capturado no registro. As
alterações locais do callback não são mescladas ao escopo do programa chamador.

O backend gráfico real desta fase é Windows/Win32. Em Linux/macOS, a API mantém
um backend de diagnóstico sem janela visual para permitir testes headless; isso
não deve ser confundido com suporte gráfico multiplataforma. Qt, layouts
responsivos, menus e controles avançados permanecem pendentes.

O CI executa `runtime/tests/fase12_gui.br` em source e BRC1 nos jobs Linux e
Windows/MinGW e compara as saídas.


## Fase 13: operadores lógicos e curto-circuito

A gramática reconhece `nao` como negação unária, `e` como conjunção e
`ou` como disjunção. A precedência é `nao`, comparação/aritmética, `e`,
`ou`. Os operadores binários retornam booleanos.

A avaliação é curta: `falso e X` não avalia `X`, e `verdadeiro ou X`
também não. O interpretador implementa a regra diretamente; o BRC1 gera desvios
condicionais para preservar a mesma ordem e os mesmos efeitos colaterais.

Teste integrado: `runtime/tests/fase13_logica_curto_circuito.br`, executado em
source e BRC1 no CI Linux e Windows/MinGW.


## Fase 14: interpolação dinâmica de strings

Strings que contenham `${expressao}` são analisadas como interpolação dinâmica.
Cada expressão interna usa a gramática normal da BR e é avaliada uma única vez
quando a string é criada, no escopo ativo. O resultado é convertido com a mesma
representação textual usada por `mostre`, incluindo booleanos e `nulo`.

O interpretador concatena os segmentos de texto com os valores avaliados. O
compilador BRC1 compila cada expressão e combina os segmentos com a operação de
concatenação da VM. Isso mantém a saída idêntica entre código-fonte e bytecode.

Teste integrado: `runtime/tests/fase14_interpolacao_dinamica.br`, executado no
interpretador e no BRC1 em Linux e Windows/MinGW pelo workflow `BR CI`.


## Fase 15: geradores preguiçosos

Uma função que contém `devolva yield expressão` agora retorna um valor do tipo
`gerador`, não uma lista já calculada. O corpo da função só começa quando o
gerador é consumido por `para cada`. Em cada pausa, o produtor publica um único
valor e fica suspenso até o consumidor pedir o próximo item. A função então
continua exatamente depois do `yield`.

O interpretador e a VM BRC1 usam o mesmo protocolo de produtor/consumidor, com
uma fila de capacidade efetiva de um item. O runtime inicia uma thread dedicada
por gerador consumido; essa thread só é criada no primeiro avanço. Descartar ou
interromper um gerador parado em `yield` sinaliza cancelamento e aguarda o
encerramento do produtor.

O bytecode BRC1 passou para v1.7 por causa do opcode de avanço de iterador.
O leitor continua aceitando as versões anteriores.

Limites desta fase: ainda não há método público `proximo()`/sentinela para
consumo manual, nem scheduler cooperativo compartilhado entre muitos geradores.
O custo de uma thread por gerador ativo é documentado e não é apresentado como
scheduler assíncrono.

Teste integrado: `runtime/tests/fase15_geradores_lazy.br`, executado como fonte
e BRC1 no CI Linux e Windows/MinGW.


## Fase 16: closures léxicas

Funções declaradas dentro de outras funções agora capturam o ambiente léxico
no momento em que são criadas. A função interna continua acessando as variáveis
da função externa depois que ela retorna.

A captura é compartilhada entre closures do mesmo ambiente: uma função pode
atualizar uma variável e outra função ler o novo valor. Chamadas diferentes de
uma fábrica de closures mantêm ambientes independentes. Uma função pode ser
retornada, guardada em listas ou variáveis e chamada posteriormente como valor.

O interpretador e a VM BRC1 implementam a mesma semântica. O BRC1 v1.8 adiciona
instruções para materializar e invocar closures, mantendo compatibilidade de
leitura com versões anteriores do bytecode.

Limite atual: ainda não há coletor de ciclos de referências. Uma closure que
fica armazenada no mesmo ambiente que captura e que cria uma referência de
volta para esse ambiente pode mantê-lo alocado até o encerramento do processo.

Teste integrado: `runtime/tests/fase16_closures_lexicas.br`, executado como
fonte e BRC1 no CI Linux e Windows/MinGW.


## Fase 17: coleta de ciclos de closures

O runtime agora possui um coletor de ciclos dedicado aos ambientes de closures.
Ele percorre os ambientes capturados e valores compostos, conta as referências
internas e identifica raízes externas. Uma closure mantida por uma variável
global, lista retornada ou outro valor ainda alcançável preserva seu ambiente e
as demais closures que dependem dele. Ciclos sem referências externas perdem
suas ligações de captura e são liberados pelo `shared_ptr`.

A função nativa `coletar_lixo()` solicita uma coleta e devolve a quantidade de
closures cujos ambientes capturados foram liberados. A coleta também é tentada
no fim da execução principal, na liberação do runtime interpretado e quando o
último worker termina. Se houver tarefas, geradores ou callbacks em execução,
a coleta é adiada para evitar percorrer ambientes compartilhados durante uma
execução concorrente.

Esta fase não altera o formato BRC1 v1.8. O interpretador e a VM BRC1 utilizam a
mesma política de preservação de raízes para closures.

Limite: este não é ainda um GC geral ou compactador. Ciclos arbitrários de
propriedade entre outros objetos compartilhados — por exemplo, uma instância
que contém uma referência a si própria — ainda não são coletados por esta fase.

Teste integrado: `runtime/tests/fase17_coleta_ciclos.br`, executado em fonte e
BRC1 nos jobs Linux e Windows/MinGW. O teste verifica ciclos diretos, referências
por lista, preservação de closures globais e coleta após remover a última raiz.


## Fase 22: análise semântica estática conservadora

O runtime nativo agora executa uma etapa de análise semântica após o parser e
antes da execução ou da geração de BRC1. A análise é deliberadamente
conservadora para preservar a natureza dinâmica da linguagem.

Verificações atuais:

- detecta declarações duplicadas de funções/tarefas e classes no escopo raiz;
- detecta parâmetros repetidos em funções e tarefas;
- detecta métodos repetidos dentro da mesma classe;
- compara a quantidade de argumentos em chamadas diretas a funções/tarefas
  declaradas no próprio arquivo, inclusive em trechos que não serão executados;
- respeita nomes locais e parâmetros que sombreiam uma função global, mantendo
  essas chamadas como dinâmicas.

A validação é usada no interpretador, no comando compilar, na carga de módulos
e no REPL. O comando br --check arquivo.br verifica sintaxe e semântica local
sem executar o programa. Nesta versão, --check não percorre recursivamente
todas as dependências importadas.

**Limites importantes:** isto ainda não é um sistema de tipos estático. O
analisador não infere nem impõe tipos para variáveis, não verifica o tipo de
retorno, não valida assinaturas de métodos, funções importadas ou destinos
chamáveis guardados em variáveis. Chamadas dinâmicas continuam sendo verificadas
em tempo de execução. Nomes não declarados também não são rejeitados
estaticamente, pois a resolução de módulos e recursos dinâmicos ainda exige
contexto de execução. Essas verificações serão ampliadas em etapas separadas.

Teste integrado: runtime/tests/fase22_semantica_estatica.br verifica o caminho
positivo e a preservação de chamadas dinâmicas; os arquivos
fase22_chamada_invalida.br, fase22_parametros_duplicados.br e
fase22_metodo_duplicado.br verificam rejeições em --check, interpretador e
compilador BRC1.

A suíte negativa da Fase 22 também inclui `fase22_funcao_duplicada.br` e
`fase22_classe_duplicada.br` para cobrir nomes repetidos no escopo raiz.


## Fase 23: tabela de símbolos e resolução conservadora de chamadas

O analisador semântico agora monta uma tabela de símbolos a partir das
declarações do arquivo, parâmetros, atribuições, variáveis de iteração,
contextos, variáveis de captura, imports seletivos e nomes nativos do runtime.

Verificações acrescentadas:

- rejeita chamadas diretas a funções/tarefas/classes/variáveis chamáveis cujo
  nome não aparece nas declarações, atribuições, imports ou built-ins conhecidos;
- mantém chamadas a métodos de objetos e chamadas por parâmetros/variáveis
  dinâmicas fora dessa rejeição;
- reconhece funções e classes declaradas depois do ponto em que são chamadas;
- reconhece aliases de imports seletivos como símbolos disponíveis;
- inclui os built-ins de SQLite, GUI, HTTP, WebSocket e utilitários nativos.

O compilador BRC1 também pré-registra funções, tarefas e classes globais e de
módulos antes de compilar os corpos. Isso corrige chamadas antecipadas que antes
eram emitidas como leitura de variável e falhavam em execução.

**Limites:** a resolução é conservadora, não é um verificador completo de cada
referência de variável. A tabela agrega declarações e escritas do programa para
evitar falsos positivos em escopos dinâmicos; portanto, ainda não prova que uma
variável esteja acessível em todos os caminhos lexicais. Métodos de objetos,
símbolos de propriedades de módulos e exports transitivos não têm resolução
estática completa. A análise ainda não infere tipos. O comando --check não faz
análise de fluxo para rejeitar interrompa/prossiga fora de laços: essa rejeição
continua no interpretador e no compilador.

O BRC1 também ainda não permite usar toda função global nomeada como valor
passado a outra função em todos os contextos; chamadas diretas e chamadas
antecipadas são cobertas nesta fase.

Testes integrados: runtime/tests/fase23_tabela_simbolos.br valida chamadas
antecipadas, função aninhada, import seletivo, built-ins e equivalência fonte /
BRC1. runtime/tests/fase23_chamada_nao_resolvida.br verifica a rejeição de
um nome de chamada ausente em --check, interpretador e compilador.

Cobertura adicional da Fase 23: o teste também verifica chamada antecipada a
classe e a função de módulo. O módulo runtime/tests/modulos/fase23_forward.br
declara chamarDepois antes de triplicar; ambos são compilados e executados em
fonte e BRC1.


## Fase 24: validação estática do grafo de módulos

O comando `br --check arquivo.br` agora percorre recursivamente as
dependências declaradas pelo arquivo principal, analisando cada módulo uma
única vez por caminho canônico. A busca por módulos segue os diretórios
relativos e pastas `lib` já usados pelo compilador BRC1.

A validação cobre:

- existência e leitura de cada módulo importado;
- erros de sintaxe e erros semânticos dentro de módulos dependentes;
- detecção de ciclos de importação, com o caminho do ciclo no diagnóstico;
- exportação de símbolos seletivos, considerando as declarações globais
  reconhecidas pelo compilador;
- colisões de aliases de módulo e de nomes importados seletivamente;
- quantidade de argumentos em chamadas diretas a funções/tarefas importadas
  seletivamente, inclusive quando o import usa alias;
- assinaturas importadas entre módulos dependentes, não apenas no arquivo raiz.

Testes integrados: `fase24_grafo_dependencias.br` valida uma dependência em
dois níveis, chamadas seletivas com alias e equivalência de saída entre
interpretador e BRC1. Os casos negativos cobrem módulo ausente, export
inexistente, aridade incorreta, alias duplicado, colisão de símbolo importado
e dependência circular.

**Limites:** chamadas por propriedades de módulos (por exemplo,
`modulo.funcao(...)`) ainda não têm verificação estática de aridade; esta fase
valida assinaturas de imports seletivos. O verificador não executa módulos nem
resolve caminhos calculados dinamicamente. A política de exports continua
limitada aos símbolos globais que o compilador BRC1 reconhece; não há
reexportação transitiva de imports. Verificação de tipos e análise completa de
escopo/fluxo continuam fora desta fase.


## Fase 25: resolução estática de módulos, classes e métodos

O analisador semântico agora valida acessos com receptor conhecido sem tentar
adivinhar o tipo de valores dinâmicos.

Para módulos importados com alias, `br --check` verifica se cada propriedade
acessada está entre os símbolos exportados. Em chamadas de funções/tarefas
exportadas, também confere a aridade. Construtores de classes exportadas têm
sua aridade verificada quando declaram um método `construtor`.

Para classes, o analisador coleta os métodos declarados e suas assinaturas.
Quando uma variável é inicializada por uma classe conhecida, ele valida
chamadas de método feitas por essa variável, inclusive em funções, dentro de
métodos por meio de `isto` e através de métodos herdados. Classes importadas
por alias ou import seletivo também entram nessa resolução. Métodos inexistentes
em um receptor cujo tipo é conhecido são rejeitados.

A inferência de tipo é intencionalmente conservadora: uma variável só recebe um
tipo estático quando as atribuições visíveis apontam para a mesma classe
conhecida. Escritas dinâmicas, tipos conflitantes e parâmetros mantêm o valor
sem tipo estático; chamadas nesses receptores continuam dinâmicas.

Foi corrigido também um uso de `unique_ptr` após `std::move` no parser de
chamadas naturais como `objeto.metodo argumento`. Essa forma agora produz um
nó de chamada de método válido, sem acesso ao ponteiro movido.

Testes integrados: `fase25_resolucao_metodos.br` cobre propriedades e funções
de módulo, classe importada por alias e por import seletivo, construtor,
métodos com parênteses, chamada natural, variáveis locais, `isto` e herança.
`fase25_chamada_dinamica.br` protege chamadas em receptores/aliases sombreados.
Os negativos verificam propriedade não exportada, aridade de função exportada,
método ausente, aridade de método em escopo global/local e por `isto`, além
de aridade de construtores importados por alias e por import seletivo.

**Limites:** não há inferência geral de tipos, análise de união de tipos ou
análise de fluxo por caminho. Chamadas em receptores sem tipo único comprovado,
chamadas obtidas por retorno de função e propriedades calculadas continuam
dinâmicas. Para classes importadas, a resolução da herança é limitada aos
metadados estáticos disponíveis no módulo importado.

A cobertura negativa também verifica aridade de chamadas na sintaxe natural
`objeto.metodo argumento` e de construtores de classes locais, além dos
construtores exportados/importados.


## Fase 26: análise de fluxo e inferência conservadora de retornos

A análise semântica passou a acompanhar os tipos conhecidos na ordem das
instruções, em vez de reunir todas as atribuições de um escopo como se
ocorressem simultaneamente.

Nas condicionais, o tipo de uma variável só sobrevive à mesclagem quando os
ramos convergem para a mesma classe conhecida. Sem `senao`, o ramo que não
executa é considerado. Em laços, o analisador considera a possibilidade de
zero iterações; portanto, uma atribuição exclusiva do corpo não se torna um
tipo garantido depois do laço. `para cada`, `conte`, blocos de contexto e
`tente/capture` também recebem tratamento conservador. Em `escolha/caso`,
variáveis escritas nos casos perdem a inferência, evitando escolher uma
assinatura sem prova de convergência.

A análise sequencial é aplicada a escopos globais e corpos de funções/métodos.
Parâmetros e variáveis locais começam sem tipo estático e passam a ser
reconhecidos após uma atribuição comprovável. Chamadas anteriores à atribuição
não recebem retroativamente o tipo que só aparece mais tarde.

O analisador também infere o tipo de retorno de funções/tarefas locais quando
todos os caminhos de retorno reconhecidos devolvem instâncias da mesma classe
e o corpo garante retorno. Passes sucessivos permitem reconhecer funções que
devolvem outra fábrica declarada mais adiante. Metadados de módulos propagam
retornos diretos de classes exportadas, tanto em imports por alias quanto em
imports seletivos; o verificador então valida métodos do objeto retornado.

Testes integrados: `fase26_fluxo_retorno.br` verifica fábricas diretas,
encadeadas e retornos iguais nos dois ramos. `fase26_retorno_modulo.br`
verifica fábricas exportadas por módulo, importadas por alias e seletivamente.
Casos adicionais cobrem ramos com classes diferentes, laços possivelmente
vazios e funções sem retorno garantido; esses casos continuam dinâmicos.
Os negativos verificam aridade após mesclagem de ramos, em escopo local,
após laço, em retorno de módulo e em função com retornos iguais nos dois ramos.

**Limites:** não há inferência de união de tipos, análise completa de
alcançabilidade/terminação, narrowing por condições booleanas ou fluxo
interprocedural geral. A inferência de retorno de funções locais cobre
construtores de classes conhecidos e cadeias resolvíveis no próprio escopo.
Nos módulos, o metadado exportado cobre retornos diretos de classes locais;
retornos de métodos, funções importadas encadeadas dentro de outro módulo e
caminhos de retorno não comprovados continuam sem tipo estático. Chamadas
dinâmicas legítimas permanecem aceitas.


## Fase 27: contratos opcionais de tipos estruturados

A linguagem agora aceita anotações opcionais nas assinaturas de funções e tarefas:

```br
funcao resumir recebendo idade: inteiro, nomes: lista<texto> retorna texto
    devolva nomes[0]
fim

funcao validar recebendo pessoa: registro{nome: texto, idade: inteiro} retorna booleano
    devolva verdadeiro
fim
```

O analisador valida nomes de tipos, compatibilidade de argumentos e valores
retornados, além de exigir retorno em todos os caminhos quando a função declara
um tipo de retorno. Os tipos primitivos incluem `inteiro`, `decimal`, `texto`,
`booleano` e `nulo`; listas aceitam tipos de elemento aninhados, e registros
podem declarar campos obrigatórios com seus tipos. Uma atribuição inteira pode
ser promovida para decimal. Registros são verificados estruturalmente: os campos
exigidos precisam existir e ter valores compatíveis.

A inferência de expressões reconhece literais, listas homogêneas, registros,
variáveis anotadas, indexação de listas e operações aritméticas/lógicas simples.
O runtime e o bytecode continuam executando os mesmos valores dinâmicos: as
anotações são contratos estáticos e não impõem conversões silenciosas.

Testes: `fase27_tipos_estruturados.br` cobre argumentos escalares, listas,
registros, promoção inteiro-decimal e retorno. Os negativos cobrem argumentos
incompatíveis, elementos de listas, campos ausentes, retorno incompatível,
retorno não garantido e tipos desconhecidos. O CI compara a saída do
interpretador e do BRC1 e verifica a rejeição dos seis casos inválidos.

**Limites:** esta fase não adiciona inferência global completa, narrowing por
condições, tipos de união, genéricos arbitrários, nem contratos de método ou de
função importada entre módulos. Expressões cuja natureza não é comprovável
continuam como `qualquer` e não são rejeitadas por suposição. As anotações são
opcionais; código sem anotações mantém o comportamento dinâmico existente.

O sufixo `?` também declara um tipo opcional, permitindo o valor `nulo` ou
qualquer valor compatível com o tipo-base (por exemplo, `inteiro?`).


## Fase 28: contratos de métodos, propriedades e módulos

Os contratos opcionais da Fase 27 foram estendidos às funções e tarefas de
classes e às funções/classes exportadas por módulos. Parâmetros e retornos
anotados em métodos agora são verificados em chamadas locais, chamadas por
propriedade e chamadas em objetos retornados por métodos com retorno conhecido.
A verificação também percorre a herança disponível nos metadados estáticos.

O tipo de propriedades de instâncias é inferido conservadoramente quando o
construtor faz atribuições simples a isto.propriedade, usando literais ou
parâmetros anotados. Leituras dessas propriedades propagam o tipo; atribuições
posteriores incompatíveis são rejeitadas quando o receptor e o campo são
conhecidos. Escritas em condicionais, laços e blocos de captura não estabelecem
um tipo garantido. Campos com inicialização conflitante ou dinâmica continuam
sem contrato inferido.

O grafo de módulos agora exporta assinaturas completas de funções e métodos,
incluindo aridade, tipos de parâmetros e tipo de retorno. O verificador aplica
esses contratos em imports por alias e seletivos, além de preservar os
metadados de construtores, métodos e propriedades de classes exportadas.

Testes: fase28_classes_metodos_modulos.br cobre método local, método que
retorna valor, leitura de propriedade inicializada, função de módulo por alias,
função seletiva, classe exportada por alias, construtor e método importados.
fase28_chamada_dinamica.br protege a compatibilidade com chamadas não
comprovadas estaticamente. Os casos negativos cobrem argumento e retorno de
métodos, atribuição de propriedade, construtores e funções exportadas por alias
e por import seletivo. O CI compara interpretador e BRC1 nos programas
positivos e exige rejeição dos programas inválidos.

**Limites:** a inferência de campos cobre apenas inicializações simples e
comprováveis no construtor. Não há narrowing de fluxo, contratos de propriedades
explicitamente declaradas fora do construtor, validação completa de tipos de
classes entre módulos distintos nem inferência universal de retornos dinâmicos.
Métodos e funções sem anotações preservam a resolução dinâmica existente.
