# Fase 26 — Unicode 18.0.0: UAX #29 e normalização

O runtime BR usa tabelas geradas a partir do Unicode Character Database 18.0.0, publicado em 16 de setembro de 2026.

## Segmentação

A segmentação de grafemas estendidos implementa as regras GB3–GB13 e GB999 da revisão 49 do UAX #29. Os valores de Grapheme_Cluster_Break, Indic_Conjunct_Break e Extended_Pictographic vêm dos arquivos normativos da versão 18.0.0. Índices, fatias, substituições e iteração por texto usam essas fronteiras.

## Normalização canônica

Textos podem chamar `.normalizar("NFC")` ou `.normalizar("NFD")`. A implementação executa decomposição canônica recursiva, decomposição/composição algorítmica Hangul, ordenação canônica por Canonical_Combining_Class e recomposição com Full_Composition_Exclusion.

A normalização é explícita: igualdade, busca e armazenamento não alteram texto automaticamente. NFC/NFD não removem marcas nem fazem equivalência de compatibilidade; NFKC/NFKD não fazem parte desta fase.

## Conformidade

A CI executa os corpora oficiais `GraphemeBreakTest.txt` (UAX #29) e `NormalizationTest.txt` (UAX #15) em um harness C++ nativo, além do teste BR executado pelo interpretador e BRC1.

## Fontes e licença

- UAX #29, revisão 49: https://www.unicode.org/reports/tr29/tr29-49.html
- UAX #15, revisão 58: https://www.unicode.org/reports/tr15/tr15-58.html
- Unicode Character Database 18.0.0: https://www.unicode.org/Public/18.0.0/ucd/
- Unicode Terms of Use: https://www.unicode.org/terms_of_use.html

O arquivo `runtime/include/unicode_18.hpp` contém as tabelas estáticas incorporadas; nenhum interpretador Python, biblioteca ICU ou serviço externo é necessário em tempo de execução.
