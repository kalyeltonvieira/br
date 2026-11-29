# Fase 11 — WebSockets nativos

## Objetivo

Adicionar comunicação bidirecional persistente ao runtime BR, diretamente sobre TCP,
sem biblioteca de terceiros. A mesma API funciona no interpretador e no bytecode BRC1.

## API BR

~~~br
importar "../lib/http_servidor" como http

funcao responder recebendo requisicao e mensagem
    devolva "eco:" + mensagem
fim

servidor é http.criar(0)
http.registrar_websocket(servidor, "/tempo-real", "responder")
http.iniciar(servidor)
~~~

O callback recebe dois argumentos: o registro HTTP do handshake (incluindo parâmetros
dinâmicos da rota) e a mensagem textual recebida. O texto devolvido pelo callback é
enviado ao mesmo cliente como uma mensagem WebSocket. Cada chamada é executada em uma
VM isolada com o snapshot de escopos/módulos do registro.

O módulo também expõe o cliente:

- http.conectar_websocket(url) — conecta e valida a resposta 101; retorna um identificador
  inteiro ou -1.
- http.enviar_websocket(id, texto) — envia uma mensagem de texto.
- http.receber_websocket(id) — aguarda e devolve a próxima mensagem de texto. Texto vazio,
  encerramento remoto e erro de leitura retornam string vazia.
- http.ping_websocket(id, texto) — envia um frame ping (payload até 125 bytes).
- http.fechar_websocket(id) — envia close normal e encerra a conexão local.

## Segurança e limites

- Handshake RFC 6455: método GET/HTTP 1.1, Upgrade/Connection, versão 13, chave Base64
  decodificada de exatamente 16 bytes e Sec-WebSocket-Accept calculado com SHA-1.
- Frames enviados pelo cliente devem estar mascarados; frames enviados pelo servidor não são.
- Validação dos bits RSV, comprimentos canônicos, frames de controle e payloads UTF-8.
- Suporte a mensagens de texto fragmentadas, com controle ping/pong e close intercalados.
- Limite de 64 KiB por frame/mensagem; binário e extensões não negociadas são rejeitados.
- O socket persistente é interrompido quando o servidor é parado.
- O cliente aceita somente ws://. TLS, wss://, compressão e subprotocolos ficam fora desta fase.

O servidor continua vinculado a 127.0.0.1 por padrão. Exposição externa exige
http.criar_em(porta, "0.0.0.0").

## Validação

runtime/tests/fase11_websocket.br inicia um servidor efêmero, abre um cliente WebSocket
nativo, testa rota dinâmica, handshake, ida e volta de texto UTF-8, ping/pong e fechamento.
O CI executa o mesmo teste em source e BRC1 e compara a saída no Linux e Windows/MinGW.
