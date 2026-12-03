# Fase 28 — Segmentação de frases Unicode 18

A BR disponibiliza `texto.frases()`, que retorna os segmentos definidos pelo algoritmo padrão de Sentence Boundaries do UAX #29, Unicode 18.0.0.

O runtime usa a propriedade `Sentence_Break` gerada a partir do UCD 18.0.0 e as regras SB3–SB11/SB998 da revisão 49. A segmentação trata:
- CR, LF, CRLF e separadores de parágrafo;
- marcas combinantes e caracteres Format;
- terminações ambíguas ATerm e STerm;
- contextos de números decimais e iniciais em maiúsculas;
- aspas de fechamento, espaços e sinais de continuação;
- terminadores CJK.

`frases()` preserva o texto original: os espaços finais e o separador de parágrafo pertencentes à frase permanecem no segmento anterior, conforme as regras padrão. A concatenação das partes devolve o texto original. Texto vazio resulta em lista vazia.

O padrão Unicode não contém uma lista universal de abreviações, portanto não reconhece todos os casos como “Sr.” ou “Mr.” de maneira linguística. O algoritmo evita alguns falsos limites por contexto (por exemplo, ponto entre letra e maiúscula), mas customização por idioma exigiria regras adicionais.

## Conformidade

A CI executa o corpus oficial `SentenceBreakTest.txt` do Unicode 18.0.0 em harness C++ nativo, em Linux e Windows, além da equivalência interpretador/BRC1 para `frases()`.

Fontes:
- UAX #29, revisão 49: https://www.unicode.org/reports/tr29/tr29-49.html
- UCD 18.0.0: https://www.unicode.org/Public/18.0.0/ucd/
- Unicode Terms of Use: https://www.unicode.org/terms_of_use.html
