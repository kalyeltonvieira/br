# Fase 10 — Middlewares HTTP nativos

## Objetivo

Expor à linguagem BR a cadeia de middlewares já suportada internamente pelo
servidor HTTP. Os interceptadores são executados em ordem de registro, antes
de qualquer rota, inclusive nas requisições OPTIONS.

## API e contrato

`http.middleware(servidor, "nome_da_funcao")` registra uma função BR com um
argumento: o registro da requisição (`metodo`, `caminho`, `protocolo`,
`corpo`, `cabecalhos`, `parametros` e `query`).

O retorno define o fluxo:

- `verdadeiro`: continua para o próximo middleware e depois para a rota.
- `falso`: interrompe a cadeia com HTTP 403.
- texto: interrompe e devolve o texto como HTTP 200.
- registro de resposta: interrompe com `codigo`/`status`, `corpo`,
  `tipo_conteudo` e `cabecalhos`.
- qualquer outro tipo é considerado erro de contrato e produz HTTP 500.

Exemplo de autenticação por cabeçalho:

```br
funcao exigir_token recebendo requisicao
    token é requisicao.cabecalhos.Authorization
    se token igual a "Bearer segredo" entao
        devolva verdadeiro
    fim
    devolva {codigo: 401, corpo: "não autorizado"}
fim

http.middleware(servidor, "exigir_token")
```

Middlewares são registrados antes de `http.iniciar`; alterações após o início
são rejeitadas pelo serviço. Exceções de middleware viram respostas HTTP 500 e
não derrubam a thread de conexão. Cada chamada BRC1 usa uma cópia isolada da VM,
evitando compartilhar estado mutável da máquina virtual entre conexões.

## Validação

`runtime/tests/fase10_middleware_http.br` verifica passagem, bloqueio booleano,
respostas personalizadas, ordem da cadeia, curto-circuito e equivalência entre
interpretador e BRC1 em Linux e Windows/MinGW.
