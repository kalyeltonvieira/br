# Fase 12 — GUI nativa da linguagem BR

## Objetivo

Conectar o serviço gráfico Win32 ao runtime da linguagem e disponibilizar uma
API em português por meio de `importar "../lib/gui"`. A API funciona tanto no
interpretador C++ quanto na VM de bytecode BRC1.

## Exemplo

```br
importar "runtime/lib/gui" como interface

funcao salvar
    mostre "Cadastro solicitado"
fim

interface.criar_janela("Meu aplicativo", 640, 480)
interface.adicionar_rotulo("titulo", "Cadastro de pessoas", 16, 16)
interface.adicionar_campo("nome", "", 16, 52, 280)
interface.adicionar_botao_ao_clicar(
    "salvar", "Salvar", 16, 100, "salvar"
)
interface.mostrar()
```

## API disponível

- `criar_janela(titulo, largura, altura)`: cria a janela principal.
- `adicionar_rotulo(id, texto, x, y)`: adiciona um rótulo.
- `adicionar_campo(id, texto_inicial, x, y, largura)`: cria um campo de texto.
- `obter_valor_campo(id)` e `definir_valor_campo(id, valor)`: leem e atualizam
  o texto do controle nativo.
- `adicionar_botao(id, texto, x, y)`: adiciona um botão sem callback.
- `adicionar_botao_ao_clicar(id, texto, x, y, "funcao")`: associa uma função
  BR sem parâmetros ao evento de clique.
- `acionar_botao(id)`: dispara programaticamente o callback registrado; útil
  também para testes automatizados.
- `esta_visivel()`, `mostrar()` e `fechar()`: controlam o ciclo da janela.

Os identificadores de controles são únicos para cada botão. O callback é
executado numa VM isolada com o estado capturado no momento do registro; efeitos
externos, como impressão e atualizações da GUI, são preservados, mas alterações
em variáveis locais não são mescladas de volta ao programa principal.

## Plataforma e limites

O backend gráfico real desta fase usa controles Win32 nativos e está disponível
no Windows. Em Linux/macOS, os métodos fornecem uma implementação de diagnóstico
sem janela visual, permitindo executar a suíte de equivalência em CI headless.
O serviço suporta uma janela principal por processo e controles básicos
(botão, campo de texto e rótulo). Qt, layouts responsivos, imagens, menus,
acessibilidade avançada e uma camada multiplataforma ainda não estão integrados.

Os textos são convertidos entre UTF-8 da linguagem e UTF-16 do Windows, para
preservar acentos e caracteres fora de ASCII.

## Validação

`runtime/tests/fase12_gui.br` valida criação, leitura/edição de campo, controles,
callbacks distintos, rejeição de identificador inexistente e fechamento. O CI
executa o programa no interpretador e no BRC1 em Linux e Windows/MinGW, compara
as saídas e exige a mensagem de conclusão da fase.
