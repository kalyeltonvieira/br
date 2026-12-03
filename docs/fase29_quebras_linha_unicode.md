# Fase 29 — Oportunidades de quebra de linha Unicode 18

A BR oferece `texto.pontos_quebra_linha()` e `texto.pontos_quebra_obrigatorios()`, implementados em C++ nativo e disponíveis no interpretador e na VM BRC1.

Os métodos retornam posições em **bytes UTF-8**, não índices de caracteres, grafemas ou colunas visuais:
- `pontos_quebra_linha()`: oportunidades permitidas, incluindo as obrigatórias.
- `pontos_quebra_obrigatorios()`: limites após quebras explícitas e o fim do texto.

O algoritmo segue Unicode Standard Annex #14, Unicode 18.0.0, revisão 57. Inclui resolução LB1 e regras LB2–LB31, cobrindo espaços, quebras explícitas, aspas, hifens, números, blocos Hangul, sílabas Brahmicas, indicadores regionais e emoji.

A API não escolhe a quebra final por largura de tela. Medição de fonte, ajuste da linha ao espaço disponível, justificação e hifenização linguística não fazem parte do UAX #14. Para idiomas como tailandês, a detecção de fronteiras linguísticas ideais pode exigir análise contextual/dicionário; esta fase não adiciona um segmentador lexical.

## Conformidade

A CI compila um harness C++ nativo e executa o corpus oficial `LineBreakTest.txt` do UCD 18.0.0 em Linux e Windows, além de comparar a nova API no interpretador e no BRC1.

Fontes normativas:
- UAX #14, revisão 57: https://www.unicode.org/reports/tr14/tr14-57.html
- LineBreak.txt e LineBreakTest.txt, UCD 18.0.0: https://www.unicode.org/Public/18.0.0/ucd/
- Unicode Terms of Use: https://www.unicode.org/terms_of_use.html
