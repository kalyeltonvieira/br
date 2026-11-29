# Fase 9 — Servidor HTTP nativo

## Objetivo

Conectar o servidor de sockets C++ ao runtime da linguagem BR, substituindo o
módulo de compatibilidade por uma API que registra e executa handlers BR.

## API

- http.criar(numeroPorta): cria o servidor em 127.0.0.1.
- http.criar_em(numeroPorta, endereco): permite bind IPv4 explícito, por exemplo
  "0.0.0.0".
- http.registrar(servidor, metodo, caminho, manipulador): registra uma função BR
  pelo nome; também existem obter, postar, put, deletar e patch.
- http.iniciar, http.parar, http.rodando e http.obter_porta controlam o ciclo
  de vida do servidor.

O manipulador recebe um registro com metodo, caminho, protocolo, corpo,
cabecalhos, parametros e query. Pode devolver texto ou um registro com codigo,
corpo, tipo_conteudo e cabecalhos.

## Proteções e limites

- Bind padrão em loopback (127.0.0.1); exposição de rede precisa ser explícita.
- Limite de 1 MiB por requisição e timeout de leitura de 5 segundos.
- Transfer-Encoding chunked é rejeitado nesta versão.
- Corpos são preservados por Content-Length, sem reconstrução linha a linha.
- Rotas e middlewares não podem ser alterados depois do início do servidor.
- Socket de escuta é interrompido antes do fechamento e a thread de aceitação
  é aguardada ao encerrar.
- Cabeçalhos de resposta rejeitam CR/LF e duplicação de campos de enquadramento.

HTTPS/TLS, WebSockets, upload multipart, streaming, keep-alive e pool limitado
de workers permanecem fora do escopo desta fase.

## Validação

runtime/tests/fase9_http_servidor.br inicia um servidor em porta efêmera,
registra handlers e verifica rota estática, parâmetro :id, query string,
resposta estruturada, 404 e encerramento. A CI executa fonte e BRC1 no Linux
e Windows/MinGW, comparando as saídas.
