# Fase 27 — Quebra de palavras Unicode 18

A BR disponibiliza `texto.palavras()`, que retorna uma lista de segmentos com conteúdo alfabético, numérico, Katakana, conectores de palavras, indicadores regionais ou pictogramas.

A segmentação usa a propriedade `Word_Break` e `Alphabetic` do Unicode Character Database 18.0.0 e implementa as regras WB3–WB16 e WB999 do UAX #29, incluindo CR/LF, WSegSpace, ignoráveis, letras hebraicas, apóstrofos, pontuação numérica, Katakana, ExtendNumLet, pares de indicadores regionais e ZWJ + Extended_Pictographic.

O UAX #29 fornece fronteiras padrão, não um dicionário linguístico universal. Para alfabetos e idiomas sem separação por espaços (por exemplo, Han), a BR retorna segmentos conforme as fronteiras padrão Unicode; isso não equivale a um analisador morfológico ou segmentador lexical baseado em dicionário.

## Conformidade

A CI compila um harness C++ nativo e verifica o corpus oficial `WordBreakTest.txt` do Unicode 18.0.0 no Linux e no Windows. O teste BR executa `palavras()` em interpretador e BRC1 e compara as saídas.

Fontes:
- UAX #29, revisão 49: https://www.unicode.org/reports/tr29/tr29-49.html
- UCD 18.0.0: https://www.unicode.org/Public/18.0.0/ucd/
- Unicode Terms of Use: https://www.unicode.org/terms_of_use.html
