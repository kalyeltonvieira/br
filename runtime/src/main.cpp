// Runtime Nativo BR - Lexer → Parser → AST → VMBR
// Executor C++17 oficial da linguagem BR.
#include <iostream>
#include <string>
#include <vector>
#include <fstream>
#include <filesystem>
#include <sstream>
#include <map>
#include <set>
#include <cmath>
#include <cstdlib>
#include <algorithm>
#include <memory>
#include <functional>
#include <utility>
#include <stdexcept>
#include <regex>
#include <thread>
#include <future>
#include <optional>
#include <exception>
#include <chrono>
#include <iomanip>
#include <cstdint>
#include <limits>
#include <cstring>
#include <variant>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <unordered_map>
#include <unordered_set>
// Winsock2 deve ser incluído antes de windows.h (incluído por servico_gui.h).
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

#include "servico_arquivo.h"
#include "servico_rede.h"
#include "servico_gui.h"
#include "../include/colecao_cow.hpp"
#include "sqlite_servico.cpp"
#include "../include/unicode_18.hpp"
#include "../include/linebreak_18.hpp"

// Instância única compartilhada pelo interpretador e pela VM BRC1.
static ServicoGUI& obterServicoGUIBR() {
    static ServicoGUI servico;
    return servico;
}

#define VERSAO_BR "3.0.0"
#define MAX_PILHA 10000
#define MAX_CALL_DEPTH 128

// HTTP sockets usados pelo servidor nativo embutido.
#ifdef _WIN32
    #if defined(_MSC_VER)
        #pragma comment(lib, "ws2_32.lib")
    #endif
#else
    #include <sys/socket.h>
    #include <sys/types.h>
    #include <netinet/in.h>
    #include <arpa/inet.h>
    #include <unistd.h>
#endif

enum TipoToken {
    PALAVRA_RESERVADA, IDENTIFICADOR, TEXTO, FSTRING, INTEIRO, NUMERO, OPERADOR,
    PAREN_ESQ, PAREN_DIR, COLCHETE_ESQ, COLCHETE_DIR, CHAVE_ESQ, CHAVE_DIR,
    PONTO, VIRGULA, DOIS_PONTOS, ARROBA,
    FIM_DE_ARQUIVO, NOVA_LINHA, INDENTAR, DESINDENTAR, PONTO_E_VIRGULA
};

struct Token {
    TipoToken tipo;
    std::string valor;
    int linha, coluna;
    Token() : tipo(FIM_DE_ARQUIVO), linha(0), coluna(0) {}
    Token(TipoToken t, const std::string& v, int l, int c) : tipo(t), valor(v), linha(l), coluna(c) {}
};

enum TipoValor {
    VAL_INTEIRO, VAL_DECIMAL, VAL_TEXTO, VAL_BOOLEANO,
    VAL_NULO, VAL_LISTA, VAL_TUPLA, VAL_CONJUNTO, VAL_MAPA, VAL_REGISTRO,
    VAL_FUNCAO, VAL_CLASSE, VAL_MODULO, VAL_INSTANCIA, VAL_TAREFA,
    VAL_GERADOR, VAL_CLOSURE_BC
};

struct ErroRuntime {
    std::string mensagem;
    int linha, coluna;
    ErroRuntime(const std::string& msg, int l = 0, int c = 0) : mensagem(msg), linha(l), coluna(c) {}
};

struct NoAST;
struct TarefaBR;
struct GeradorBR;
struct ModuloBR;
struct Valor;
struct ClosureBRC1;
using CallbackValorRastreadoBR = std::function<void(const Valor&)>;
static bool tarefaBRCompartilhavel(const std::shared_ptr<TarefaBR>& tarefa) noexcept;
static bool geradorBRCompartilhavel(const std::shared_ptr<GeradorBR>& gerador) noexcept;
static void percorrerCapturasTarefaBR(const std::shared_ptr<TarefaBR>& tarefa, const CallbackValorRastreadoBR& callback);
static void percorrerCapturasGeradorBR(const std::shared_ptr<GeradorBR>& gerador, const CallbackValorRastreadoBR& callback);

struct FuncaoBR {
    std::string nome;
    std::vector<std::string> parametros;
    NoAST* corpoAST;
    bool eTarefa;
    bool eGeradora;
    std::shared_ptr<NoAST> donoAST;
    std::weak_ptr<ModuloBR> modulo;
    std::shared_ptr<std::vector<std::map<std::string, Valor>>> ambienteCapturado;
    FuncaoBR(const std::string& n)
        : nome(n), corpoAST(nullptr), eTarefa(false), eGeradora(false) {}
};

struct ClasseBR {
    std::string nome, classeMae;
    std::vector<std::string> campos;
    std::map<std::string, std::shared_ptr<FuncaoBR>> metodos;
    std::shared_ptr<NoAST> donoAST;
    std::weak_ptr<ModuloBR> modulo;
    ClasseBR(const std::string& n) : nome(n) {}
};

struct ModuloBR {
    std::string nome, caminho;
    std::map<std::string, class Valor> exportacoes;
    std::map<std::string, class Valor> ambiente;
    std::shared_ptr<NoAST> arvore;
    bool carregando;
    ModuloBR(const std::string& n) : nome(n), carregando(false) {}
};

struct Valor {
    TipoValor tipo;
    int64_t inteiro;
    double decimal;
    std::string texto;
    bool booleano;
    br::CowVector<Valor> lista;
    br::CowMap<std::string, Valor> registro;
    std::shared_ptr<FuncaoBR> funcao;
    std::shared_ptr<ClasseBR> classe;
    std::shared_ptr<ModuloBR> modulo;
    std::shared_ptr<std::map<std::string, Valor>> camposInstancia;
    std::shared_ptr<TarefaBR> tarefa;
    std::shared_ptr<GeradorBR> gerador;
    std::shared_ptr<ClosureBRC1> closureBC;
    
    Valor() : tipo(VAL_NULO), inteiro(0), decimal(0.0), booleano(false) {}

    // Tipos gerenciados só compartilham buffers quando publicam um rastreador
    // completo das capturas e dos valores que mantêm vivos.
    bool cowCompartilhavel() const noexcept {
        switch (tipo) {
            case VAL_INTEIRO: case VAL_DECIMAL: case VAL_TEXTO:
            case VAL_BOOLEANO: case VAL_NULO:
            case VAL_FUNCAO: case VAL_CLASSE: case VAL_MODULO:
            case VAL_INSTANCIA: case VAL_CLOSURE_BC:
                return true;
            case VAL_LISTA: case VAL_TUPLA: case VAL_CONJUNTO: case VAL_MAPA:
                return lista.podeCompartilhar();
            case VAL_REGISTRO: return registro.podeCompartilhar();
            case VAL_TAREFA: return tarefaBRCompartilhavel(tarefa);
            case VAL_GERADOR: return geradorBRCompartilhavel(gerador);
            default: return false;
        }
    }
    
    static Valor criarInteiro(int64_t v) { Valor val; val.tipo = VAL_INTEIRO; val.inteiro = v; return val; }
    static Valor criarDecimal(double v) { Valor val; val.tipo = VAL_DECIMAL; val.decimal = v; return val; }
    static Valor criarTexto(const std::string& v) { Valor val; val.tipo = VAL_TEXTO; val.texto = v; return val; }
    static Valor criarBooleano(bool v) { Valor val; val.tipo = VAL_BOOLEANO; val.booleano = v; return val; }
    static Valor criarNulo() { return Valor(); }
    static Valor criarLista() { Valor val; val.tipo = VAL_LISTA; return val; }
    static Valor criarTupla() { Valor val; val.tipo = VAL_TUPLA; return val; }
    static Valor criarConjunto() { Valor val; val.tipo = VAL_CONJUNTO; return val; }
    static Valor criarMapa() { Valor val; val.tipo = VAL_MAPA; return val; }
    static Valor criarRegistro() { Valor val; val.tipo = VAL_REGISTRO; return val; }
    static Valor criarFuncao(std::shared_ptr<FuncaoBR> fn) { Valor val; val.tipo = VAL_FUNCAO; val.funcao = fn; return val; }
    static Valor criarClasse(std::shared_ptr<ClasseBR> c) { Valor val; val.tipo = VAL_CLASSE; val.classe = c; return val; }
    static Valor criarModulo(std::shared_ptr<ModuloBR> m) { Valor val; val.tipo = VAL_MODULO; val.modulo = m; return val; }
    static Valor criarInstancia(std::shared_ptr<ClasseBR> c) {
        Valor val; val.tipo = VAL_INSTANCIA; val.classe = c;
        val.camposInstancia = std::make_shared<std::map<std::string, Valor>>();
        if (c) for (const auto& campo : c->campos) (*val.camposInstancia)[campo] = Valor::criarNulo();
        return val;
    }
    static Valor criarTarefa(std::shared_ptr<TarefaBR> t) { Valor val; val.tipo = VAL_TAREFA; val.tarefa = t; return val; }
    static Valor criarGerador(std::shared_ptr<GeradorBR> g) { Valor val; val.tipo = VAL_GERADOR; val.gerador = std::move(g); return val; }
    static Valor criarClosureBC(std::shared_ptr<ClosureBRC1> fn) { Valor val; val.tipo = VAL_CLOSURE_BC; val.closureBC = std::move(fn); return val; }
    
    std::string paraTexto() const {
        switch (tipo) {
            case VAL_INTEIRO: return std::to_string(inteiro);
            case VAL_DECIMAL: {
                std::string s = std::to_string(decimal);
                size_t p = s.find_last_not_of('0');
                if (p != std::string::npos && s[p] == '.') p--;
                return s.substr(0, p + 1);
            }
            case VAL_TEXTO: return texto;
            case VAL_BOOLEANO: return booleano ? "verdadeiro" : "falso";
            case VAL_NULO: return "nulo";
            case VAL_LISTA: case VAL_TUPLA: case VAL_CONJUNTO: {
                std::string r = tipo == VAL_TUPLA ? "(" : (tipo == VAL_CONJUNTO ? "conjunto{" : "[");
                for (size_t i = 0; i < lista.size(); i++) {
                    if (i > 0) r += ", ";
                    r += lista[i].paraTexto();
                }
                if (tipo == VAL_TUPLA) {
                    if (lista.size() == 1) r += ",";
                    return r + ")";
                }
                return r + (tipo == VAL_CONJUNTO ? "}" : "]");
            }
            case VAL_MAPA: {
                std::string r = "mapa{";
                for (size_t i = 0; i + 1 < lista.size(); i += 2) {
                    if (i) r += ", ";
                    r += lista[i].paraTexto() + ": " + lista[i + 1].paraTexto();
                }
                return r + "}";
            }
            case VAL_REGISTRO: {
                std::string r = "{";
                bool primeiro = true;
                for (auto& [k, v] : registro) {
                    if (!primeiro) r += ", ";
                    r += k + ": " + v.paraTexto();
                    primeiro = false;
                }
                return r + "}";
            }
            case VAL_INSTANCIA: return classe ? "<" + classe->nome + ">" : "<instancia>";
            case VAL_TAREFA: return "<tarefa>";
            case VAL_GERADOR: return "<gerador>";
            case VAL_CLOSURE_BC: return "<função>";
            default: return "<objeto>";
        }
    }
    
    double paraNumero() const {
        switch (tipo) {
            case VAL_INTEIRO: return (double)inteiro;
            case VAL_DECIMAL: return decimal;
            case VAL_TEXTO: { try { return std::stod(texto); } catch (...) { return 0; } }
            case VAL_BOOLEANO: return booleano ? 1.0 : 0.0;
            default: return 0;
        }
    }
    
    bool paraBooleano() const {
        switch (tipo) {
            case VAL_BOOLEANO: return booleano;
            case VAL_NULO: return false;
            case VAL_INTEIRO: return inteiro != 0;
            case VAL_DECIMAL: return decimal != 0.0;
            case VAL_TEXTO: return !texto.empty();
            case VAL_LISTA: case VAL_TUPLA: case VAL_CONJUNTO: return !lista.empty();
            case VAL_MAPA: return !lista.empty();
            case VAL_REGISTRO: return !registro.empty();
            case VAL_TAREFA: return static_cast<bool>(tarefa);
            case VAL_CLOSURE_BC: return static_cast<bool>(closureBC);
            default: return true;
        }
    }
};

static bool mesmoElementoConjuntoBR(const Valor& a, const Valor& b) {
    return a.tipo == b.tipo && a.paraTexto() == b.paraTexto();
}

static void inserirElementoConjuntoBR(Valor& conjunto, const Valor& item) {
    if (conjunto.tipo != VAL_CONJUNTO)
        throw ErroRuntime("A operação exige um conjunto");
    for (const auto& existente : conjunto.lista)
        if (mesmoElementoConjuntoBR(existente, item)) return;
    conjunto.lista.push_back(item);
}

static Valor criarTuplaDeValoresBR(const std::vector<Valor>& valores) {
    Valor tupla = Valor::criarTupla();
    for (const auto& valor : valores) tupla.lista.push_back(valor);
    return tupla;
}

static Valor criarConjuntoDeValoresBR(const std::vector<Valor>& valores) {
    Valor conjunto = Valor::criarConjunto();
    for (const auto& valor : valores) inserirElementoConjuntoBR(conjunto, valor);
    return conjunto;
}

static bool chaveMapaValidaBR(const Valor& chave) {
    return chave.tipo == VAL_TEXTO || chave.tipo == VAL_INTEIRO ||
           chave.tipo == VAL_DECIMAL || chave.tipo == VAL_BOOLEANO;
}

static bool mesmasChavesMapaBR(const Valor& a, const Valor& b) {
    if (a.tipo != b.tipo) return false;
    switch (a.tipo) {
        case VAL_TEXTO: return a.texto == b.texto;
        case VAL_INTEIRO: return a.inteiro == b.inteiro;
        case VAL_DECIMAL: return a.decimal == b.decimal;
        case VAL_BOOLEANO: return a.booleano == b.booleano;
        default: return false;
    }
}

static size_t localizarChaveMapaBR(const Valor& mapa, const Valor& chave) {
    if (mapa.tipo != VAL_MAPA) throw ErroRuntime("A operação exige um mapa");
    if (!chaveMapaValidaBR(chave))
        throw ErroRuntime("Chave de mapa deve ser texto, inteiro, decimal ou booleano");
    for (size_t i = 0; i + 1 < mapa.lista.size(); i += 2)
        if (mesmasChavesMapaBR(mapa.lista[i], chave)) return i;
    return static_cast<size_t>(-1);
}

static Valor obterMapaBR(const Valor& mapa, const Valor& chave) {
    const size_t posicao = localizarChaveMapaBR(mapa, chave);
    return posicao == static_cast<size_t>(-1) ? Valor::criarNulo() : mapa.lista[posicao + 1];
}

static void definirMapaBR(Valor& mapa, const Valor& chave, const Valor& valor) {
    const size_t posicao = localizarChaveMapaBR(mapa, chave);
    if (posicao == static_cast<size_t>(-1)) {
        mapa.lista.push_back(chave);
        mapa.lista.push_back(valor);
    } else mapa.lista.definir(posicao + 1, valor);
}

static bool removerMapaBR(Valor& mapa, const Valor& chave) {
    const size_t posicao = localizarChaveMapaBR(mapa, chave);
    if (posicao == static_cast<size_t>(-1)) return false;
    mapa.lista.erase(mapa.lista.begin() + static_cast<std::ptrdiff_t>(posicao + 1));
    mapa.lista.erase(mapa.lista.begin() + static_cast<std::ptrdiff_t>(posicao));
    return true;
}

static bool valorContemBR(const Valor& colecao, const Valor& procurado) {
    if (colecao.tipo == VAL_MAPA)
        return localizarChaveMapaBR(colecao, procurado) != static_cast<size_t>(-1);
    if (colecao.tipo == VAL_TEXTO)
        return colecao.texto.find(procurado.paraTexto()) != std::string::npos;
    if (colecao.tipo == VAL_LISTA || colecao.tipo == VAL_TUPLA || colecao.tipo == VAL_CONJUNTO) {
        for (const auto& item : colecao.lista)
            if (item.tipo == procurado.tipo && item.paraTexto() == procurado.paraTexto()) return true;
        return false;
    }
    if (colecao.tipo == VAL_REGISTRO && procurado.tipo == VAL_TEXTO)
        return colecao.registro.find(procurado.texto) != colecao.registro.end();
    throw ErroRuntime("'contém' exige texto, lista, tupla, conjunto, mapa ou registro à esquerda");
}

struct FaixaFatiaBR {
    int64_t inicio;
    int64_t fim;
    int64_t passo;
    std::vector<int64_t> indices;
};

// Retorna os offsets dos pontos de código Unicode (não dos bytes).
// Sequências UTF-8 inválidas são rejeitadas para nunca cortar um caractere ao meio.
static std::vector<size_t> limitesUTF8BR(const std::string& texto, int linha) {
    std::vector<size_t> limites;
    limites.reserve(texto.size() + 1);
    limites.push_back(0);
    size_t i = 0;
    while (i < texto.size()) {
        const auto byte = static_cast<unsigned char>(texto[i]);
        size_t quantidade = 0;
        if (byte <= 0x7F) quantidade = 1;
        else if (byte >= 0xC2 && byte <= 0xDF) quantidade = 2;
        else if (byte >= 0xE0 && byte <= 0xEF) quantidade = 3;
        else if (byte >= 0xF0 && byte <= 0xF4) quantidade = 4;
        else throw ErroRuntime("Texto contém sequência UTF-8 inválida", linha);
        if (i + quantidade > texto.size())
            throw ErroRuntime("Texto contém sequência UTF-8 incompleta", linha);
        for (size_t j = 1; j < quantidade; ++j) {
            const auto continuacao = static_cast<unsigned char>(texto[i + j]);
            if (continuacao < 0x80 || continuacao > 0xBF)
                throw ErroRuntime("Texto contém sequência UTF-8 inválida", linha);
        }
        if (quantidade == 3) {
            const auto segundo = static_cast<unsigned char>(texto[i + 1]);
            if ((byte == 0xE0 && segundo < 0xA0) || (byte == 0xED && segundo > 0x9F))
                throw ErroRuntime("Texto contém ponto de código UTF-8 inválido", linha);
        } else if (quantidade == 4) {
            const auto segundo = static_cast<unsigned char>(texto[i + 1]);
            if ((byte == 0xF0 && segundo < 0x90) || (byte == 0xF4 && segundo > 0x8F))
                throw ErroRuntime("Texto contém ponto de código UTF-8 inválido", linha);
        }
        i += quantidade;
        limites.push_back(i);
    }
    return limites;
}


// Unicode 18.0.0: segmentação oficial de grafemas estendidos (UAX #29 rev. 49).
static std::vector<size_t> limitesGrafemasUTF8BR(const std::string& texto, int linha) {
    try { return unicode18::graphemeBoundaries(texto); }
    catch (const std::exception& e) { throw ErroRuntime(e.what(), linha); }
}

static int64_t quantidadePontosCodigoUTF8BR(const std::string& texto, int linha) {
    const auto limites = limitesUTF8BR(texto, linha);
    return static_cast<int64_t>(limites.size() - 1);
}

static int64_t quantidadeGrafemasUTF8BR(const std::string& texto, int linha) {
    const auto limites = limitesGrafemasUTF8BR(texto, linha);
    return static_cast<int64_t>(limites.size() - 1);
}

static int64_t converterLimiteFatiaBR(const Valor& valor, int64_t tamanho,
                                      int64_t padrao, int64_t minimo,
                                      int64_t maximo, int linha) {
    if (valor.tipo == VAL_NULO) return padrao;
    const double numero = valor.paraNumero();
    if (!std::isfinite(numero))
        throw ErroRuntime("Limite de fatia precisa ser um número finito", linha);
    const long double truncado = std::trunc(static_cast<long double>(numero));
    int64_t indice;
    if (truncado >= static_cast<long double>(std::numeric_limits<int64_t>::max()))
        indice = std::numeric_limits<int64_t>::max();
    else if (truncado <= static_cast<long double>(std::numeric_limits<int64_t>::min()))
        indice = std::numeric_limits<int64_t>::min();
    else
        indice = static_cast<int64_t>(truncado);
    if (indice < 0 && indice >= -tamanho) indice += tamanho;
    else if (indice < -tamanho) indice = minimo;
    return std::max<int64_t>(minimo, std::min<int64_t>(maximo, indice));
}

static FaixaFatiaBR resolverFatiaTamanhoBR(int64_t tamanho, const Valor& inicio,
                                           const Valor& fim, const Valor& passo,
                                           int linha) {
    int64_t incremento = 1;
    if (passo.tipo != VAL_NULO) {
        const double numero = passo.paraNumero();
        if (!std::isfinite(numero))
            throw ErroRuntime("Passo de fatia precisa ser um número finito", linha);
        const long double truncado = std::trunc(static_cast<long double>(numero));
        if (truncado >= static_cast<long double>(std::numeric_limits<int64_t>::max()))
            incremento = std::numeric_limits<int64_t>::max();
        else if (truncado <= static_cast<long double>(std::numeric_limits<int64_t>::min()))
            incremento = std::numeric_limits<int64_t>::min();
        else
            incremento = static_cast<int64_t>(truncado);
        if (incremento == 0)
            throw ErroRuntime("O passo de uma fatia não pode ser zero", linha);
    }

    FaixaFatiaBR faixa{};
    faixa.passo = incremento;
    if (incremento > 0) {
        faixa.inicio = converterLimiteFatiaBR(inicio, tamanho, 0, 0, tamanho, linha);
        faixa.fim = converterLimiteFatiaBR(fim, tamanho, tamanho, 0, tamanho, linha);
        for (int64_t i = faixa.inicio; i < faixa.fim;) {
            faixa.indices.push_back(i);
            if (incremento >= faixa.fim - i) break;
            i += incremento;
        }
    } else {
        faixa.inicio = converterLimiteFatiaBR(inicio, tamanho, tamanho - 1, -1, tamanho - 1, linha);
        faixa.fim = converterLimiteFatiaBR(fim, tamanho, -1, -1, tamanho - 1, linha);
        for (int64_t i = faixa.inicio; i > faixa.fim;) {
            faixa.indices.push_back(i);
            if (incremento <= faixa.fim - i) break;
            i += incremento;
        }
    }
    return faixa;
}

static FaixaFatiaBR resolverFatiaListaBR(const Valor& objeto, const Valor& inicio,
                                         const Valor& fim, const Valor& passo,
                                         int linha) {
    if (objeto.tipo != VAL_LISTA)
        throw ErroRuntime("Fatia exige uma lista", linha);
    return resolverFatiaTamanhoBR(static_cast<int64_t>(objeto.lista.size()),
                                  inicio, fim, passo, linha);
}

static Valor acessarIndiceTextoUTF8BR(const Valor& objeto, const Valor& indice,
                                      int linha) {
    if (objeto.tipo != VAL_TEXTO)
        throw ErroRuntime("Índice de texto inválido", linha);
    const auto limites = limitesGrafemasUTF8BR(objeto.texto, linha);
    const int64_t tamanho = static_cast<int64_t>(limites.size() - 1);
    const double numero = indice.paraNumero();
    if (!std::isfinite(numero))
        throw ErroRuntime("Índice de texto precisa ser um número finito", linha);
    const long double truncado = std::trunc(static_cast<long double>(numero));
    if (truncado < static_cast<long double>(std::numeric_limits<int64_t>::min()) ||
        truncado > static_cast<long double>(std::numeric_limits<int64_t>::max()))
        throw ErroRuntime("Índice fora do texto", linha);
    int64_t posicao = static_cast<int64_t>(truncado);
    if (posicao < 0) posicao += tamanho;
    if (posicao < 0 || posicao >= tamanho)
        throw ErroRuntime("Índice fora do texto", linha);
    const size_t inicioByte = limites[static_cast<size_t>(posicao)];
    const size_t fimByte = limites[static_cast<size_t>(posicao + 1)];
    return Valor::criarTexto(objeto.texto.substr(inicioByte, fimByte - inicioByte));
}

static Valor fatiarListaBR(const Valor& objeto, const Valor& inicio,
                           const Valor& fim, const Valor& passo, int linha) {
    const FaixaFatiaBR faixa = resolverFatiaListaBR(objeto, inicio, fim, passo, linha);
    Valor resultado = Valor::criarLista();
    for (int64_t indice : faixa.indices)
        resultado.lista.push_back(objeto.lista[static_cast<size_t>(indice)]);
    return resultado;
}

static Valor fatiarTextoUTF8BR(const Valor& objeto, const Valor& inicio,
                               const Valor& fim, const Valor& passo, int linha) {
    if (objeto.tipo != VAL_TEXTO)
        throw ErroRuntime("Fatia de texto exige um texto", linha);
    const auto limites = limitesGrafemasUTF8BR(objeto.texto, linha);
    const FaixaFatiaBR faixa = resolverFatiaTamanhoBR(
        static_cast<int64_t>(limites.size() - 1), inicio, fim, passo, linha);
    std::string resultado;
    for (int64_t indice : faixa.indices) {
        const size_t a = limites[static_cast<size_t>(indice)];
        const size_t b = limites[static_cast<size_t>(indice + 1)];
        resultado.append(objeto.texto, a, b - a);
    }
    return Valor::criarTexto(resultado);
}

static Valor atribuirFatiaListaBR(const Valor& objeto, const Valor& inicio,
                                  const Valor& fim, const Valor& passo,
                                  const Valor& substitutos, int linha) {
    if (objeto.tipo != VAL_LISTA)
        throw ErroRuntime("Atribuição por fatia exige uma lista", linha);
    if (substitutos.tipo != VAL_LISTA)
        throw ErroRuntime("O valor atribuído a uma fatia precisa ser uma lista", linha);
    const FaixaFatiaBR faixa = resolverFatiaListaBR(objeto, inicio, fim, passo, linha);
    Valor resultado = Valor::criarLista();
    if (faixa.passo == 1) {
        const int64_t fimSubstituicao = std::max(faixa.inicio, faixa.fim);
        for (int64_t i = 0; i < faixa.inicio; ++i)
            resultado.lista.push_back(objeto.lista[static_cast<size_t>(i)]);
        for (const auto& item : substitutos.lista) resultado.lista.push_back(item);
        for (int64_t i = fimSubstituicao; i < static_cast<int64_t>(objeto.lista.size()); ++i)
            resultado.lista.push_back(objeto.lista[static_cast<size_t>(i)]);
        return resultado;
    }
    if (substitutos.lista.size() != faixa.indices.size())
        throw ErroRuntime("Atribuição com passo exige a mesma quantidade de elementos selecionados", linha);
    for (const auto& item : objeto.lista) resultado.lista.push_back(item);
    for (size_t i = 0; i < faixa.indices.size(); ++i)
        resultado.lista.definir(static_cast<size_t>(faixa.indices[i]), substitutos.lista[i]);
    return resultado;
}

static Valor atribuirFatiaTextoUTF8BR(const Valor& objeto, const Valor& inicio,
                                      const Valor& fim, const Valor& passo,
                                      const Valor& substitutos, int linha) {
    if (objeto.tipo != VAL_TEXTO)
        throw ErroRuntime("Atribuição por fatia exige um texto", linha);
    if (substitutos.tipo != VAL_TEXTO)
        throw ErroRuntime("O valor atribuído a uma fatia de texto precisa ser texto", linha);
    const auto limites = limitesGrafemasUTF8BR(objeto.texto, linha);
    const auto novosLimites = limitesGrafemasUTF8BR(substitutos.texto, linha);
    const FaixaFatiaBR faixa = resolverFatiaTamanhoBR(
        static_cast<int64_t>(limites.size() - 1), inicio, fim, passo, linha);
    std::string resultado;
    if (faixa.passo == 1) {
        const int64_t fimSubstituicao = std::max(faixa.inicio, faixa.fim);
        const size_t byteInicio = limites[static_cast<size_t>(faixa.inicio)];
        const size_t byteFim = limites[static_cast<size_t>(fimSubstituicao)];
        resultado.reserve(objeto.texto.size() + substitutos.texto.size());
        resultado.append(objeto.texto, 0, byteInicio);
        resultado += substitutos.texto;
        resultado.append(objeto.texto, byteFim, std::string::npos);
        return Valor::criarTexto(resultado);
    }
    if (novosLimites.size() - 1 != faixa.indices.size())
        throw ErroRuntime("Atribuição de texto com passo exige a mesma quantidade de caracteres selecionados", linha);
    std::vector<std::string> caracteres;
    caracteres.reserve(limites.size() - 1);
    for (size_t i = 0; i + 1 < limites.size(); ++i)
        caracteres.push_back(objeto.texto.substr(limites[i], limites[i + 1] - limites[i]));
    for (size_t i = 0; i < faixa.indices.size(); ++i) {
        const size_t a = novosLimites[i];
        const size_t b = novosLimites[i + 1];
        caracteres[static_cast<size_t>(faixa.indices[i])] =
            substitutos.texto.substr(a, b - a);
    }
    for (const auto& caractere : caracteres) resultado += caractere;
    return Valor::criarTexto(resultado);
}

static Valor fatiarValorBR(const Valor& objeto, const Valor& inicio,
                           const Valor& fim, const Valor& passo, int linha) {
    if (objeto.tipo == VAL_LISTA) return fatiarListaBR(objeto, inicio, fim, passo, linha);
    if (objeto.tipo == VAL_TEXTO) return fatiarTextoUTF8BR(objeto, inicio, fim, passo, linha);
    throw ErroRuntime("Fatia exige uma lista ou um texto", linha);
}

static Valor atribuirFatiaBR(const Valor& objeto, const Valor& inicio,
                             const Valor& fim, const Valor& passo,
                             const Valor& substitutos, int linha) {
    if (objeto.tipo == VAL_LISTA)
        return atribuirFatiaListaBR(objeto, inicio, fim, passo, substitutos, linha);
    if (objeto.tipo == VAL_TEXTO)
        return atribuirFatiaTextoUTF8BR(objeto, inicio, fim, passo, substitutos, linha);
    throw ErroRuntime("Atribuição por fatia exige uma lista ou um texto", linha);
}

using EscoposCompartilhadosBRC1 = std::vector<std::shared_ptr<std::map<std::string, Valor>>>;
struct ClosureBRC1 {
    std::string nomeCodigo;
    EscoposCompartilhadosBRC1 ambientes;
};

static std::atomic<size_t> brTrabalhadoresAtivos{0};
static std::atomic<size_t> brExecucoesPrincipaisAtivas{0};
static size_t coletarCiclosInterpretadorBR();
static size_t coletarCiclosBRC1BR();
struct GuardaExecucaoPrincipalBR {
    GuardaExecucaoPrincipalBR() { brExecucoesPrincipaisAtivas.fetch_add(1, std::memory_order_acq_rel); }
    ~GuardaExecucaoPrincipalBR() { brExecucoesPrincipaisAtivas.fetch_sub(1, std::memory_order_acq_rel); }
    GuardaExecucaoPrincipalBR(const GuardaExecucaoPrincipalBR&) = delete;
    GuardaExecucaoPrincipalBR& operator=(const GuardaExecucaoPrincipalBR&) = delete;
};
struct GuardaTrabalhadorBR {
    GuardaTrabalhadorBR() { brTrabalhadoresAtivos.fetch_add(1, std::memory_order_relaxed); }
    ~GuardaTrabalhadorBR() {
        const size_t anteriores=brTrabalhadoresAtivos.fetch_sub(1, std::memory_order_acq_rel);
        if (anteriores==1 && brExecucoesPrincipaisAtivas.load(std::memory_order_acquire)==0) {
            (void)coletarCiclosInterpretadorBR();
            (void)coletarCiclosBRC1BR();
        }
    }
    GuardaTrabalhadorBR(const GuardaTrabalhadorBR&) = delete;
    GuardaTrabalhadorBR& operator=(const GuardaTrabalhadorBR&) = delete;
};

// Coleta ciclos de closures e rastreia as referências que passam por
// ambientes lexicais, buffers COW, tarefas e geradores assíncronos.
// Valores mantidos fora desses nós são tratados como raízes externas.
class GerenciadorMemoriaBR {
    static std::mutex& mutexRegistro() { static std::mutex m; return m; }
    static std::vector<std::weak_ptr<FuncaoBR>>& funcoesRegistradas() {
        static std::vector<std::weak_ptr<FuncaoBR>> v; return v;
    }
    static std::vector<std::weak_ptr<ClosureBRC1>>& closuresBRC1Registradas() {
        static std::vector<std::weak_ptr<ClosureBRC1>> v; return v;
    }

    struct ReferenciasArmazenamentoBR {
        long proprietarios = 0;
        size_t referenciasInternas = 0;
        const Valor* representante = nullptr;
    };
    using MapaArmazenamentosBR = std::unordered_map<const void*, ReferenciasArmazenamentoBR>;

    template<typename Callback>
    static void percorrerValorFuncao(const Valor& valor, Callback&& callback,
                                     std::unordered_set<const void*>& visitados,
                                     MapaArmazenamentosBR* armazenamentos = nullptr) {
        switch (valor.tipo) {
            case VAL_FUNCAO:
                if (valor.funcao) callback(valor.funcao);
                break;
            case VAL_LISTA: case VAL_TUPLA: case VAL_CONJUNTO: case VAL_MAPA: {
                const void* id = valor.lista.identidadeArmazenamento();
                if (id && armazenamentos) {
                    auto& info = (*armazenamentos)[id];
                    info.proprietarios = valor.lista.proprietariosArmazenamento();
                    ++info.referenciasInternas;
                    if (!info.representante) info.representante = &valor;
                }
                if (!id || visitados.insert(id).second)
                    for (const auto& item : valor.lista) percorrerValorFuncao(item, callback, visitados, armazenamentos);
                break;
            }
            case VAL_REGISTRO: {
                const void* id = valor.registro.identidadeArmazenamento();
                if (id && armazenamentos) {
                    auto& info = (*armazenamentos)[id];
                    info.proprietarios = valor.registro.proprietariosArmazenamento();
                    ++info.referenciasInternas;
                    if (!info.representante) info.representante = &valor;
                }
                if (!id || visitados.insert(id).second)
                    for (const auto& item : valor.registro) percorrerValorFuncao(item.second, callback, visitados, armazenamentos);
                break;
            }
            case VAL_TAREFA: {
                const void* id = valor.tarefa.get();
                if (id && armazenamentos) {
                    auto& info = (*armazenamentos)[id];
                    info.proprietarios = valor.tarefa.use_count();
                    ++info.referenciasInternas;
                    if (!info.representante) info.representante = &valor;
                }
                if (id && visitados.insert(id).second)
                    percorrerCapturasTarefaBR(valor.tarefa, [&](const Valor& capturada) {
                        percorrerValorFuncao(capturada, callback, visitados, armazenamentos);
                    });
                break;
            }
            case VAL_GERADOR: {
                const void* id = valor.gerador.get();
                if (id && armazenamentos) {
                    auto& info = (*armazenamentos)[id];
                    info.proprietarios = valor.gerador.use_count();
                    ++info.referenciasInternas;
                    if (!info.representante) info.representante = &valor;
                }
                if (id && visitados.insert(id).second)
                    percorrerCapturasGeradorBR(valor.gerador, [&](const Valor& capturada) {
                        percorrerValorFuncao(capturada, callback, visitados, armazenamentos);
                    });
                break;
            }
            case VAL_INSTANCIA:
                if (valor.camposInstancia && visitados.insert(valor.camposInstancia.get()).second)
                    for (const auto& item : *valor.camposInstancia) percorrerValorFuncao(item.second, callback, visitados, armazenamentos);
                break;
            case VAL_CLASSE:
                if (valor.classe && visitados.insert(valor.classe.get()).second)
                    for (const auto& metodo : valor.classe->metodos) if (metodo.second) callback(metodo.second);
                break;
            case VAL_MODULO:
                if (valor.modulo && visitados.insert(valor.modulo.get()).second) {
                    for (const auto& item : valor.modulo->ambiente) percorrerValorFuncao(item.second, callback, visitados, armazenamentos);
                    for (const auto& item : valor.modulo->exportacoes) percorrerValorFuncao(item.second, callback, visitados, armazenamentos);
                }
                break;
            default: break;
        }
    }

    template<typename Callback>
    static void percorrerValorClosureBC(const Valor& valor, Callback&& callback,
                                        std::unordered_set<const void*>& visitados,
                                        MapaArmazenamentosBR* armazenamentos = nullptr) {
        switch (valor.tipo) {
            case VAL_CLOSURE_BC:
                if (valor.closureBC) callback(valor.closureBC);
                break;
            case VAL_LISTA: case VAL_TUPLA: case VAL_CONJUNTO: case VAL_MAPA: {
                const void* id = valor.lista.identidadeArmazenamento();
                if (id && armazenamentos) {
                    auto& info = (*armazenamentos)[id];
                    info.proprietarios = valor.lista.proprietariosArmazenamento();
                    ++info.referenciasInternas;
                    if (!info.representante) info.representante = &valor;
                }
                if (!id || visitados.insert(id).second)
                    for (const auto& item : valor.lista) percorrerValorClosureBC(item, callback, visitados, armazenamentos);
                break;
            }
            case VAL_REGISTRO: {
                const void* id = valor.registro.identidadeArmazenamento();
                if (id && armazenamentos) {
                    auto& info = (*armazenamentos)[id];
                    info.proprietarios = valor.registro.proprietariosArmazenamento();
                    ++info.referenciasInternas;
                    if (!info.representante) info.representante = &valor;
                }
                if (!id || visitados.insert(id).second)
                    for (const auto& item : valor.registro) percorrerValorClosureBC(item.second, callback, visitados, armazenamentos);
                break;
            }
            case VAL_TAREFA: {
                const void* id = valor.tarefa.get();
                if (id && armazenamentos) {
                    auto& info = (*armazenamentos)[id];
                    info.proprietarios = valor.tarefa.use_count();
                    ++info.referenciasInternas;
                    if (!info.representante) info.representante = &valor;
                }
                if (id && visitados.insert(id).second)
                    percorrerCapturasTarefaBR(valor.tarefa, [&](const Valor& capturada) {
                        percorrerValorClosureBC(capturada, callback, visitados, armazenamentos);
                    });
                break;
            }
            case VAL_GERADOR: {
                const void* id = valor.gerador.get();
                if (id && armazenamentos) {
                    auto& info = (*armazenamentos)[id];
                    info.proprietarios = valor.gerador.use_count();
                    ++info.referenciasInternas;
                    if (!info.representante) info.representante = &valor;
                }
                if (id && visitados.insert(id).second)
                    percorrerCapturasGeradorBR(valor.gerador, [&](const Valor& capturada) {
                        percorrerValorClosureBC(capturada, callback, visitados, armazenamentos);
                    });
                break;
            }
            case VAL_INSTANCIA:
                if (valor.camposInstancia && visitados.insert(valor.camposInstancia.get()).second)
                    for (const auto& item : *valor.camposInstancia) percorrerValorClosureBC(item.second, callback, visitados, armazenamentos);
                break;
            case VAL_MODULO:
                if (valor.modulo && visitados.insert(valor.modulo.get()).second) {
                    for (const auto& item : valor.modulo->ambiente) percorrerValorClosureBC(item.second, callback, visitados, armazenamentos);
                    for (const auto& item : valor.modulo->exportacoes) percorrerValorClosureBC(item.second, callback, visitados, armazenamentos);
                }
                break;
            default: break;
        }
    }

public:
    static void registrar(const std::shared_ptr<FuncaoBR>& funcao) {
        if (!funcao || !funcao->ambienteCapturado) return;
        std::lock_guard<std::mutex> guarda(mutexRegistro());
        funcoesRegistradas().push_back(funcao);
    }
    static void registrar(const std::shared_ptr<ClosureBRC1>& closure) {
        if (!closure) return;
        std::lock_guard<std::mutex> guarda(mutexRegistro());
        closuresBRC1Registradas().push_back(closure);
    }

    static size_t coletarFuncoesInterpretadas() {
        if (brTrabalhadoresAtivos.load(std::memory_order_acquire) != 0) return 0;
        std::lock_guard<std::mutex> guarda(mutexRegistro());
        auto& registro = funcoesRegistradas();
        std::vector<std::shared_ptr<FuncaoBR>> vivos;
        std::vector<std::weak_ptr<FuncaoBR>> restantes;
        vivos.reserve(registro.size()); restantes.reserve(registro.size());
        for (const auto& fraca : registro) if (auto forte = fraca.lock()) {
            vivos.push_back(std::move(forte)); restantes.push_back(fraca);
        }
        registro.swap(restantes);

        std::unordered_map<FuncaoBR*, size_t> referenciasInternas;
        MapaArmazenamentosBR armazenamentosContados;
        std::unordered_set<const void*> ambientesContados, containersContados;
        for (const auto& funcao : vivos) {
            if (!funcao->ambienteCapturado || !ambientesContados.insert(funcao->ambienteCapturado.get()).second) continue;
            for (const auto& escopo : *funcao->ambienteCapturado)
                for (const auto& item : escopo)
                    percorrerValorFuncao(item.second, [&](const std::shared_ptr<FuncaoBR>& alvo) {
                        ++referenciasInternas[alvo.get()];
                    }, containersContados, &armazenamentosContados);
        }

        std::unordered_map<FuncaoBR*, size_t> indices;
        for (size_t i=0;i<vivos.size();++i) indices[vivos[i].get()]=i;
        std::unordered_set<FuncaoBR*> alcancaveis;
        std::unordered_set<const void*> ambientesVisitados, containersVisitados;
        std::function<void(FuncaoBR*)> marcar = [&](FuncaoBR* atual) {
            if (!atual || !alcancaveis.insert(atual).second) return;
            auto indice=indices.find(atual); if(indice==indices.end()) return;
            const auto& ambiente=vivos[indice->second]->ambienteCapturado;
            if (!ambiente || !ambientesVisitados.insert(ambiente.get()).second) return;
            for (const auto& escopo : *ambiente)
                for (const auto& item : escopo)
                    percorrerValorFuncao(item.second, [&](const std::shared_ptr<FuncaoBR>& filho) {
                        marcar(filho.get());
                    }, containersVisitados);
        };
        for (const auto& funcao : vivos) {
            const size_t internas=referenciasInternas[funcao.get()];
            // Uma referência adicional é a mantida pelo vetor temporário 'vivos'.
            if (funcao->ambienteCapturado && funcao.use_count() > static_cast<long>(internas + 1))
                marcar(funcao.get());
        }

        // Um buffer compartilhado fora dos ambientes capturados é uma raiz.
        // A marcação usa seu próprio conjunto de visitados: o buffer pode já
        // ter sido percorrido na fase de contagem, mas precisa propagar alcance.
        std::unordered_set<const void*> containersRaizesVisitados;
        for (const auto& item : armazenamentosContados) {
            const auto& info = item.second;
            if (info.representante && info.proprietarios > static_cast<long>(info.referenciasInternas))
                percorrerValorFuncao(*info.representante, [&](const std::shared_ptr<FuncaoBR>& filho) {
                    marcar(filho.get());
                }, containersRaizesVisitados);
        }

        size_t coletadas=0;
        for (const auto& funcao : vivos) if (funcao->ambienteCapturado && !alcancaveis.count(funcao.get())) {
            funcao->ambienteCapturado.reset();
            ++coletadas;
        }
        return coletadas;
    }

    static size_t coletarClosuresBRC1() {
        if (brTrabalhadoresAtivos.load(std::memory_order_acquire) != 0) return 0;
        std::lock_guard<std::mutex> guarda(mutexRegistro());
        auto& registro = closuresBRC1Registradas();
        std::vector<std::shared_ptr<ClosureBRC1>> vivos;
        std::vector<std::weak_ptr<ClosureBRC1>> restantes;
        vivos.reserve(registro.size()); restantes.reserve(registro.size());
        for (const auto& fraca : registro) if (auto forte = fraca.lock()) {
            vivos.push_back(std::move(forte)); restantes.push_back(fraca);
        }
        registro.swap(restantes);

        std::unordered_map<ClosureBRC1*, size_t> referenciasInternas;
        MapaArmazenamentosBR armazenamentosContados;
        std::unordered_set<std::map<std::string,Valor>*> ambientesContados;
        std::unordered_set<const void*> containersContados;
        for (const auto& closure : vivos) for (const auto& ambiente : closure->ambientes) {
            if (!ambiente || !ambientesContados.insert(ambiente.get()).second) continue;
            for (const auto& item : *ambiente)
                percorrerValorClosureBC(item.second, [&](const std::shared_ptr<ClosureBRC1>& alvo) {
                    ++referenciasInternas[alvo.get()];
                }, containersContados, &armazenamentosContados);
        }

        std::unordered_map<ClosureBRC1*, size_t> indices;
        for (size_t i=0;i<vivos.size();++i) indices[vivos[i].get()]=i;
        std::unordered_set<ClosureBRC1*> alcancaveis;
        std::unordered_set<std::map<std::string,Valor>*> ambientesVisitados;
        std::unordered_set<const void*> containersVisitados;
        std::function<void(ClosureBRC1*)> marcar = [&](ClosureBRC1* atual) {
            if (!atual || !alcancaveis.insert(atual).second) return;
            auto indice=indices.find(atual); if(indice==indices.end()) return;
            for (const auto& ambiente : vivos[indice->second]->ambientes) {
                if (!ambiente || !ambientesVisitados.insert(ambiente.get()).second) continue;
                for (const auto& item : *ambiente)
                    percorrerValorClosureBC(item.second, [&](const std::shared_ptr<ClosureBRC1>& filho) {
                        marcar(filho.get());
                    }, containersVisitados);
            }
        };
        for (const auto& closure : vivos) {
            const size_t internas=referenciasInternas[closure.get()];
            if (!closure->ambientes.empty() && closure.use_count() > static_cast<long>(internas + 1))
                marcar(closure.get());
        }

        // Buffers mantidos por raízes externas também preservam as closures
        // que estão armazenadas neles, mesmo quando o buffer é compartilhado.
        // Não reutilizar containersVisitados da contagem, pois uma raiz pode
        // ter sido percorrida antes e ainda precisa propagar marcação.
        std::unordered_set<const void*> containersRaizesVisitados;
        for (const auto& item : armazenamentosContados) {
            const auto& info = item.second;
            if (info.representante && info.proprietarios > static_cast<long>(info.referenciasInternas))
                percorrerValorClosureBC(*info.representante, [&](const std::shared_ptr<ClosureBRC1>& filho) {
                    marcar(filho.get());
                }, containersRaizesVisitados);
        }

        size_t coletadas=0;
        for (const auto& closure : vivos) if (!closure->ambientes.empty() && !alcancaveis.count(closure.get())) {
            closure->ambientes.clear();
            ++coletadas;
        }
        return coletadas;
    }
};

static size_t coletarCiclosInterpretadorBR() { return GerenciadorMemoriaBR::coletarFuncoesInterpretadas(); }
static size_t coletarCiclosBRC1BR() { return GerenciadorMemoriaBR::coletarClosuresBRC1(); }

static Valor mapaHTTPParaRegistro(const std::map<std::string, std::string>& mapa) {
    Valor registro = Valor::criarRegistro();
    for (const auto& item : mapa)
        registro.registro.definir(item.first, Valor::criarTexto(item.second));
    return registro;
}

static Valor requisicaoHTTPParaValor(const RequisicaoHTTP& requisicao) {
    Valor valor = Valor::criarRegistro();
    valor.registro.definir("metodo", Valor::criarTexto(requisicao.metodo));
    valor.registro.definir("caminho", Valor::criarTexto(requisicao.caminho));
    valor.registro.definir("protocolo", Valor::criarTexto(requisicao.protocolo));
    valor.registro.definir("corpo", Valor::criarTexto(requisicao.corpo));
    valor.registro.definir("cabecalhos", mapaHTTPParaRegistro(requisicao.cabecalhos));
    valor.registro.definir("parametros", mapaHTTPParaRegistro(requisicao.parametros));
    valor.registro.definir("query", mapaHTTPParaRegistro(requisicao.query));
    return valor;
}

static const Valor* campoHTTP(const Valor& registro, const std::string& nome) {
    if (registro.tipo != VAL_REGISTRO) return nullptr;
    auto it = registro.registro.find(nome);
    return it == registro.registro.end() ? nullptr : &it->second;
}

static RespostaServidor valorParaRespostaHTTP(const Valor& valor) {
    RespostaServidor resposta;
    resposta.tipo_conteudo = "text/plain; charset=utf-8";
    if (valor.tipo == VAL_TEXTO) {
        resposta.conteudo = valor.texto;
        return resposta;
    }
    if (valor.tipo != VAL_REGISTRO) {
        if (valor.tipo != VAL_NULO) resposta.conteudo = valor.paraTexto();
        return resposta;
    }
    const Valor* codigo = campoHTTP(valor, "codigo");
    if (!codigo) codigo = campoHTTP(valor, "status");
    if (codigo && (codigo->tipo == VAL_INTEIRO || codigo->tipo == VAL_DECIMAL)) {
        const int status = static_cast<int>(codigo->paraNumero());
        if (status >= 100 && status <= 599) resposta.codigo = status;
    }
    const Valor* corpo = campoHTTP(valor, "corpo");
    if (!corpo) corpo = campoHTTP(valor, "conteudo");
    if (!corpo) corpo = campoHTTP(valor, "body");
    if (corpo && corpo->tipo != VAL_NULO) resposta.conteudo = corpo->paraTexto();
    const Valor* tipo = campoHTTP(valor, "tipo_conteudo");
    if (!tipo) tipo = campoHTTP(valor, "tipo");
    if (!tipo) tipo = campoHTTP(valor, "content_type");
    if (tipo && tipo->tipo == VAL_TEXTO && !tipo->texto.empty())
        resposta.tipo_conteudo = tipo->texto;
    const Valor* cabecalhos = campoHTTP(valor, "cabecalhos");
    if (!cabecalhos) cabecalhos = campoHTTP(valor, "headers");
    if (cabecalhos && cabecalhos->tipo == VAL_REGISTRO) {
        for (const auto& item : cabecalhos->registro) {
            const std::string conteudo = item.second.paraTexto();
            if (!item.first.empty() && item.first.find_first_of("\r\n:") == std::string::npos &&
                conteudo.find_first_of("\r\n") == std::string::npos)
                resposta.cabecalhos[item.first] = conteudo;
        }
    }
    return resposta;
}

static bool valorParaDecisaoMiddlewareHTTP(const Valor& valor, RespostaServidor& resposta) {
    if (valor.tipo == VAL_BOOLEANO) {
        if (valor.booleano) return true;
        resposta = RespostaServidor::erro(403, "Acesso bloqueado pelo middleware");
        resposta.tipo_conteudo = "text/plain; charset=utf-8";
        return false;
    }
    if (valor.tipo == VAL_TEXTO || valor.tipo == VAL_REGISTRO) {
        resposta = valorParaRespostaHTTP(valor);
        return false;
    }
    resposta = RespostaServidor::erro(500,
        "Middleware deve devolver verdadeiro, falso, texto ou registro de resposta");
    resposta.tipo_conteudo = "text/plain; charset=utf-8";
    return false;
}

static ParametroSQLite parametroSQLiteDeValor(const Valor& valor) {
    ParametroSQLite p;
    switch(valor.tipo) {
        case VAL_NULO: p.tipo=ParametroSQLite::NULO; break;
        case VAL_INTEIRO: p.tipo=ParametroSQLite::INTEIRO; p.inteiro=valor.inteiro; break;
        case VAL_DECIMAL: p.tipo=ParametroSQLite::DECIMAL; p.decimal=valor.decimal; break;
        case VAL_BOOLEANO: p.tipo=ParametroSQLite::BOOLEANO; p.booleano=valor.booleano; break;
        case VAL_TEXTO: p.tipo=ParametroSQLite::TEXTO; p.texto=valor.texto; break;
        default: p.tipo=ParametroSQLite::TEXTO; p.texto=valor.paraTexto(); break;
    }
    return p;
}
static std::vector<ParametroSQLite> parametrosSQLiteDeValor(const Valor& valor) {
    if(valor.tipo!=VAL_LISTA) throw std::runtime_error("Os parâmetros SQLite devem ser informados em uma lista");
    std::vector<ParametroSQLite> parametros;
    parametros.reserve(valor.lista.size());
    for(const auto& item:valor.lista) parametros.push_back(parametroSQLiteDeValor(item));
    return parametros;
}
static std::vector<ParametroSQLite> parametrosSQLiteOpcionais(const std::vector<Valor>& args,size_t indice) {
    if(args.size()<=indice) return {};
    return parametrosSQLiteDeValor(args[indice]);
}
static Valor textoSQLite(const std::string& valor) { return Valor::criarTexto(valor); }

static Valor valorCelulaSQLiteParaBR(const CelulaSQLite& celula) {
    if(celula.tipo==SQLITE_NULL) return Valor::criarNulo();
    if(celula.tipo==SQLITE_INTEGER) {
        try { return Valor::criarInteiro(std::stoll(celula.valor)); }
        catch(...) { return Valor::criarTexto(celula.valor); }
    }
    if(celula.tipo==SQLITE_FLOAT) {
        try { return Valor::criarDecimal(std::stod(celula.valor)); }
        catch(...) { return Valor::criarTexto(celula.valor); }
    }
    if(celula.tipo==SQLITE_BLOB) return Valor::criarTexto("0x"+celula.valor);
    return Valor::criarTexto(celula.valor);
}
static Valor linhaSQLiteParaRegistro(const ResultadoSQLite& resultado,const std::vector<CelulaSQLite>& linha) {
    Valor registro=Valor::criarRegistro();
    for(size_t i=0;i<linha.size() && i<resultado.colunas.size();++i) {
        std::string nome=resultado.colunas[i].empty()?"coluna_"+std::to_string(i+1):resultado.colunas[i];
        if(registro.registro.find(nome)!=registro.registro.end()) {
            const std::string base=nome;
            unsigned int sufixo=2;
            do { nome=base+"_"+std::to_string(sufixo++); }
            while(registro.registro.find(nome)!=registro.registro.end());
        }
        registro.registro.definir(nome, valorCelulaSQLiteParaBR(linha[i]));
    }
    return registro;
}
static Valor linhasSQLiteParaLista(const ResultadoSQLite& resultado) {
    Valor linhas=Valor::criarLista();
    for(const auto& linha:resultado.linhas) linhas.lista.push_back(linhaSQLiteParaRegistro(resultado,linha));
    return linhas;
}
static Valor resultadoSQLiteParaRegistro(const ResultadoSQLite& resultado) {
    Valor registro=Valor::criarRegistro();
    registro.registro.definir("sucesso", Valor::criarBooleano(resultado.sucesso));
    registro.registro.definir("erro", resultado.erro.empty()?Valor::criarNulo():Valor::criarTexto(resultado.erro));
    registro.registro.definir("linhas_afetadas", Valor::criarInteiro(resultado.linhas_afetadas));
    registro.registro.definir("ultimo_id", Valor::criarInteiro(resultado.ultimo_id));
    registro.registro.definir("quantidade", Valor::criarInteiro(static_cast<int64_t>(resultado.linhas.size())));
    Valor colunas=Valor::criarLista();
    for(const auto& nome:resultado.colunas) colunas.lista.push_back(Valor::criarTexto(nome));
    registro.registro.definir("colunas", std::move(colunas));
    registro.registro.definir("linhas", linhasSQLiteParaLista(resultado));
    return registro;
}
static std::string whereFiltrosSQLite(const Valor& filtros,std::vector<ParametroSQLite>& parametros) {
    if(filtros.tipo==VAL_NULO) return "";
    if(filtros.tipo!=VAL_REGISTRO)
        throw std::runtime_error("Os filtros devem ser informados como registro (campo: valor)");
    if(filtros.registro.empty()) return "";
    std::ostringstream where;
    where<<" WHERE ";
    bool primeiro=true;
    for(const auto& item:filtros.registro) {
        if(!primeiro) where<<" AND ";
        where<<citarIdentificadorSQLite(item.first);
        if(item.second.tipo==VAL_NULO) where<<" IS NULL";
        else {
            where<<" = ?";
            parametros.push_back(parametroSQLiteDeValor(item.second));
        }
        primeiro=false;
    }
    return where.str();
}


static const Valor* campoRegistroConsultaSQLite(const Valor& registro,const std::string& chave) {
    if(registro.tipo!=VAL_REGISTRO) return nullptr;
    auto it=registro.registro.find(chave);
    return it==registro.registro.end()?nullptr:&it->second;
}
static std::string textoCampoConsultaSQLite(const Valor& registro,const std::string& chave,
    const std::string& padrao="",bool obrigatorio=false) {
    const Valor* valor=campoRegistroConsultaSQLite(registro,chave);
    if(!valor || valor->tipo==VAL_NULO) {
        if(obrigatorio) throw std::runtime_error("Consulta estruturada exige o campo '"+chave+"'");
        return padrao;
    }
    if(valor->tipo!=VAL_TEXTO) throw std::runtime_error("O campo '"+chave+"' deve ser texto");
    return valor->texto;
}
static std::string citarCaminhoSQLite(const std::string& caminho) {
    if(caminho.empty()) throw std::runtime_error("Nome de coluna/tabela vazio");
    std::ostringstream saida;
    size_t inicio=0;
    bool primeiro=true;
    while(inicio<=caminho.size()) {
        const size_t ponto=caminho.find('.',inicio);
        const std::string parte=caminho.substr(inicio,ponto==std::string::npos?std::string::npos:ponto-inicio);
        if(parte.empty()) throw std::runtime_error("Nome SQL qualificado inválido: "+caminho);
        if(!primeiro) saida<<".";
        if(parte=="*") saida<<"*";
        else saida<<citarIdentificadorSQLite(parte);
        primeiro=false;
        if(ponto==std::string::npos) break;
        inicio=ponto+1;
    }
    return saida.str();
}
static const Valor& exigirListaConsultaSQLite(const Valor& consulta,const std::string& chave) {
    static const Valor vazia=Valor::criarLista();
    const Valor* valor=campoRegistroConsultaSQLite(consulta,chave);
    if(!valor || valor->tipo==VAL_NULO) return vazia;
    if(valor->tipo!=VAL_LISTA) throw std::runtime_error("O campo '"+chave+"' deve ser uma lista");
    return *valor;
}
static const Valor& exigirRegistroConsultaSQLite(const Valor& consulta,const std::string& chave) {
    static const Valor vazio=Valor::criarRegistro();
    const Valor* valor=campoRegistroConsultaSQLite(consulta,chave);
    if(!valor || valor->tipo==VAL_NULO) return vazio;
    if(valor->tipo!=VAL_REGISTRO) throw std::runtime_error("O campo '"+chave+"' deve ser um registro");
    return *valor;
}
static void adicionarParametroFiltroSQLite(std::vector<ParametroSQLite>& parametros,const Valor& valor) {
    parametros.push_back(parametroSQLiteDeValor(valor));
}
static std::string montarWhereAvancadoSQLite(const Valor& filtros,const std::string& logica,
    std::vector<ParametroSQLite>& parametros) {
    if(filtros.tipo==VAL_NULO || (filtros.tipo==VAL_REGISTRO && filtros.registro.empty())) return "";
    if(filtros.tipo!=VAL_REGISTRO) throw std::runtime_error("Filtros devem ser um registro BR");
    std::string conector=logica;
    std::transform(conector.begin(),conector.end(),conector.begin(),
        [](unsigned char c){return static_cast<char>(std::tolower(c));});
    if(conector=="e" || conector=="and") conector=" AND ";
    else if(conector=="ou" || conector=="or") conector=" OR ";
    else throw std::runtime_error("A lógica dos filtros deve ser 'E' ou 'OU'");
    std::ostringstream where;
    where<<" WHERE ";
    bool primeiro=true;
    for(const auto& item:filtros.registro) {
        if(!primeiro) where<<conector;
        const std::string coluna=citarCaminhoSQLite(item.first);
        std::string operador="igual";
        const Valor* valor=&item.second;
        if(item.second.tipo==VAL_REGISTRO) {
            const Valor* op=campoRegistroConsultaSQLite(item.second,"operador");
            valor=campoRegistroConsultaSQLite(item.second,"valor");
            if(!op || op->tipo!=VAL_TEXTO)
                throw std::runtime_error("Filtro avançado exige {operador: texto, valor: ...}");
            operador=op->texto;
        }
        std::transform(operador.begin(),operador.end(),operador.begin(),
            [](unsigned char c){return static_cast<char>(std::tolower(c));});
        if(operador=="igual" || operador=="eq" || operador=="=") {
            if(!valor || valor->tipo==VAL_NULO) where<<coluna<<" IS NULL";
            else { where<<coluna<<" = ?"; adicionarParametroFiltroSQLite(parametros,*valor); }
        } else if(operador=="diferente" || operador=="nao_igual" || operador=="ne" || operador=="!=") {
            if(!valor || valor->tipo==VAL_NULO) where<<coluna<<" IS NOT NULL";
            else { where<<coluna<<" <> ?"; adicionarParametroFiltroSQLite(parametros,*valor); }
        } else if(operador=="maior" || operador=="gt" || operador==">") {
            if(!valor || valor->tipo==VAL_NULO) throw std::runtime_error("Operador maior exige um valor");
            where<<coluna<<" > ?"; adicionarParametroFiltroSQLite(parametros,*valor);
        } else if(operador=="maior_igual" || operador=="gte" || operador==">=") {
            if(!valor || valor->tipo==VAL_NULO) throw std::runtime_error("Operador maior_igual exige um valor");
            where<<coluna<<" >= ?"; adicionarParametroFiltroSQLite(parametros,*valor);
        } else if(operador=="menor" || operador=="lt" || operador=="<") {
            if(!valor || valor->tipo==VAL_NULO) throw std::runtime_error("Operador menor exige um valor");
            where<<coluna<<" < ?"; adicionarParametroFiltroSQLite(parametros,*valor);
        } else if(operador=="menor_igual" || operador=="lte" || operador=="<=") {
            if(!valor || valor->tipo==VAL_NULO) throw std::runtime_error("Operador menor_igual exige um valor");
            where<<coluna<<" <= ?"; adicionarParametroFiltroSQLite(parametros,*valor);
        } else if(operador=="como" || operador=="like") {
            if(!valor || valor->tipo==VAL_NULO) throw std::runtime_error("Operador como exige um texto");
            where<<coluna<<" LIKE ?"; adicionarParametroFiltroSQLite(parametros,*valor);
        } else if(operador=="nao_como" || operador=="not_like") {
            if(!valor || valor->tipo==VAL_NULO) throw std::runtime_error("Operador nao_como exige um texto");
            where<<coluna<<" NOT LIKE ?"; adicionarParametroFiltroSQLite(parametros,*valor);
        } else if(operador=="nulo" || operador=="is_null") {
            where<<coluna<<" IS NULL";
        } else if(operador=="nao_nulo" || operador=="is_not_null") {
            where<<coluna<<" IS NOT NULL";
        } else if(operador=="em" || operador=="in" || operador=="nao_em" || operador=="not_in") {
            if(!valor || valor->tipo!=VAL_LISTA) throw std::runtime_error("Operadores em/nao_em exigem uma lista");
            const bool negar=(operador=="nao_em" || operador=="not_in");
            if(valor->lista.empty()) where<<(negar?"1=1":"0=1");
            else {
                where<<coluna<<(negar?" NOT IN (":" IN (");
                for(size_t i=0;i<valor->lista.size();++i) {
                    if(i) where<<", ";
                    where<<"?";
                    adicionarParametroFiltroSQLite(parametros,valor->lista[i]);
                }
                where<<")";
            }
        } else if(operador=="entre" || operador=="between") {
            if(!valor || valor->tipo!=VAL_LISTA || valor->lista.size()!=2)
                throw std::runtime_error("Operador entre exige uma lista com exatamente dois valores");
            where<<coluna<<" BETWEEN ? AND ?";
            adicionarParametroFiltroSQLite(parametros,valor->lista[0]);
            adicionarParametroFiltroSQLite(parametros,valor->lista[1]);
        } else {
            throw std::runtime_error("Operador de filtro não permitido: "+operador);
        }
        primeiro=false;
    }
    return where.str();
}
static int64_t inteiroOpcionalConsultaSQLite(const Valor& consulta,const std::string& chave,int64_t padrao=-1) {
    const Valor* valor=campoRegistroConsultaSQLite(consulta,chave);
    if(!valor || valor->tipo==VAL_NULO) return padrao;
    if(valor->tipo!=VAL_INTEIRO) throw std::runtime_error("O campo '"+chave+"' deve ser inteiro");
    if(valor->inteiro<0) throw std::runtime_error("O campo '"+chave+"' não pode ser negativo");
    return valor->inteiro;
}
static std::string adicionarAliasSQLite(const Valor& consulta,const std::string& chave) {
    const std::string alias=textoCampoConsultaSQLite(consulta,chave);
    return alias.empty()?"":" AS "+citarIdentificadorSQLite(alias);
}
static std::string montarConsultaEstruturadaSQLite(const Valor& consulta,std::vector<ParametroSQLite>& parametros) {
    if(consulta.tipo!=VAL_REGISTRO) throw std::runtime_error("sqlite_consulta exige um registro de configuração");
    const std::string tabela=textoCampoConsultaSQLite(consulta,"tabela","",true);
    const auto& campos=exigirListaConsultaSQLite(consulta,"campos");
    const auto& joins=exigirListaConsultaSQLite(consulta,"juncoes");
    const auto& agrupar=exigirListaConsultaSQLite(consulta,"grupos");
    const auto& ordenar=exigirListaConsultaSQLite(consulta,"ordenar");
    const auto& filtros=exigirRegistroConsultaSQLite(consulta,"filtros");
    const std::string logica=textoCampoConsultaSQLite(consulta,"logica","E");
    std::ostringstream sql;
    sql<<"SELECT ";
    const Valor* distinto=campoRegistroConsultaSQLite(consulta,"distinto");
    if(distinto && distinto->paraBooleano()) sql<<"DISTINCT ";
    if(campos.lista.empty()) sql<<"*";
    else {
        for(size_t i=0;i<campos.lista.size();++i) {
            if(campos.lista[i].tipo!=VAL_TEXTO) throw std::runtime_error("Cada campo selecionado deve ser texto");
            if(i) sql<<", ";
            sql<<citarCaminhoSQLite(campos.lista[i].texto);
        }
    }
    sql<<" FROM "<<citarCaminhoSQLite(tabela)<<adicionarAliasSQLite(consulta,"alias");
    for(const auto& j:joins.lista) {
        if(j.tipo!=VAL_REGISTRO) throw std::runtime_error("Cada junção deve ser um registro");
        const std::string tabelaJoin=textoCampoConsultaSQLite(j,"tabela","",true);
        const std::string esquerda=textoCampoConsultaSQLite(j,"esquerda","",true);
        const std::string direita=textoCampoConsultaSQLite(j,"direita","",true);
        std::string tipo=textoCampoConsultaSQLite(j,"tipo","inner");
        std::transform(tipo.begin(),tipo.end(),tipo.begin(),
            [](unsigned char c){return static_cast<char>(std::tolower(c));});
        if(tipo=="inner" || tipo=="interno") sql<<" INNER JOIN ";
        else if(tipo=="left" || tipo=="esquerdo") sql<<" LEFT JOIN ";
        else throw std::runtime_error("Tipo de junção permitido: inner ou left");
        sql<<citarCaminhoSQLite(tabelaJoin)<<adicionarAliasSQLite(j,"alias")
           <<" ON "<<citarCaminhoSQLite(esquerda)<<" = "<<citarCaminhoSQLite(direita);
    }
    const std::string where=montarWhereAvancadoSQLite(filtros,logica,parametros);
    sql<<where;
    if(!agrupar.lista.empty()) {
        sql<<" GROUP BY ";
        for(size_t i=0;i<agrupar.lista.size();++i) {
            if(agrupar.lista[i].tipo!=VAL_TEXTO) throw std::runtime_error("Cada campo de agrupamento deve ser texto");
            if(i) sql<<", ";
            sql<<citarCaminhoSQLite(agrupar.lista[i].texto);
        }
    }
    if(!ordenar.lista.empty()) {
        sql<<" ORDER BY ";
        for(size_t i=0;i<ordenar.lista.size();++i) {
            const auto& ordem=ordenar.lista[i];
            std::string campo,direcao="ASC";
            if(ordem.tipo==VAL_REGISTRO) {
                campo=textoCampoConsultaSQLite(ordem,"campo");
                if(campo.empty()) campo=textoCampoConsultaSQLite(ordem,"coluna","",true);
                direcao=textoCampoConsultaSQLite(ordem,"direcao","ASC");
            } else if(ordem.tipo==VAL_TEXTO) {
                const size_t separador=ordem.texto.rfind('|');
                if(separador==std::string::npos || separador==0 || separador+1>=ordem.texto.size())
                    throw std::runtime_error("Ordenação textual deve usar campo|ASC ou campo|DESC");
                campo=ordem.texto.substr(0,separador);
                direcao=ordem.texto.substr(separador+1);
            } else {
                throw std::runtime_error("Cada ordenação deve ser texto ou registro");
            }
            std::transform(direcao.begin(),direcao.end(),direcao.begin(),
                [](unsigned char c){return static_cast<char>(std::tolower(c));});
            if(direcao!="asc" && direcao!="desc") throw std::runtime_error("Direção de ordenação permitida: ASC ou DESC");
            if(i) sql<<", ";
            sql<<citarCaminhoSQLite(campo)<<(direcao=="asc"?" ASC":" DESC");
        }
    }
    const int64_t limite=inteiroOpcionalConsultaSQLite(consulta,"limite");
    const int64_t deslocamento=inteiroOpcionalConsultaSQLite(consulta,"deslocamento");
    if(limite>=0) {
        sql<<" LIMIT ?";
        ParametroSQLite p; p.tipo=ParametroSQLite::INTEIRO; p.inteiro=limite; parametros.push_back(p);
    } else if(deslocamento>=0) {
        sql<<" LIMIT -1";
    }
    if(deslocamento>=0) {
        sql<<" OFFSET ?";
        ParametroSQLite p; p.tipo=ParametroSQLite::INTEIRO; p.inteiro=deslocamento; parametros.push_back(p);
    }
    return sql.str();
}



// Funções nativas de banco compartilhadas pelo interpretador e pela VM BRC1.
static bool chamarBuiltinSQLite(const std::string& nome,const std::vector<Valor>& args,Valor& retorno) {
    if(nome=="sqlite_executar" || nome=="sqlite_consultar" || nome=="sqlite_json" ||
       nome=="sqlite_resultado" || nome=="sqlite_linhas" || nome=="sqlite_primeiro" || nome=="sqlite_valor") {
        if(args.empty()) throw std::runtime_error(nome+" exige uma consulta SQL");
        std::string banco=":memory:";
        size_t indiceParametros=2;
        if(args.size()>=2) {
            if(args[1].tipo==VAL_LISTA) { indiceParametros=1; }
            else banco=args[1].paraTexto();
        }
        const auto parametros=parametrosSQLiteOpcionais(args,indiceParametros);
        const std::string consulta=args[0].paraTexto();
        if(nome=="sqlite_json") retorno=textoSQLite(executarSQLiteJSON(consulta,banco,parametros));
        else if(nome=="sqlite_executar" || nome=="sqlite_consultar")
            retorno=textoSQLite(executarSQLite(consulta,banco,parametros));
        else {
            const ResultadoSQLite resultado=executarSQLiteInterno(consulta,banco,parametros);
            if(nome=="sqlite_resultado") retorno=resultadoSQLiteParaRegistro(resultado);
            else {
                if(!resultado.sucesso) throw std::runtime_error("SQLite: "+resultado.erro);
                if(nome=="sqlite_linhas") retorno=linhasSQLiteParaLista(resultado);
                else if(nome=="sqlite_primeiro")
                    retorno=resultado.linhas.empty()?Valor::criarNulo():linhaSQLiteParaRegistro(resultado,resultado.linhas.front());
                else
                    retorno=resultado.linhas.empty() || resultado.linhas.front().empty()
                        ? Valor::criarNulo():valorCelulaSQLiteParaBR(resultado.linhas.front().front());
            }
        }
        return true;
    }
    if(nome=="sqlite_versao") {
        retorno=textoSQLite(versaoSQLite()); return true;
    }
    if(nome=="sqlite_integridade") {
        retorno=textoSQLite(integridadeSQLite(args.empty()?":memory:":args[0].paraTexto())); return true;
    }
    if(nome=="sqlite_migrar") {
        if(args.size()<2) throw std::runtime_error("sqlite_migrar exige versão e script SQL");
        const auto versao=static_cast<int64_t>(args[0].paraNumero());
        const std::string banco=args.size()>=3?args[2].paraTexto():":memory:";
        retorno=textoSQLite(aplicarMigracaoSQLite(versao,args[1].paraTexto(),banco)); return true;
    }
    if(nome=="sqlite_fechar_todos") {
        fecharTodosBancos(); retorno=textoSQLite("[SQLite] Todas as conexões foram fechadas"); return true;
    }
    if(nome=="criar_tabela" && args.size()>=2) {
        const std::string tabela=citarIdentificadorSQLite(args[0].paraTexto());
        const std::string banco=args.size()>=3?args[2].paraTexto():":memory:";
        retorno=textoSQLite(executarSQLite("CREATE TABLE IF NOT EXISTS "+tabela+" ("+args[1].paraTexto()+")",banco));
        return true;
    }
    if(nome=="inserir_registro" && args.size()>=2) {
        if(args[1].tipo!=VAL_REGISTRO) { retorno=textoSQLite("[SQLite] Segundo argumento deve ser um registro"); return true; }
        if(args[1].registro.empty()) { retorno=textoSQLite("[SQLite] Registro sem campos"); return true; }
        std::ostringstream sql;
        sql<<"INSERT INTO "<<citarIdentificadorSQLite(args[0].paraTexto())<<" (";
        std::ostringstream placeholders;
        std::vector<ParametroSQLite> parametros;
        bool primeiro=true;
        for(const auto& item:args[1].registro) {
            if(!primeiro) { sql<<", "; placeholders<<", "; }
            sql<<citarIdentificadorSQLite(item.first); placeholders<<"?";
            parametros.push_back(parametroSQLiteDeValor(item.second));
            primeiro=false;
        }
        sql<<") VALUES ("<<placeholders.str()<<")";
        const std::string banco=args.size()>=3?args[2].paraTexto():":memory:";
        retorno=textoSQLite(executarSQLite(sql.str(),banco,parametros)); return true;
    }
    if(nome=="buscar_registros" && args.size()>=1) {
        std::string sql="SELECT * FROM "+citarIdentificadorSQLite(args[0].paraTexto());
        if(args.size()>=2 && !args[1].paraTexto().empty()) sql+=" WHERE "+args[1].paraTexto();
        const std::string banco=args.size()>=3?args[2].paraTexto():":memory:";
        const auto parametros=parametrosSQLiteOpcionais(args,3);
        retorno=textoSQLite(executarSQLite(sql,banco,parametros)); return true;
    }
    if(nome=="atualizar_registro" && args.size()>=3) {
        if(args[2].tipo!=VAL_REGISTRO) { retorno=textoSQLite("[SQLite] Terceiro argumento deve ser um registro"); return true; }
        if(args[2].registro.empty()) { retorno=textoSQLite("[SQLite] Registro sem campos"); return true; }
        std::ostringstream sql;
        sql<<"UPDATE "<<citarIdentificadorSQLite(args[0].paraTexto())<<" SET ";
        std::vector<ParametroSQLite> parametros;
        bool primeiro=true;
        for(const auto& item:args[2].registro) {
            if(!primeiro) sql<<", ";
            sql<<citarIdentificadorSQLite(item.first)<<" = ?";
            parametros.push_back(parametroSQLiteDeValor(item.second));
            primeiro=false;
        }
        if(!args[1].paraTexto().empty()) sql<<" WHERE "<<args[1].paraTexto();
        if(args.size()>=5) {
            auto condicao=parametrosSQLiteDeValor(args[4]);
            parametros.insert(parametros.end(),condicao.begin(),condicao.end());
        }
        const std::string banco=args.size()>=4?args[3].paraTexto():":memory:";
        retorno=textoSQLite(executarSQLite(sql.str(),banco,parametros)); return true;
    }
    if(nome=="remover_registro" && args.size()>=1) {
        std::string sql="DELETE FROM "+citarIdentificadorSQLite(args[0].paraTexto());
        if(args.size()>=2 && !args[1].paraTexto().empty()) sql+=" WHERE "+args[1].paraTexto();
        const std::string banco=args.size()>=3?args[2].paraTexto():":memory:";
        const auto parametros=parametrosSQLiteOpcionais(args,3);
        retorno=textoSQLite(executarSQLite(sql,banco,parametros)); return true;
    }
    if(nome=="listar_tabelas") {
        const std::string banco=args.empty()?":memory:":args[0].paraTexto();
        retorno=textoSQLite(executarSQLite(
            "SELECT name FROM sqlite_schema WHERE type='table' AND name NOT LIKE 'sqlite_%' AND name <> '__br_migrations' ORDER BY name",banco));
        return true;
    }
    if(nome=="descrever_tabela" && !args.empty()) {
        const std::string tabela=citarIdentificadorSQLite(args[0].paraTexto());
        const std::string banco=args.size()>=2?args[1].paraTexto():":memory:";
        retorno=textoSQLite(executarSQLite("PRAGMA table_info("+tabela+")",banco)); return true;
    }
    if(nome=="fechar_banco" && !args.empty()) {
        fecharBanco(args[0].paraTexto()); retorno=textoSQLite("[SQLite] Banco fechado"); return true;
    }
    if(nome=="sqlite_selecionar" && !args.empty()) {
        const std::string tabela=citarIdentificadorSQLite(args[0].paraTexto());
        const Valor filtros=args.size()>=2?args[1]:Valor::criarNulo();
        const std::string banco=args.size()>=3?args[2].paraTexto():":memory:";
        std::vector<ParametroSQLite> parametros;
        const std::string where=whereFiltrosSQLite(filtros,parametros);
        const ResultadoSQLite resultado=executarSQLiteInterno("SELECT * FROM "+tabela+where,banco,parametros);
        if(!resultado.sucesso) throw std::runtime_error("SQLite: "+resultado.erro);
        retorno=linhasSQLiteParaLista(resultado); return true;
    }
    if(nome=="sqlite_inserir" && args.size()>=2) {
        if(args[1].tipo!=VAL_REGISTRO || args[1].registro.empty())
            throw std::runtime_error("sqlite_inserir exige um registro com pelo menos um campo");
        std::ostringstream sql, placeholders;
        std::vector<ParametroSQLite> parametros;
        sql<<"INSERT INTO "<<citarIdentificadorSQLite(args[0].paraTexto())<<" (";
        bool primeiro=true;
        for(const auto& item:args[1].registro) {
            if(!primeiro) { sql<<", "; placeholders<<", "; }
            sql<<citarIdentificadorSQLite(item.first);
            placeholders<<"?";
            parametros.push_back(parametroSQLiteDeValor(item.second));
            primeiro=false;
        }
        sql<<") VALUES ("<<placeholders.str()<<")";
        const std::string banco=args.size()>=3?args[2].paraTexto():":memory:";
        retorno=resultadoSQLiteParaRegistro(executarSQLiteInterno(sql.str(),banco,parametros)); return true;
    }
    if(nome=="sqlite_atualizar" && args.size()>=3) {
        if(args[1].tipo!=VAL_REGISTRO || args[1].registro.empty())
            throw std::runtime_error("sqlite_atualizar exige um registro de campos para alterar");
        if(args[2].tipo!=VAL_REGISTRO || args[2].registro.empty())
            throw std::runtime_error("sqlite_atualizar exige filtros não vazios; use SQL direto para alterar todos os registros");
        std::ostringstream sql;
        std::vector<ParametroSQLite> parametros;
        sql<<"UPDATE "<<citarIdentificadorSQLite(args[0].paraTexto())<<" SET ";
        bool primeiro=true;
        for(const auto& item:args[1].registro) {
            if(!primeiro) sql<<", ";
            sql<<citarIdentificadorSQLite(item.first)<<" = ?";
            parametros.push_back(parametroSQLiteDeValor(item.second));
            primeiro=false;
        }
        const std::string where=whereFiltrosSQLite(args[2],parametros);
        const std::string banco=args.size()>=4?args[3].paraTexto():":memory:";
        retorno=resultadoSQLiteParaRegistro(executarSQLiteInterno(sql.str()+where,banco,parametros)); return true;
    }
    if(nome=="sqlite_remover" && args.size()>=2) {
        if(args[1].tipo!=VAL_REGISTRO || args[1].registro.empty())
            throw std::runtime_error("sqlite_remover exige filtros não vazios; use SQL direto para remover todos os registros");
        std::vector<ParametroSQLite> parametros;
        const std::string where=whereFiltrosSQLite(args[1],parametros);
        const std::string banco=args.size()>=3?args[2].paraTexto():":memory:";
        retorno=resultadoSQLiteParaRegistro(executarSQLiteInterno(
            "DELETE FROM "+citarIdentificadorSQLite(args[0].paraTexto())+where,banco,parametros)); return true;
    }
    if(nome=="sqlite_contar" && !args.empty()) {
        std::vector<ParametroSQLite> parametros;
        const Valor filtros=args.size()>=2?args[1]:Valor::criarNulo();
        const std::string where=whereFiltrosSQLite(filtros,parametros);
        const std::string banco=args.size()>=3?args[2].paraTexto():":memory:";
        const ResultadoSQLite resultado=executarSQLiteInterno(
            "SELECT COUNT(*) AS total FROM "+citarIdentificadorSQLite(args[0].paraTexto())+where,banco,parametros);
        if(!resultado.sucesso) throw std::runtime_error("SQLite: "+resultado.erro);
        retorno=resultado.linhas.empty() || resultado.linhas.front().empty()
            ?Valor::criarInteiro(0):valorCelulaSQLiteParaBR(resultado.linhas.front().front());
        return true;
    }
    if(nome=="sqlite_existe" && !args.empty()) {
        std::vector<ParametroSQLite> parametros;
        const Valor filtros=args.size()>=2?args[1]:Valor::criarNulo();
        const std::string where=whereFiltrosSQLite(filtros,parametros);
        const std::string banco=args.size()>=3?args[2].paraTexto():":memory:";
        const ResultadoSQLite resultado=executarSQLiteInterno(
            "SELECT 1 AS encontrado FROM "+citarIdentificadorSQLite(args[0].paraTexto())+where+" LIMIT 1",banco,parametros);
        if(!resultado.sucesso) throw std::runtime_error("SQLite: "+resultado.erro);
        retorno=Valor::criarBooleano(!resultado.linhas.empty()); return true;
    }
    if(nome=="sqlite_tabela_info" && !args.empty()) {
        const std::string tabela=citarIdentificadorSQLite(args[0].paraTexto());
        const std::string banco=args.size()>=2?args[1].paraTexto():":memory:";
        const ResultadoSQLite resultado=executarSQLiteInterno("PRAGMA table_info("+tabela+")",banco);
        if(!resultado.sucesso) throw std::runtime_error("SQLite: "+resultado.erro);
        retorno=linhasSQLiteParaLista(resultado); return true;
    }
    if(nome=="sqlite_consulta" && !args.empty()) {
        std::vector<ParametroSQLite> parametros;
        const std::string sql=montarConsultaEstruturadaSQLite(args[0],parametros);
        const std::string banco=args.size()>=2?args[1].paraTexto():":memory:";
        const ResultadoSQLite resultado=executarSQLiteInterno(sql,banco,parametros);
        if(!resultado.sucesso) throw std::runtime_error("SQLite: "+resultado.erro);
        retorno=linhasSQLiteParaLista(resultado); return true;
    }
    return false;
}

struct TarefaBR {
    std::shared_future<Valor> futuro;
    // O produtor assíncrono e o rastreador compartilham o mesmo contexto
    // para que cada referência capturada seja enumerada exatamente uma vez.
    std::function<void(const CallbackValorRastreadoBR&)> rastrearCapturas;
};

// O produtor só inicia no primeiro next() e cada yield suspende até o item
// anterior ser consumido. A fila tem capacidade efetiva de um único valor.
struct CancelarGeradorBR {};
struct GeradorBR {
    std::mutex mutex;
    std::condition_variable condicao;
    std::thread trabalhador;
    std::function<void(GeradorBR*)> produtor;
    std::function<void(const CallbackValorRastreadoBR&)> rastrearCapturas;
    Valor atual;
    std::exception_ptr erro;
    bool iniciado=false, concluido=false, cancelado=false, disponivel=false;
    bool itemEntregue=false, retomadaSolicitada=false;

    GeradorBR() = default;
    explicit GeradorBR(std::function<void(GeradorBR*)> fn) : produtor(std::move(fn)) {}
    GeradorBR(const GeradorBR&) = delete;
    GeradorBR& operator=(const GeradorBR&) = delete;
    ~GeradorBR() {
        { std::lock_guard<std::mutex> guarda(mutex); cancelado=true; }
        condicao.notify_all();
        if(trabalhador.joinable()) {
            if(trabalhador.get_id()==std::this_thread::get_id()) trabalhador.detach();
            else trabalhador.join();
        }
    }
    void publicar(const Valor& valor) {
        std::unique_lock<std::mutex> guarda(mutex);
        condicao.wait(guarda,[this]{return cancelado||!disponivel;});
        if(cancelado) throw CancelarGeradorBR{};
        atual=valor; disponivel=true; retomadaSolicitada=false; condicao.notify_all();
        condicao.wait(guarda,[this]{return cancelado||retomadaSolicitada;});
        if(cancelado) throw CancelarGeradorBR{};
        retomadaSolicitada=false;
    }
    bool proximo(Valor& valor) {
        {
            std::lock_guard<std::mutex> guarda(mutex);
            if(itemEntregue) {
                retomadaSolicitada=true;
                itemEntregue=false;
                condicao.notify_all();
            }
            if(!iniciado) {
                iniciado=true;
                try {
                    trabalhador=std::thread([this]{
                        try { if(produtor) produtor(this); }
                        catch(const CancelarGeradorBR&) {}
                        catch(...) { std::lock_guard<std::mutex> g(mutex); erro=std::current_exception(); }
                        { std::lock_guard<std::mutex> g(mutex); concluido=true; }
                        condicao.notify_all();
                    });
                } catch(...) { erro=std::current_exception(); concluido=true; }
            }
        }
        std::unique_lock<std::mutex> guarda(mutex);
        condicao.wait(guarda,[this]{return disponivel||concluido||cancelado;});
        if(disponivel) { valor=atual; disponivel=false; itemEntregue=true; condicao.notify_all(); return true; }
        const auto falha=erro; guarda.unlock();
        if(falha) std::rethrow_exception(falha);
        return false;
    }
};

static bool tarefaBRCompartilhavel(const std::shared_ptr<TarefaBR>& tarefa) noexcept {
    return tarefa && static_cast<bool>(tarefa->rastrearCapturas);
}

static bool geradorBRCompartilhavel(const std::shared_ptr<GeradorBR>& gerador) noexcept {
    return gerador && static_cast<bool>(gerador->rastrearCapturas);
}

static void percorrerCapturasTarefaBR(const std::shared_ptr<TarefaBR>& tarefa,
                                      const CallbackValorRastreadoBR& callback) {
    if (!tarefa) return;
    if (tarefa->rastrearCapturas) tarefa->rastrearCapturas(callback);
    if (tarefa->futuro.valid() &&
        tarefa->futuro.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        callback(tarefa->futuro.get());
    }
}

static void percorrerCapturasGeradorBR(const std::shared_ptr<GeradorBR>& gerador,
                                       const CallbackValorRastreadoBR& callback) {
    if (!gerador) return;
    if (gerador->rastrearCapturas) gerador->rastrearCapturas(callback);
    Valor atual;
    bool possuiAtual = false;
    {
        std::lock_guard<std::mutex> guarda(gerador->mutex);
        possuiAtual = gerador->iniciado;
        if (possuiAtual) atual = gerador->atual;
    }
    if (possuiAtual) callback(atual);
}

struct ContextoExecucaoAssincronaBR {
    Valor funcao;
    std::vector<Valor> argumentos;
    std::vector<std::map<std::string, Valor>> ambiente;
    std::shared_ptr<std::vector<std::map<std::string, Valor>>> captura;
    std::map<std::string, std::shared_ptr<ModuloBR>> modulos;
    std::string diretorioBase;
    int linha = 0;
    std::optional<Valor> receptor;

    void percorrer(const CallbackValorRastreadoBR& callback) const {
        callback(funcao);
        for (const auto& argumento : argumentos) callback(argumento);
        for (const auto& escopo : ambiente)
            for (const auto& item : escopo) callback(item.second);
        for (const auto& item : modulos) {
            Valor modulo = Valor::criarModulo(item.second);
            callback(modulo);
        }
        if (receptor) callback(*receptor);
    }
};

struct RetornoBR {
    Valor valor;
    explicit RetornoBR(const Valor& v) : valor(v) {}
};

struct InterromperBR {};
struct ProsseguirBR {};

struct GuardaNivelLacoBR {
    int& profundidade;
    explicit GuardaNivelLacoBR(int& p) : profundidade(p) { ++profundidade; }
    ~GuardaNivelLacoBR() { --profundidade; }
};

struct GuardaProfundidadeLacosBR {
    int& profundidade;
    int anterior;
    explicit GuardaProfundidadeLacosBR(int& p) : profundidade(p), anterior(p) { profundidade = 0; }
    ~GuardaProfundidadeLacosBR() { profundidade = anterior; }
};

using PilhaEscoposBR = std::vector<std::map<std::string, Valor>>;

struct GuardaPilhaEscoposBR {
    PilhaEscoposBR& pilha;
    size_t profundidade;
    explicit GuardaPilhaEscoposBR(PilhaEscoposBR& p) : pilha(p), profundidade(p.size()) {}
    ~GuardaPilhaEscoposBR() {
        while (pilha.size() > profundidade) pilha.pop_back();
    }
    GuardaPilhaEscoposBR(const GuardaPilhaEscoposBR&) = delete;
    GuardaPilhaEscoposBR& operator=(const GuardaPilhaEscoposBR&) = delete;
};

struct GuardaProfundidadeChamadaBR {
    int& profundidade;
    explicit GuardaProfundidadeChamadaBR(int& p) : profundidade(p) { ++profundidade; }
    ~GuardaProfundidadeChamadaBR() { --profundidade; }
};

struct GuardaPilhaValoresBR {
    std::vector<Valor>& pilha;
    size_t profundidade;
    explicit GuardaPilhaValoresBR(std::vector<Valor>& p) : pilha(p), profundidade(p.size()) {}
    ~GuardaPilhaValoresBR() {
        while (pilha.size() > profundidade) pilha.pop_back();
    }
    GuardaPilhaValoresBR(const GuardaPilhaValoresBR&) = delete;
    GuardaPilhaValoresBR& operator=(const GuardaPilhaValoresBR&) = delete;
};

enum TipoNo {
    NO_PROGRAMA, NO_BLOCO, NO_NUMERO_INT, NO_NUMERO_DEC, NO_TEXTO_LITERAL,
    NO_TEXTO_INTERPOLADO, NO_BOOLEANO, NO_NULO, NO_IDENTIFICADOR,
    NO_ATRIBUICAO, NO_DECLARACAO, NO_CONSTANTE,
    NO_OPERACAO_BINARIA, NO_OPERACAO_UNARIA,
    NO_CHAMADA_FUNCAO, NO_CHAMADA_METODO,
    NO_ACESSO_PROPRIEDADE, NO_ACESSO_INDICE, NO_ACESSO_FATIA,
    NO_LISTA_LITERAL, NO_REGISTRO_LITERAL,
    NO_LISTA_COMPREHENSION,
    NO_MOSTRE, NO_DEVOLVA, NO_SALVE, NO_REMOVA,
    NO_SE, NO_ENQUANTO, NO_REPITA, NO_CONTE,
    NO_PARA_CADA, NO_ESCOLHA_CASO,
    NO_TENTE_CAPTURE, NO_LANCE, NO_ESPERE,
    NO_FUNCAO, NO_TAREFA, NO_EXECUTE_PARALELO,
    NO_CLASSE, NO_CONTRATO, NO_IMPORTAR,
    NO_IA_PERGUNTE, NO_IA_AGENTE,
    NO_AGUARDE, NO_EXPRESSAO_STMT,
    NO_DECORATOR, NO_YIELD, NO_CONTEXT_MANAGER, NO_PARE, NO_PROSSIGA
};

struct NoAST {
    TipoNo tipo;
    int linha, coluna;
    int64_t valInteiro;
    double valDecimal;
    std::string valTexto;
    bool valBooleano;
    std::vector<std::unique_ptr<NoAST>> filhos;
    std::string nome;
    std::string operador;
    std::map<std::string, std::unique_ptr<NoAST>> propriedades;
    
    NoAST(TipoNo t, int l = 0, int c = 0) 
        : tipo(t), linha(l), coluna(c), valInteiro(0), valDecimal(0.0), valBooleano(false) {}
};

static bool ASTContemYield(const NoAST* no,bool raiz=true) {
    if(!no)return false;
    if(no->tipo==NO_YIELD)return true;
    if(!raiz&&(no->tipo==NO_FUNCAO||no->tipo==NO_TAREFA))return false;
    for(const auto& f:no->filhos)if(f&&ASTContemYield(f.get(),false))return true;
    for(const auto& kv:no->propriedades)if(kv.second&&ASTContemYield(kv.second.get(),false))return true;
    return false;
}

struct ContratoFuncaoSemanticoBR {
    size_t aridade = 0;
    int linha = 0;
    int coluna = 0;
    std::vector<std::string> tiposParametros;
    std::string tipoRetorno;
};

struct MetadadosClasseSemanticosBR {
    std::string classeMae;
    bool ehContrato = false;
    std::vector<std::string> contratosImplementados;
    std::map<std::string, size_t> metodos;
    std::map<std::string, ContratoFuncaoSemanticoBR> contratosMetodos;
    std::map<std::string, std::string> propriedades;
};

struct MetadadosModuloSemanticosBR {
    std::set<std::string> exportacoes;
    std::map<std::string, size_t> funcoes;
    std::map<std::string, ContratoFuncaoSemanticoBR> contratosFuncoes;
    std::map<std::string, std::string> retornosFuncoes;
    std::map<std::string, MetadadosClasseSemanticosBR> classes;
};

static ContratoFuncaoSemanticoBR contratoDeFuncaoBR(const NoAST* funcao) {
    ContratoFuncaoSemanticoBR contrato;
    if (!funcao) return contrato;
    contrato.aridade = funcao->filhos.size();
    contrato.linha = funcao->linha;
    contrato.coluna = funcao->coluna;
    contrato.tipoRetorno = funcao->valTexto;
    for (const auto& parametro : funcao->filhos)
        contrato.tiposParametros.push_back(parametro ? parametro->operador : std::string());
    return contrato;
}

static std::string inferirTipoCampoConstrutorBR(
    const NoAST* expressao, const std::map<std::string, std::string>& tipos) {
    if (!expressao) return "qualquer";
    switch (expressao->tipo) {
        case NO_NUMERO_INT: return "inteiro";
        case NO_NUMERO_DEC: return "decimal";
        case NO_TEXTO_LITERAL: case NO_TEXTO_INTERPOLADO: return "texto";
        case NO_BOOLEANO: return "booleano";
        case NO_NULO: return "nulo";
        case NO_IDENTIFICADOR: {
            auto it = tipos.find(expressao->nome);
            return it == tipos.end() ? "qualquer" : it->second;
        }
        case NO_LISTA_LITERAL: {
            std::string elemento;
            for (const auto& item : expressao->filhos) {
                const std::string tipo = inferirTipoCampoConstrutorBR(item.get(), tipos);
                if (elemento.empty()) elemento = tipo;
                else if (elemento != tipo) return "lista<qualquer>";
            }
            return "lista<" + (elemento.empty() ? std::string("qualquer") : elemento) + ">";
        }
        case NO_REGISTRO_LITERAL: {
            std::string resultado = "registro{";
            bool primeiro = true;
            for (const auto& campo : expressao->filhos) {
                if (!campo || campo->filhos.empty()) continue;
                if (!primeiro) resultado += ",";
                resultado += campo->nome + ":" + inferirTipoCampoConstrutorBR(campo->filhos[0].get(), tipos);
                primeiro = false;
            }
            return resultado + "}";
        }
        default: return "qualquer";
    }
}

static void coletarPropriedadesConstrutorBR(
    const NoAST* no, const std::map<std::string, std::string>& tiposParametros,
    std::map<std::string, std::string>& propriedades, std::set<std::string>& ambiguas) {
    if (!no || no->tipo == NO_FUNCAO || no->tipo == NO_TAREFA || no->tipo == NO_CLASSE) return;
    // Uma escrita em caminho condicional/iterativo não prova que o campo seja
    // inicializado em todas as construções; nesses casos mantemos o tipo dinâmico.
    if (no->tipo == NO_SE || no->tipo == NO_ENQUANTO || no->tipo == NO_REPITA ||
        no->tipo == NO_PARA_CADA || no->tipo == NO_CONTE ||
        no->tipo == NO_TENTE_CAPTURE || no->tipo == NO_ESCOLHA_CASO ||
        no->tipo == NO_CONTEXT_MANAGER) return;
    if (no->tipo == NO_ATRIBUICAO && no->nome == "__propriedade__" && no->filhos.size() >= 2) {
        const NoAST* alvo = no->filhos[0].get();
        if (alvo && alvo->tipo == NO_ACESSO_PROPRIEDADE && !alvo->filhos.empty() &&
            alvo->filhos[0] && alvo->filhos[0]->tipo == NO_IDENTIFICADOR &&
            alvo->filhos[0]->nome == "isto") {
            const std::string tipo = inferirTipoCampoConstrutorBR(no->filhos[1].get(), tiposParametros);
            if (tipo == "qualquer" || ambiguas.count(alvo->valTexto)) {
                propriedades.erase(alvo->valTexto);
                ambiguas.insert(alvo->valTexto);
            } else {
                auto existente = propriedades.find(alvo->valTexto);
                if (existente != propriedades.end() && existente->second != tipo) {
                    propriedades.erase(existente);
                    ambiguas.insert(alvo->valTexto);
                } else if (!ambiguas.count(alvo->valTexto)) propriedades[alvo->valTexto] = tipo;
            }
        }
    }
    for (const auto& filho : no->filhos)
        if (filho) coletarPropriedadesConstrutorBR(filho.get(), tiposParametros, propriedades, ambiguas);
    for (const auto& item : no->propriedades)
        if (item.second) coletarPropriedadesConstrutorBR(item.second.get(), tiposParametros, propriedades, ambiguas);
}

static bool blocoSempreRetornaBR(const std::vector<const NoAST*>& comandos);
static bool noSempreRetornaBR(const NoAST* no) {
    if (!no) return false;
    if (no->tipo == NO_DEVOLVA) return true;
    if (no->tipo == NO_BLOCO) {
        std::vector<const NoAST*> comandos;
        for (const auto& filho : no->filhos) if (filho) comandos.push_back(filho.get());
        return blocoSempreRetornaBR(comandos);
    }
    if (no->tipo == NO_SE && no->filhos.size() >= 3 && no->filhos[1] && no->filhos[2])
        return noSempreRetornaBR(no->filhos[1].get()) &&
               noSempreRetornaBR(no->filhos[2].get());
    return false;
}
static bool blocoSempreRetornaBR(const std::vector<const NoAST*>& comandos) {
    for (const NoAST* comando : comandos)
        if (noSempreRetornaBR(comando)) return true;
    return false;
}
static void coletarRetornosBR(const NoAST* no, std::vector<const NoAST*>& retornos) {
    if (!no) return;
    if (no->tipo == NO_FUNCAO || no->tipo == NO_TAREFA || no->tipo == NO_CLASSE) return;
    if (no->tipo == NO_DEVOLVA) {
        retornos.push_back(no);
        return;
    }
    for (const auto& filho : no->filhos)
        if (filho) coletarRetornosBR(filho.get(), retornos);
    for (const auto& item : no->propriedades)
        if (item.second) coletarRetornosBR(item.second.get(), retornos);
}
static std::string inferirConstrutorDiretoBR(
    const NoAST* expressao, const std::map<std::string, MetadadosClasseSemanticosBR>& classes) {
    if (!expressao || expressao->tipo != NO_CHAMADA_FUNCAO) return {};
    if (expressao->nome != "__parenteses__")
        return classes.count(expressao->nome) ? expressao->nome : std::string();
    if (expressao->filhos.empty() || !expressao->filhos[0] ||
        expressao->filhos[0]->tipo != NO_IDENTIFICADOR) return {};
    const std::string nome = expressao->filhos[0]->nome;
    return classes.count(nome) ? nome : std::string();
}
static std::string inferirRetornoConstrutorBR(
    const NoAST* funcao, const std::map<std::string, MetadadosClasseSemanticosBR>& classes) {
    if (!funcao || (funcao->tipo != NO_FUNCAO && funcao->tipo != NO_TAREFA)) return {};
    std::vector<const NoAST*> comandos;
    for (const auto& item : funcao->propriedades)
        if (item.second) comandos.push_back(item.second.get());
    if (!blocoSempreRetornaBR(comandos)) return {};
    std::vector<const NoAST*> retornos;
    for (const auto& item : funcao->propriedades)
        if (item.second) coletarRetornosBR(item.second.get(), retornos);
    if (retornos.empty()) return {};
    std::string tipoComum;
    for (const NoAST* retorno : retornos) {
        if (!retorno || retorno->filhos.size() != 1) return {};
        const std::string tipo = inferirConstrutorDiretoBR(retorno->filhos[0].get(), classes);
        if (tipo.empty()) return {};
        if (tipoComum.empty()) tipoComum = tipo;
        else if (tipoComum != tipo) return {};
    }
    return tipoComum;
}

// Validação conservadora: verifica alvos comprováveis estaticamente. Variáveis
// e receptores sem tipo conhecido continuam sendo resolvidos dinamicamente.
class AnalisadorSemanticoBR {
    std::map<std::string, ContratoFuncaoSemanticoBR> assinaturas;
    std::set<std::string> simbolosConhecidos;
    std::map<std::string, MetadadosModuloSemanticosBR> modulosPorAlias;
    std::map<std::string, MetadadosClasseSemanticosBR> classesConhecidas;
    std::map<std::string, std::string> tiposGlobais;
    std::map<std::string, std::string> tiposDeclarados;
    std::map<std::string, std::string> retornosFuncoes;
    std::map<std::string, std::string> retornosDeclarados;
    std::string retornoDeclaradoAtual;
    std::string funcaoRetornoAtual;
    std::vector<std::string> erros;

    static bool ehDeclaracaoDeValor(const NoAST* no) {
        return no && (no->tipo == NO_DECLARACAO || no->tipo == NO_CONSTANTE ||
                      no->tipo == NO_ATRIBUICAO);
    }

    static void coletarEscritas(const NoAST* no, std::set<std::string>& nomes) {
        if (!no) return;
        if (no->tipo == NO_FUNCAO || no->tipo == NO_TAREFA || no->tipo == NO_CLASSE || no->tipo == NO_CONTRATO) {
            if (!no->nome.empty()) nomes.insert(no->nome);
            return;
        }
        if ((no->tipo == NO_DECLARACAO || no->tipo == NO_CONSTANTE) && !no->nome.empty())
            nomes.insert(no->nome);
        else if (no->tipo == NO_ATRIBUICAO && !no->nome.empty() &&
                 no->nome != "__propriedade__" && no->nome != "__indice__")
            nomes.insert(no->nome);
        else if (no->tipo == NO_IMPORTAR) {
            if (!no->nome.empty()) nomes.insert(no->nome);
            for (const auto& item : no->filhos)
                if (item) nomes.insert(item->valTexto.empty() ? item->nome : item->valTexto);
        }
        for (const auto& filho : no->filhos) if (filho) coletarEscritas(filho.get(), nomes);
        for (const auto& item : no->propriedades)
            if (item.second) coletarEscritas(item.second.get(), nomes);
    }

    static void coletarSimbolos(const NoAST* no, std::set<std::string>& nomes) {
        if (!no) return;

        switch (no->tipo) {
            case NO_FUNCAO:
            case NO_TAREFA:
            case NO_CLASSE:
            case NO_CONTRATO:
            case NO_DECLARACAO:
            case NO_CONSTANTE:
                if (!no->nome.empty()) nomes.insert(no->nome);
                if (no->tipo == NO_FUNCAO || no->tipo == NO_TAREFA) {
                    for (const auto& parametro : no->filhos)
                        if (parametro && parametro->tipo == NO_IDENTIFICADOR)
                            nomes.insert(parametro->nome);
                }
                break;
            case NO_ATRIBUICAO:
                if (!no->nome.empty() && no->nome != "__propriedade__" &&
                    no->nome != "__indice__")
                    nomes.insert(no->nome);
                break;
            case NO_IMPORTAR:
                if (no->operador == "seletivo") {
                    for (const auto& item : no->filhos)
                        if (item) nomes.insert(item->valTexto.empty() ? item->nome : item->valTexto);
                } else if (!no->nome.empty()) {
                    nomes.insert(no->nome);
                } else if (!no->valTexto.empty()) {
                    const std::string nomeModulo = std::filesystem::path(no->valTexto).stem().string();
                    if (!nomeModulo.empty()) nomes.insert(nomeModulo);
                }
                break;
            case NO_PARA_CADA:
            case NO_CONTE:
            case NO_CONTEXT_MANAGER:
            case NO_TENTE_CAPTURE:
            case NO_LISTA_COMPREHENSION:
            case NO_DECORATOR:
                if (!no->nome.empty()) nomes.insert(no->nome);
                break;
            default:
                break;
        }

        for (const auto& filho : no->filhos)
            if (filho) coletarSimbolos(filho.get(), nomes);
        for (const auto& item : no->propriedades)
            if (item.second) coletarSimbolos(item.second.get(), nomes);
    }

    static void registrarNomesNativos(std::set<std::string>& nomes) {
        static const std::set<std::string> nativos = {
            "coletar_lixo",
            "sqlite_executar", "sqlite_consultar", "sqlite_json", "sqlite_resultado",
            "sqlite_linhas", "sqlite_primeiro", "sqlite_valor", "sqlite_versao",
            "sqlite_integridade", "sqlite_migrar", "sqlite_fechar_todos",
            "criar_tabela", "inserir_registro", "buscar_registros", "atualizar_registro",
            "remover_registro", "listar_tabelas", "descrever_tabela", "fechar_banco",
            "sqlite_selecionar", "sqlite_inserir", "sqlite_atualizar", "sqlite_remover",
            "sqlite_contar", "sqlite_existe", "sqlite_tabela_info", "sqlite_consulta",
            "gui_criar_janela", "gui_adicionar_botao", "gui_adicionar_campo",
            "gui_adicionar_rotulo", "gui_obter_valor_campo", "gui_definir_valor_campo",
            "gui_acionar_botao", "gui_esta_visivel", "gui_mostrar", "gui_fechar",
            "leia_arquivo", "tipo_de", "para_inteiro", "para_decimal", "tamanho_lista",
            "conjunto", "criar_conjunto", "para_conjunto", "tupla", "criar_tupla", "para_tupla",
            "mapa", "criar_mapa", "para_mapa", "para_lista",
            "texto_contem", "texto_substituir", "acesse", "http_get", "servico_http",
            "servidor_rota", "servidor_middleware", "servidor_websocket",
            "servidor_iniciar", "servidor_parar", "servidor_rodando", "servidor_porta",
            "servidor_parar_todos", "websocket_conectar", "websocket_enviar",
            "websocket_receber", "websocket_ping", "websocket_fechar"
        };
        nomes.insert(nativos.begin(), nativos.end());
    }

    std::string inferirTipoInstancia(const NoAST* expressao) const {
        if (!expressao || expressao->tipo != NO_CHAMADA_FUNCAO) return {};
        const NoAST* chamado = nullptr;
        if (expressao->nome == "__parenteses__") {
            if (expressao->filhos.empty()) return {};
            chamado = expressao->filhos[0].get();
        } else {
            if (classesConhecidas.count(expressao->nome)) return expressao->nome;
            auto retorno = retornosFuncoes.find(expressao->nome);
            return retorno == retornosFuncoes.end() ? std::string() : retorno->second;
        }
        if (!chamado) return {};
        if (chamado->tipo == NO_IDENTIFICADOR) {
            if (classesConhecidas.count(chamado->nome)) return chamado->nome;
            auto retorno = retornosFuncoes.find(chamado->nome);
            return retorno == retornosFuncoes.end() ? std::string() : retorno->second;
        }
        if (chamado->tipo == NO_ACESSO_PROPRIEDADE && !chamado->filhos.empty()) {
            const NoAST* receptor = chamado->filhos[0].get();
            if (receptor && receptor->tipo == NO_IDENTIFICADOR) {
                auto modulo = modulosPorAlias.find(receptor->nome);
                if (modulo != modulosPorAlias.end()) {
                    if (modulo->second.classes.count(chamado->valTexto))
                        return receptor->nome + "::" + chamado->valTexto;
                    auto retorno = modulo->second.retornosFuncoes.find(chamado->valTexto);
                    if (retorno != modulo->second.retornosFuncoes.end())
                        return receptor->nome + "::" + retorno->second;
                }
            }
        }
        return {};
    }

    static std::vector<std::string> dividirTipoCompostoBR(const std::string& texto, char separador) {
        std::vector<std::string> partes;
        std::string atual;
        int profundidadeAngulo = 0, profundidadeChave = 0;
        for (char c : texto) {
            if (c == '<') ++profundidadeAngulo;
            else if (c == '>') --profundidadeAngulo;
            else if (c == '{') ++profundidadeChave;
            else if (c == '}') --profundidadeChave;
            if (c == separador && profundidadeAngulo == 0 && profundidadeChave == 0) {
                partes.push_back(atual);
                atual.clear();
            } else atual += c;
        }
        if (!atual.empty()) partes.push_back(atual);
        return partes;
    }

    static bool ehVariavelGenericaBR(const std::string& tipo) {
        return tipo.size() == 1 && tipo[0] >= 'A' && tipo[0] <= 'Z' && tipo != "TEXTO";
    }

    static std::string unirTiposBR(const std::string& tipoA, const std::string& tipoB) {
        if (tipoA.empty() || tipoA == "qualquer") return tipoB.empty() ? "qualquer" : tipoB;
        if (tipoB.empty() || tipoB == "qualquer") return tipoA;
        std::set<std::string> partes;
        for (const auto& parte : dividirTipoCompostoBR(tipoA, '|')) partes.insert(parte);
        for (const auto& parte : dividirTipoCompostoBR(tipoB, '|')) partes.insert(parte);
        std::string resultado;
        for (const auto& parte : partes) {
            if (parte.empty()) continue;
            if (!resultado.empty()) resultado += "|";
            resultado += parte;
        }
        return resultado;
    }

    static std::string normalizarTipoNativoBR(const std::string& tipoOriginal) {
        const std::string tipo = tipoOriginal.empty() ? "qualquer" : tipoOriginal;
        if (tipo == "num\u00e9rico") return "inteiro|decimal";
        if (tipo == "l\u00f3gico") return "booleano";
        if (tipo == "dicion\u00e1rio") return "registro";

        for (const auto& prefixo : std::vector<std::string>{"map<", "mapa<", "dicionario<", "dicionário<"}) {
            if (tipo.rfind(prefixo, 0) == 0 && tipo.back() == '>')
                return "mapa<" + tipo.substr(prefixo.size(), tipo.size() - prefixo.size() - 1) + ">";
        }
        if (tipo.rfind("set<", 0) == 0 && tipo.back() == '>')
            return "conjunto<" + normalizarTipoNativoBR(tipo.substr(4, tipo.size() - 5)) + ">";
        if (tipo.rfind("tuple<", 0) == 0 && tipo.back() == '>')
            return "tupla<" + normalizarTipoNativoBR(tipo.substr(6, tipo.size() - 7)) + ">";

        // Aliases escalares. Larguras numéricas permanecem distintas para
        // permitir a verificação estática dos respectivos intervalos.
        if (tipo == "int" || tipo == "integer") return "inteiro";
        if (tipo == "int8" || tipo == "smallint" || tipo == "inteiro_pequeno") return "inteiro8";
        if (tipo == "int16") return "inteiro16";
        if (tipo == "int32") return "inteiro32";
        if (tipo == "int64" || tipo == "longint" || tipo == "inteiro_longo") return "inteiro64";
        if (tipo == "uint8" || tipo == "byte" || tipo == "octeto") return "natural8";
        if (tipo == "uint16") return "natural16";
        if (tipo == "uint32") return "natural32";
        if (tipo == "uint64" || tipo == "natural" || tipo == "unsigned") return "natural64";
        if (tipo == "string" || tipo == "str" || tipo == "cadeia") return "texto";
        if (tipo == "char") return "caractere";
        if (tipo == "bool" || tipo == "boolean" || tipo == "logico") return "booleano";
        if (tipo == "float" || tipo == "float32" || tipo == "float64" ||
            tipo == "double" || tipo == "real32" || tipo == "real64" ||
            tipo == "dinheiro" || tipo == "moeda") return "decimal";
        if (tipo == "real" || tipo == "numeric") return "inteiro|decimal";
        if (tipo == "dicionario" || tipo == "mapa" || tipo == "dict") return "registro";

        // Coleções que compartilham o armazenamento de lista da runtime.
        const std::vector<std::string> aliasesLista = {
            "array<", "arranjo<", "colecao<", "coleção<", "fila<", "pilha<"
        };
        for (const auto& prefixo : aliasesLista) {
            if (tipo.rfind(prefixo, 0) == 0 && tipo.back() == '>')
                return "lista<" + normalizarTipoNativoBR(
                    tipo.substr(prefixo.size(), tipo.size() - prefixo.size() - 1)) + ">";
        }
        if (tipo.rfind("matriz<", 0) == 0 && tipo.back() == '>') {
            const auto elemento = normalizarTipoNativoBR(tipo.substr(7, tipo.size() - 8));
            return "lista<lista<" + elemento + ">>";
        }
        if (tipo == "numero" || tipo == "numerico" || tipo == "numérico")
            return "inteiro|decimal";
        if (tipo == "instância") return "instancia";
        if (tipo == "módulo") return "modulo";
        if (tipo == "objeto") return "qualquer";
        if (tipo.rfind("vetor<", 0) == 0 && tipo.back() == '>')
            return "lista<" + normalizarTipoNativoBR(tipo.substr(6, tipo.size() - 7)) + ">";
        const std::string prefixoSequenciaAcentuada = "sequência<";
        if (tipo.rfind(prefixoSequenciaAcentuada, 0) == 0 && tipo.back() == '>')
            return "lista<" + normalizarTipoNativoBR(
                tipo.substr(prefixoSequenciaAcentuada.size(),
                            tipo.size() - prefixoSequenciaAcentuada.size() - 1)) + ">";
        if (tipo.rfind("sequencia<", 0) == 0 && tipo.back() == '>')
            return "lista<" + normalizarTipoNativoBR(tipo.substr(10, tipo.size() - 11)) + ">";
        const auto alternativas = dividirTipoCompostoBR(tipo, '|');
        if (alternativas.size() > 1) {
            std::string resultado;
            for (const auto& alternativa : alternativas)
                resultado = unirTiposBR(resultado, normalizarTipoNativoBR(alternativa));
            return resultado;
        }
        if (!tipo.empty() && tipo.back() == '?')
            return unirTiposBR(normalizarTipoNativoBR(tipo.substr(0, tipo.size() - 1)), "nulo");
        if (tipo.rfind("lista<", 0) == 0 && tipo.back() == '>')
            return "lista<" + normalizarTipoNativoBR(tipo.substr(6, tipo.size() - 7)) + ">";
        if (tipo.rfind("tupla<", 0) == 0 && tipo.back() == '>')
            return "tupla<" + normalizarTipoNativoBR(tipo.substr(6, tipo.size() - 7)) + ">";
        if (tipo.rfind("conjunto<", 0) == 0 && tipo.back() == '>')
            return "conjunto<" + normalizarTipoNativoBR(tipo.substr(9, tipo.size() - 10)) + ">";
        return tipo;
    }

    static bool tipoCompativelBR(const std::string& esperadoOriginal, const std::string& recebidoOriginal) {
        const std::string esperado = normalizarTipoNativoBR(esperadoOriginal);
        const std::string recebido = normalizarTipoNativoBR(recebidoOriginal);
        if (esperado == "qualquer" || recebido == "qualquer" || esperado == recebido) return true;
        const auto alternativasEsperadas = dividirTipoCompostoBR(esperado, '|');
        const auto alternativasRecebidas = dividirTipoCompostoBR(recebido, '|');
        if (alternativasEsperadas.size() > 1) {
            for (const auto& recebida : alternativasRecebidas) {
                bool encontrada = false;
                for (const auto& esperada : alternativasEsperadas)
                    if (tipoCompativelBR(esperada, recebida)) { encontrada = true; break; }
                if (!encontrada) return false;
            }
            return true;
        }
        if (alternativasRecebidas.size() > 1) {
            for (const auto& recebida : alternativasRecebidas)
                if (!tipoCompativelBR(esperado, recebida)) return false;
            return true;
        }
        if (ehVariavelGenericaBR(esperado)) return true;

        auto larguraInteira = [](const std::string& tipo) -> int {
            if (tipo == "inteiro8" || tipo == "natural8") return 8;
            if (tipo == "inteiro16" || tipo == "natural16") return 16;
            if (tipo == "inteiro32" || tipo == "natural32") return 32;
            if (tipo == "inteiro64" || tipo == "natural64") return 64;
            return 0;
        };
        const int larguraEsperada = larguraInteira(esperado);
        const int larguraRecebida = larguraInteira(recebido);
        const bool recebidoNatural = recebido.rfind("natural", 0) == 0;
        const bool recebidoInteiroLargo = recebido.rfind("inteiro", 0) == 0;
        if (esperado == "inteiro" &&
            (recebidoNatural || recebidoInteiroLargo || recebido == "inteiro")) return true;
        if (esperado == "decimal" &&
            (recebidoNatural || recebidoInteiroLargo || recebido == "inteiro")) return true;
        if (larguraEsperada && larguraRecebida) {
            const bool esperadoNatural = esperado.rfind("natural", 0) == 0;
            const bool recebidoAssinado = recebidoInteiroLargo;
            if (esperadoNatural)
                return recebidoNatural && larguraRecebida <= larguraEsperada;
            if (recebidoAssinado) return larguraRecebida <= larguraEsperada;
            return larguraRecebida < larguraEsperada || esperado == "inteiro64";
        }
        if (esperado == "decimal" && recebido == "inteiro") return true;
        if (!esperado.empty() && esperado.back() == '?') {
            const std::string base = esperado.substr(0, esperado.size() - 1);
            return recebido == "nulo" || tipoCompativelBR(base, recebido);
        }
        if (esperado == "registro" && recebido.rfind("registro", 0) == 0) return true;
        const std::vector<std::string> colecoesTipadas = {"lista<", "tupla<", "conjunto<"};
        for (const auto& prefixo : colecoesTipadas) {
            if (esperado.rfind(prefixo, 0) == 0 && esperado.back() == '>') {
                if (recebido.rfind(prefixo, 0) != 0 || recebido.back() != '>') return false;
                const std::string elemEsperado = esperado.substr(prefixo.size(), esperado.size() - prefixo.size() - 1);
                const std::string elemRecebido = recebido.substr(prefixo.size(), recebido.size() - prefixo.size() - 1);
                return tipoCompativelBR(elemEsperado, elemRecebido);
            }
        }
        if (esperado.rfind("mapa<", 0) == 0 && esperado.back() == '>') {
            if (recebido.rfind("mapa<", 0) != 0 || recebido.back() != '>') return false;
            const auto tiposEsperados = dividirTipoCompostoBR(esperado.substr(5, esperado.size() - 6), ',');
            const auto tiposRecebidos = dividirTipoCompostoBR(recebido.substr(5, recebido.size() - 6), ',');
            return tiposEsperados.size() == 2 && tiposRecebidos.size() == 2 &&
                tipoCompativelBR(tiposEsperados[0], tiposRecebidos[0]) &&
                tipoCompativelBR(tiposEsperados[1], tiposRecebidos[1]);
        }
        if (esperado.rfind("registro{", 0) == 0 && esperado.back() == '}') {
            if (recebido.rfind("registro{", 0) != 0 || recebido.back() != '}') return false;
            auto camposEsperados = dividirTipoCompostoBR(esperado.substr(9, esperado.size() - 10), ',');
            auto camposRecebidos = dividirTipoCompostoBR(recebido.substr(9, recebido.size() - 10), ',');
            std::map<std::string, std::string> mapaRecebido;
            for (const auto& campo : camposRecebidos) {
                auto partes = dividirTipoCompostoBR(campo, ':');
                if (partes.size() == 2) mapaRecebido[partes[0]] = partes[1];
            }
            for (const auto& campo : camposEsperados) {
                auto partes = dividirTipoCompostoBR(campo, ':');
                if (partes.size() != 2) return false;
                auto encontrado = mapaRecebido.find(partes[0]);
                if (encontrado == mapaRecebido.end() || !tipoCompativelBR(partes[1], encontrado->second)) return false;
            }
            return true;
        }
        return false;
    }

    static bool unificarTipoGenericoBR(const std::string& esperadoOriginal,
        const std::string& recebidoOriginal, std::map<std::string, std::string>& bindings) {
        const std::string esperado = normalizarTipoNativoBR(esperadoOriginal);
        const std::string recebido = normalizarTipoNativoBR(recebidoOriginal);
        if (esperado == "qualquer" || recebido == "qualquer" || esperado == recebido) return true;
        if (ehVariavelGenericaBR(esperado)) {
            auto existente = bindings.find(esperado);
            if (existente == bindings.end()) { bindings[esperado] = recebido; return true; }
            if (existente->second == recebido) return true;
            if (existente->second == "inteiro" && recebido == "decimal") {
                existente->second = "decimal";
                return true;
            }
            if (existente->second == "decimal" && recebido == "inteiro") return true;
            return tipoCompativelBR(existente->second, recebido) &&
                   tipoCompativelBR(recebido, existente->second);
        }
        const auto alternativasRecebidas = dividirTipoCompostoBR(recebido, '|');
        if (alternativasRecebidas.size() > 1) {
            for (const auto& recebida : alternativasRecebidas) {
                bool encontrada = false;
                const auto alternativasEsperadas = dividirTipoCompostoBR(esperado, '|');
                for (const auto& esperada : alternativasEsperadas) {
                    auto tentativa = bindings;
                    if (unificarTipoGenericoBR(esperada, recebida, tentativa)) {
                        bindings.swap(tentativa);
                        encontrada = true;
                        break;
                    }
                }
                if (!encontrada) return false;
            }
            return true;
        }
        const auto alternativas = dividirTipoCompostoBR(esperado, '|');
        if (alternativas.size() > 1) {
            for (const auto& alternativa : alternativas) {
                auto tentativa = bindings;
                if (unificarTipoGenericoBR(alternativa, recebido, tentativa)) {
                    bindings.swap(tentativa);
                    return true;
                }
            }
            return false;
        }
        if (!esperado.empty() && esperado.back() == '?')
            return recebido == "nulo" || unificarTipoGenericoBR(
                esperado.substr(0, esperado.size() - 1), recebido, bindings);
        if (esperado.rfind("mapa<", 0) == 0 && esperado.back() == '>') {
            if (recebido.rfind("mapa<", 0) != 0 || recebido.back() != '>') return false;
            const auto tiposEsperados = dividirTipoCompostoBR(esperado.substr(5, esperado.size() - 6), ',');
            const auto tiposRecebidos = dividirTipoCompostoBR(recebido.substr(5, recebido.size() - 6), ',');
            return tiposEsperados.size() == 2 && tiposRecebidos.size() == 2 &&
                unificarTipoGenericoBR(tiposEsperados[0], tiposRecebidos[0], bindings) &&
                unificarTipoGenericoBR(tiposEsperados[1], tiposRecebidos[1], bindings);
        }
        const std::vector<std::string> colecoesTipadas = {"lista<", "tupla<", "conjunto<"};
        for (const auto& prefixo : colecoesTipadas) {
            if (esperado.rfind(prefixo, 0) == 0 && esperado.back() == '>') {
                if (recebido.rfind(prefixo, 0) != 0 || recebido.back() != '>') return false;
                return unificarTipoGenericoBR(
                    esperado.substr(prefixo.size(), esperado.size() - prefixo.size() - 1),
                    recebido.substr(prefixo.size(), recebido.size() - prefixo.size() - 1), bindings);
            }
        }
        if (esperado.rfind("registro{", 0) == 0 && esperado.back() == '}') {
            if (recebido.rfind("registro{", 0) != 0 || recebido.back() != '}') return false;
            auto camposEsperados = dividirTipoCompostoBR(esperado.substr(9, esperado.size() - 10), ',');
            auto camposRecebidos = dividirTipoCompostoBR(recebido.substr(9, recebido.size() - 10), ',');
            std::map<std::string, std::string> mapaRecebido;
            for (const auto& campo : camposRecebidos) {
                auto partes = dividirTipoCompostoBR(campo, ':');
                if (partes.size() == 2) mapaRecebido[partes[0]] = partes[1];
            }
            for (const auto& campo : camposEsperados) {
                auto partes = dividirTipoCompostoBR(campo, ':');
                if (partes.size() != 2) return false;
                auto encontrado = mapaRecebido.find(partes[0]);
                if (encontrado == mapaRecebido.end() ||
                    !unificarTipoGenericoBR(partes[1], encontrado->second, bindings)) return false;
            }
            return true;
        }
        return tipoCompativelBR(esperado, recebido);
    }

    static std::string substituirTipoGenericoBR(const std::string& tipo,
        const std::map<std::string, std::string>& bindings) {
        const std::string tipoNormalizado = normalizarTipoNativoBR(tipo);
        if (tipoNormalizado != tipo)
            return substituirTipoGenericoBR(tipoNormalizado, bindings);
        auto variavel = bindings.find(tipo);
        if (variavel != bindings.end()) return variavel->second;
        if (ehVariavelGenericaBR(tipo)) return "qualquer";
        const auto alternativas = dividirTipoCompostoBR(tipo, '|');
        if (alternativas.size() > 1) {
            std::string resultado;
            for (const auto& alternativa : alternativas)
                resultado = unirTiposBR(resultado, substituirTipoGenericoBR(alternativa, bindings));
            return resultado;
        }
        if (!tipo.empty() && tipo.back() == '?')
            return unirTiposBR(substituirTipoGenericoBR(tipo.substr(0, tipo.size() - 1), bindings), "nulo");
        if (tipo.rfind("mapa<", 0) == 0 && tipo.back() == '>') {
            const auto partes = dividirTipoCompostoBR(tipo.substr(5, tipo.size() - 6), ',');
            if (partes.size() != 2) return tipo;
            return "mapa<" + substituirTipoGenericoBR(partes[0], bindings) + "," +
                substituirTipoGenericoBR(partes[1], bindings) + ">";
        }
        for (const auto& prefixo : std::vector<std::string>{"lista<", "tupla<", "conjunto<"}) {
            if (tipo.rfind(prefixo, 0) == 0 && tipo.back() == '>') {
                const auto elemento = substituirTipoGenericoBR(
                    tipo.substr(prefixo.size(), tipo.size() - prefixo.size() - 1), bindings);
                return prefixo + elemento + ">";
            }
        }
        if (tipo.rfind("registro{", 0) == 0 && tipo.back() == '}') {
            auto campos = dividirTipoCompostoBR(tipo.substr(9, tipo.size() - 10), ',');
            std::string resultado = "registro{";
            for (size_t i = 0; i < campos.size(); ++i) {
                auto partes = dividirTipoCompostoBR(campos[i], ':');
                if (partes.size() != 2) return tipo;
                if (i) resultado += ",";
                resultado += partes[0] + ":" + substituirTipoGenericoBR(partes[1], bindings);
            }
            return resultado + "}";
        }
        return tipo;
    }

    bool tipoAnotadoValidoBR(const std::string& tipo) const {
        if (tipo.empty()) return false;
        const auto alternativas = dividirTipoCompostoBR(tipo, '|');
        if (alternativas.size() > 1) {
            for (const auto& alternativa : alternativas)
                if (!tipoAnotadoValidoBR(alternativa)) return false;
            return true;
        }
        if (tipo.back() == '?') return tipoAnotadoValidoBR(tipo.substr(0, tipo.size() - 1));
        if (ehVariavelGenericaBR(tipo)) return true;
        const std::string normalizado = normalizarTipoNativoBR(tipo);
        if (normalizado != tipo) return tipoAnotadoValidoBR(normalizado);
        static const std::set<std::string> basicos = {
            "qualquer", "objeto", "inteiro", "inteiro8", "inteiro16", "inteiro32", "inteiro64",
            "natural8", "natural16", "natural32", "natural64",
            "decimal", "numero", "numerico", "texto", "caractere", "booleano", "nulo",
            "lista", "tupla", "conjunto", "mapa", "registro", "funcao", "tarefa", "gerador", "modulo", "instancia"
        };
        if (basicos.count(tipo) || classesConhecidas.count(tipo)) return true;
        if (tipo.rfind("mapa<", 0) == 0 && tipo.back() == '>') {
            const auto partes = dividirTipoCompostoBR(tipo.substr(5, tipo.size() - 6), ',');
            if (partes.size() != 2 || !tipoAnotadoValidoBR(partes[1])) return false;
            std::function<bool(const std::string&)> chaveValida =
                [&](const std::string& chaveOriginal) -> bool {
                    const std::string chave = normalizarTipoNativoBR(chaveOriginal);
                    const auto alternativasChave = dividirTipoCompostoBR(chave, '|');
                    if (alternativasChave.size() > 1) {
                        for (const auto& alternativa : alternativasChave)
                            if (!chaveValida(alternativa)) return false;
                        return true;
                    }
                    static const std::set<std::string> chavesPermitidas = {
                        "qualquer", "inteiro", "inteiro8", "inteiro16", "inteiro32", "inteiro64",
                        "natural8", "natural16", "natural32", "natural64",
                        "decimal", "texto", "booleano"
                    };
                    return chavesPermitidas.count(chave) || ehVariavelGenericaBR(chave);
                };
            return chaveValida(partes[0]);
        }
        for (const auto& prefixo : std::vector<std::string>{"lista<", "tupla<", "conjunto<"}) {
            if (tipo.rfind(prefixo, 0) == 0 && tipo.back() == '>')
                return tipoAnotadoValidoBR(tipo.substr(prefixo.size(), tipo.size() - prefixo.size() - 1));
        }
        if (tipo.rfind("registro{", 0) == 0 && tipo.back() == '}') {
            auto campos = dividirTipoCompostoBR(tipo.substr(9, tipo.size() - 10), ',');
            for (const auto& campo : campos) {
                auto partes = dividirTipoCompostoBR(campo, ':');
                if (partes.size() != 2 || partes[0].empty() || !tipoAnotadoValidoBR(partes[1])) return false;
            }
            return true;
        }
        return false;
    }

    bool tipoContemVariavelGenericaBR(const std::string& tipoOriginal) const {
        const std::string tipo = normalizarTipoNativoBR(tipoOriginal);
        if (ehVariavelGenericaBR(tipo)) return true;
        const auto alternativas = dividirTipoCompostoBR(tipo, '|');
        if (alternativas.size() > 1) {
            for (const auto& alternativa : alternativas)
                if (tipoContemVariavelGenericaBR(alternativa)) return true;
            return false;
        }
        if (!tipo.empty() && tipo.back() == '?')
            return tipoContemVariavelGenericaBR(tipo.substr(0, tipo.size() - 1));
        if (tipo.rfind("mapa<", 0) == 0 && tipo.back() == '>') {
            const auto partes = dividirTipoCompostoBR(tipo.substr(5, tipo.size() - 6), ',');
            return partes.size() == 2 &&
                (tipoContemVariavelGenericaBR(partes[0]) || tipoContemVariavelGenericaBR(partes[1]));
        }
        for (const auto& prefixo : std::vector<std::string>{"lista<", "tupla<", "conjunto<"}) {
            if (tipo.rfind(prefixo, 0) == 0 && tipo.back() == '>')
                return tipoContemVariavelGenericaBR(
                    tipo.substr(prefixo.size(), tipo.size() - prefixo.size() - 1));
        }
        if (tipo.rfind("registro{", 0) == 0 && tipo.back() == '}') {
            const auto campos = dividirTipoCompostoBR(tipo.substr(9, tipo.size() - 10), ',');
            for (const auto& campo : campos) {
                const auto partes = dividirTipoCompostoBR(campo, ':');
                if (partes.size() == 2 && tipoContemVariavelGenericaBR(partes[1]))
                    return true;
            }
        }
        return false;
    }

    std::string resolverRetornoContratoBR(const ContratoFuncaoSemanticoBR& contrato,
        const std::vector<const NoAST*>& argumentos,
        const std::map<std::string, std::string>& tipos) const {
        if (contrato.tipoRetorno.empty()) return "qualquer";
        std::map<std::string, std::string> bindings;
        const size_t limite = std::min(argumentos.size(), contrato.tiposParametros.size());
        for (size_t i = 0; i < limite; ++i) {
            if (contrato.tiposParametros[i].empty()) continue;
            const std::string recebido = inferirTipoExpressaoBR(argumentos[i], tipos);
            if (!unificarTipoGenericoBR(contrato.tiposParametros[i], recebido, bindings))
                return "qualquer";
        }
        return substituirTipoGenericoBR(contrato.tipoRetorno, bindings);
    }

    std::string inferirRetornoMetodoBR(const std::string& tipo, const std::string& metodo,
        const std::vector<const NoAST*>& argumentos,
        const std::map<std::string, std::string>& tipos) const {
        std::string atual = tipo;
        std::set<std::string> visitadas;
        while (!atual.empty() && visitadas.insert(atual).second) {
            auto classe = classesConhecidas.find(atual);
            if (classe == classesConhecidas.end()) return "qualquer";
            auto contrato = classe->second.contratosMetodos.find(metodo);
            if (contrato != classe->second.contratosMetodos.end() && !contrato->second.tipoRetorno.empty())
                return resolverRetornoContratoBR(contrato->second, argumentos, tipos);
            auto legado = classe->second.metodos.find(metodo);
            if (legado != classe->second.metodos.end()) return "qualquer";
            if (classe->second.classeMae.empty()) break;
            atual = atual.find("::") != std::string::npos
                ? atual.substr(0, atual.rfind("::") + 2) + classe->second.classeMae
                : classe->second.classeMae;
        }
        return "qualquer";
    }

    std::string inferirPropriedadeClasseBR(const std::string& tipo, const std::string& propriedade) const {
        std::string atual = tipo;
        std::set<std::string> visitadas;
        while (!atual.empty() && visitadas.insert(atual).second) {
            auto classe = classesConhecidas.find(atual);
            if (classe == classesConhecidas.end()) return "qualquer";
            auto campo = classe->second.propriedades.find(propriedade);
            if (campo != classe->second.propriedades.end()) return campo->second;
            if (classe->second.classeMae.empty()) break;
            atual = atual.find("::") != std::string::npos
                ? atual.substr(0, atual.rfind("::") + 2) + classe->second.classeMae
                : classe->second.classeMae;
        }
        return "qualquer";
    }

    std::string inferirTipoExpressaoBR(const NoAST* expressao,
                                       const std::map<std::string, std::string>& tipos) const {
        if (!expressao) return "nulo";
        switch (expressao->tipo) {
            case NO_NUMERO_INT: return "inteiro";
            case NO_NUMERO_DEC: return "decimal";
            case NO_TEXTO_LITERAL: case NO_TEXTO_INTERPOLADO: return "texto";
            case NO_BOOLEANO: return "booleano";
            case NO_NULO: return "nulo";
            case NO_IDENTIFICADOR: {
                auto tipo = tipos.find(expressao->nome);
                if (tipo != tipos.end()) return tipo->second;
                if (assinaturas.count(expressao->nome)) return "funcao";
                if (modulosPorAlias.count(expressao->nome)) return "modulo";
                return "qualquer";
            }
            case NO_LISTA_LITERAL: {
                std::string elemento;
                for (const auto& item : expressao->filhos) {
                    const std::string atual = inferirTipoExpressaoBR(item.get(), tipos);
                    if (elemento.empty()) elemento = atual;
                    else if (elemento != atual) elemento = "qualquer";
                }
                return "lista<" + (elemento.empty() ? std::string("qualquer") : elemento) + ">";
            }
            case NO_REGISTRO_LITERAL: {
                std::string resultado = "registro{";
                bool primeiro = true;
                for (const auto& campo : expressao->filhos) {
                    if (!campo || campo->filhos.empty()) continue;
                    if (!primeiro) resultado += ",";
                    resultado += campo->nome + ":" + inferirTipoExpressaoBR(campo->filhos[0].get(), tipos);
                    primeiro = false;
                }
                return resultado + "}";
            }
            case NO_CHAMADA_FUNCAO: {
                const std::string classe = inferirTipoInstancia(expressao);
                if (!classe.empty()) return classe;
                std::string nome = expressao->nome;
                std::vector<const NoAST*> argumentos;
                const NoAST* chamado = nullptr;
                if (nome == "__parenteses__" && !expressao->filhos.empty()) {
                    chamado = expressao->filhos[0].get();
                    for (size_t i = 1; i < expressao->filhos.size(); ++i)
                        argumentos.push_back(expressao->filhos[i].get());
                    if (chamado && chamado->tipo == NO_IDENTIFICADOR) nome = chamado->nome;
                    else if (chamado && chamado->tipo == NO_ACESSO_PROPRIEDADE &&
                             !chamado->filhos.empty() && chamado->filhos[0]) {
                        const NoAST* receptor = chamado->filhos[0].get();
                        const std::string tipoReceptor = inferirTipoExpressaoBR(receptor, tipos);
                        if (buscarClasse(tipoReceptor)) {
                            const std::string retornoMetodo = inferirRetornoMetodoBR(
                                tipoReceptor, chamado->valTexto, argumentos, tipos);
                            if (retornoMetodo != "qualquer") return retornoMetodo;
                        }
                        if (receptor->tipo == NO_IDENTIFICADOR) {
                            auto modulo = modulosPorAlias.find(receptor->nome);
                            if (modulo != modulosPorAlias.end()) {
                                auto contrato = modulo->second.contratosFuncoes.find(chamado->valTexto);
                                if (contrato != modulo->second.contratosFuncoes.end())
                                    return resolverRetornoContratoBR(contrato->second, argumentos, tipos);
                            }
                        }
                    }
                } else {
                    for (const auto& argumento : expressao->filhos) argumentos.push_back(argumento.get());
                }
                if (nome == "tupla" || nome == "criar_tupla" || nome == "para_tupla") {
                    std::string elemento = "qualquer";
                    if (argumentos.size() == 1) {
                        const std::string origem = inferirTipoExpressaoBR(argumentos[0], tipos);
                        if ((origem.rfind("lista<", 0) == 0 || origem.rfind("tupla<", 0) == 0) &&
                            origem.back() == '>')
                            elemento = origem.substr(6, origem.size() - 7);
                        else if (origem.rfind("conjunto<", 0) == 0 && origem.back() == '>')
                            elemento = origem.substr(9, origem.size() - 10);
                        else if (nome == "para_tupla" && normalizarTipoNativoBR(origem).rfind("mapa<", 0) == 0) {
                            const std::string mapaOrigem = normalizarTipoNativoBR(origem);
                            const auto partes = dividirTipoCompostoBR(mapaOrigem.substr(5, mapaOrigem.size() - 6), ',');
                            if (partes.size() == 2) elemento = partes[0];
                        } else elemento = origem;
                    } else if (!argumentos.empty()) {
                        elemento = inferirTipoExpressaoBR(argumentos[0], tipos);
                        for (size_t i = 1; i < argumentos.size(); ++i)
                            if (inferirTipoExpressaoBR(argumentos[i], tipos) != elemento) {
                                elemento = "qualquer";
                                break;
                            }
                    }
                    return "tupla<" + elemento + ">";
                }
                if (nome == "conjunto" || nome == "criar_conjunto" || nome == "para_conjunto") {
                    std::string elemento = "qualquer";
                    if (argumentos.size() == 1) {
                        const std::string origem = inferirTipoExpressaoBR(argumentos[0], tipos);
                        if ((origem.rfind("lista<", 0) == 0 || origem.rfind("tupla<", 0) == 0) &&
                            origem.back() == '>')
                            elemento = origem.substr(6, origem.size() - 7);
                        else if (origem.rfind("conjunto<", 0) == 0 && origem.back() == '>')
                            elemento = origem.substr(9, origem.size() - 10);
                        else if (normalizarTipoNativoBR(origem).rfind("mapa<", 0) == 0) {
                            const std::string mapaOrigem = normalizarTipoNativoBR(origem);
                            const auto partes = dividirTipoCompostoBR(mapaOrigem.substr(5, mapaOrigem.size() - 6), ',');
                            if (partes.size() == 2) elemento = partes[0];
                        } else elemento = origem;
                    } else if (!argumentos.empty()) {
                        elemento = inferirTipoExpressaoBR(argumentos[0], tipos);
                        for (size_t i = 1; i < argumentos.size(); ++i)
                            if (inferirTipoExpressaoBR(argumentos[i], tipos) != elemento) {
                                elemento = "qualquer";
                                break;
                            }
                    }
                    return "conjunto<" + elemento + ">";
                }
                if (nome == "para_lista" && argumentos.size() == 1) {
                    const std::string origem = inferirTipoExpressaoBR(argumentos[0], tipos);
                    if (origem.rfind("tupla<", 0) == 0) return "lista<" + origem.substr(6, origem.size() - 7) + ">";
                    if (origem.rfind("conjunto<", 0) == 0) return "lista<" + origem.substr(9, origem.size() - 10) + ">";
                    const std::string mapaOrigem = normalizarTipoNativoBR(origem);
                    if (mapaOrigem.rfind("mapa<", 0) == 0 && mapaOrigem.back() == '>') {
                        const auto partes = dividirTipoCompostoBR(mapaOrigem.substr(5, mapaOrigem.size() - 6), ',');
                        if (partes.size() == 2) return "lista<" + partes[0] + ">";
                    }
                }
                if (nome == "para_tupla" && argumentos.size() == 1) {
                    const std::string origem = normalizarTipoNativoBR(
                        inferirTipoExpressaoBR(argumentos[0], tipos));
                    if (origem.rfind("mapa<", 0) == 0 && origem.back() == '>') {
                        const auto partes = dividirTipoCompostoBR(origem.substr(5, origem.size() - 6), ',');
                        if (partes.size() == 2) return "tupla<" + partes[0] + ">";
                    }
                }
                if (nome == "mapa" || nome == "criar_mapa") {
                    std::string tipoChave = "qualquer", tipoValor = "qualquer";
                    if (argumentos.size() >= 2 && argumentos.size() % 2 == 0) {
                        tipoChave = inferirTipoExpressaoBR(argumentos[0], tipos);
                        tipoValor = inferirTipoExpressaoBR(argumentos[1], tipos);
                        for (size_t i = 2; i + 1 < argumentos.size(); i += 2) {
                            tipoChave = unirTiposBR(tipoChave,
                                inferirTipoExpressaoBR(argumentos[i], tipos));
                            tipoValor = unirTiposBR(tipoValor,
                                inferirTipoExpressaoBR(argumentos[i + 1], tipos));
                        }
                    }
                    return "mapa<" + tipoChave + "," + tipoValor + ">";
                }
                if (nome == "para_mapa" && argumentos.size() == 1)
                    return "mapa<texto,qualquer>";
                auto assinatura = assinaturas.find(nome);
                if (assinatura != assinaturas.end())
                    return resolverRetornoContratoBR(assinatura->second, argumentos, tipos);
                auto retorno = retornosDeclarados.find(nome);
                return retorno != retornosDeclarados.end() ? retorno->second : "qualquer";
            }
            case NO_CHAMADA_METODO: {
                if (expressao->filhos.empty() || !expressao->filhos[0]) return "qualquer";
                const std::string tipoReceptor = inferirTipoExpressaoBR(expressao->filhos[0].get(), tipos);
                std::vector<const NoAST*> argumentos;
                for (size_t i = 1; i < expressao->filhos.size(); ++i)
                    argumentos.push_back(expressao->filhos[i].get());
                if (tipoReceptor.rfind("tupla<", 0) == 0 || tipoReceptor == "tupla") {
                    const std::string elemento = tipoReceptor.rfind("tupla<", 0) == 0
                        ? tipoReceptor.substr(6, tipoReceptor.size() - 7) : "qualquer";
                    if (expressao->nome == "tamanho" || expressao->nome == "comprimento") return "inteiro";
                    if (expressao->nome == "obter" && argumentos.size() == 1) return elemento;
                    if (expressao->nome == "para_lista") return "lista<" + elemento + ">";
                }
                if (tipoReceptor.rfind("conjunto<", 0) == 0 || tipoReceptor == "conjunto") {
                    const std::string elemento = tipoReceptor.rfind("conjunto<", 0) == 0
                        ? tipoReceptor.substr(9, tipoReceptor.size() - 10) : "qualquer";
                    if (expressao->nome == "tamanho" || expressao->nome == "comprimento") return "inteiro";
                    if (expressao->nome == "contem" || expressao->nome == "remover") return "booleano";
                    if (expressao->nome == "adicionar" || expressao->nome == "uniao" ||
                        expressao->nome == "intersecao" || expressao->nome == "diferenca")
                        return "conjunto<" + elemento + ">";
                    if (expressao->nome == "para_lista") return "lista<" + elemento + ">";
                }
                const std::string mapaNormalizado = normalizarTipoNativoBR(tipoReceptor);
                if (mapaNormalizado.rfind("mapa<", 0) == 0 && mapaNormalizado.back() == '>') {
                    const auto partes = dividirTipoCompostoBR(mapaNormalizado.substr(5, mapaNormalizado.size() - 6), ',');
                    if (partes.size() == 2) {
                        const std::string chave = partes[0], valor = partes[1];
                        if (expressao->nome == "tamanho" || expressao->nome == "comprimento") return "inteiro";
                        if (expressao->nome == "vazio") return "booleano";
                        if (expressao->nome == "obter" && argumentos.size() == 1) return valor;
                        if (expressao->nome == "definir" && argumentos.size() == 2) return valor;
                        if (expressao->nome == "remover" || expressao->nome == "contem") return "booleano";
                        if (expressao->nome == "chaves") return "lista<" + chave + ">";
                        if (expressao->nome == "valores") return "lista<" + valor + ">";
                        if (expressao->nome == "entradas") return "lista<tupla<qualquer>>";
                        if (expressao->nome == "limpar") return mapaNormalizado;
                    }
                }
                return inferirRetornoMetodoBR(tipoReceptor, expressao->nome, argumentos, tipos);
            }
            case NO_ACESSO_PROPRIEDADE: {
                if (expressao->filhos.empty() || !expressao->filhos[0]) return "qualquer";
                const std::string tipoReceptor = inferirTipoExpressaoBR(expressao->filhos[0].get(), tipos);
                const std::string mapaNormalizado = normalizarTipoNativoBR(tipoReceptor);
                if (mapaNormalizado.rfind("mapa<", 0) == 0 &&
                    (expressao->valTexto == "tamanho" || expressao->valTexto == "comprimento")) return "inteiro";
                if (mapaNormalizado.rfind("mapa<", 0) == 0 && expressao->valTexto == "vazio") return "booleano";
                return inferirPropriedadeClasseBR(tipoReceptor, expressao->valTexto);
            }
            case NO_OPERACAO_UNARIA:
                if (expressao->operador == "nao" || expressao->operador == "!") return "booleano";
                return expressao->filhos.empty() ? "qualquer" : inferirTipoExpressaoBR(expressao->filhos[0].get(), tipos);
            case NO_OPERACAO_BINARIA: {
                const std::string op = expressao->operador;
                if (op == "e" || op == "ou" || op == "igual" || op == "==" || op == "!=" ||
                    op == ">" || op == "<" || op == ">=" || op == "<=") return "booleano";
                if (expressao->filhos.size() < 2) return "qualquer";
                const std::string a = inferirTipoExpressaoBR(expressao->filhos[0].get(), tipos);
                const std::string b = inferirTipoExpressaoBR(expressao->filhos[1].get(), tipos);
                if (op == "+" && (a == "texto" || b == "texto")) return "texto";
                if (a == "decimal" || b == "decimal") return "decimal";
                if (a == "inteiro" && b == "inteiro") return "inteiro";
                return "qualquer";
            }
            case NO_ACESSO_INDICE: {
                if (expressao->filhos.empty()) return "qualquer";
                const std::string base = inferirTipoExpressaoBR(expressao->filhos[0].get(), tipos);
                if (base.rfind("lista<", 0) == 0 && base.back() == '>')
                    return base.substr(6, base.size() - 7);
                const std::string mapaNormalizado = normalizarTipoNativoBR(base);
                if (mapaNormalizado.rfind("mapa<", 0) == 0 && mapaNormalizado.back() == '>') {
                    const auto partes = dividirTipoCompostoBR(mapaNormalizado.substr(5, mapaNormalizado.size() - 6), ',');
                    if (partes.size() == 2) return partes[1];
                }
                return "qualquer";
            }
            default: return "qualquer";
        }
    }

    static std::map<std::string, std::string> mesclarTiposFluxo(
        const std::map<std::string, std::string>& ramoA,
        const std::map<std::string, std::string>& ramoB) {
        std::map<std::string, std::string> resultado;
        for (const auto& item : ramoA) {
            auto outro = ramoB.find(item.first);
            if (outro != ramoB.end() && outro->second == item.second)
                resultado.emplace(item.first, item.second);
        }
        return resultado;
    }

    void analisarNo(const NoAST* no, const std::set<std::string>& bloqueados,
                    std::map<std::string, std::string>& tipos,
                    const std::string& classeAtual = {});

    void analisarBlocoFluxo(const NoAST* bloco, const std::set<std::string>& bloqueados,
                            std::map<std::string, std::string>& tipos,
                            const std::string& classeAtual) {
        if (!bloco) return;
        const auto declaracoesAnteriores = tiposDeclarados;
        if (bloco->tipo == NO_BLOCO) {
            for (const auto& comando : bloco->filhos)
                if (comando) analisarNo(comando.get(), bloqueados, tipos, classeAtual);
        } else {
            analisarNo(bloco, bloqueados, tipos, classeAtual);
        }
        tiposDeclarados = declaracoesAnteriores;
    }

    void atualizarTipoAposEscrita(const NoAST* no,
                                  std::map<std::string, std::string>& tipos) const {
        if (!no || (no->tipo != NO_DECLARACAO && no->tipo != NO_CONSTANTE &&
                    no->tipo != NO_ATRIBUICAO)) return;
        if (no->nome.empty() || no->nome == "__propriedade__" || no->nome == "__indice__")
            return;
        const NoAST* valor = no->filhos.empty() ? nullptr : no->filhos[0].get();
        if ((no->tipo == NO_DECLARACAO || no->tipo == NO_CONSTANTE) &&
            !no->operador.empty()) {
            tipos[no->nome] = normalizarTipoNativoBR(no->operador);
            return;
        }
        auto declarado = tiposDeclarados.find(no->nome);
        if (declarado != tiposDeclarados.end()) {
            tipos[no->nome] = normalizarTipoNativoBR(declarado->second);
            return;
        }
        const std::string tipo = inferirTipoExpressaoBR(valor, tipos);
        if (tipo.empty() || tipo == "qualquer") tipos.erase(no->nome);
        else tipos[no->nome] = tipo;
    }

    void calcularTiposFluxoNo(const NoAST* no, std::map<std::string, std::string>& tipos) const {
        if (!no) return;
        if (no->tipo == NO_FUNCAO || no->tipo == NO_TAREFA || no->tipo == NO_CLASSE) return;

        if (no->tipo == NO_BLOCO) {
            for (const auto& comando : no->filhos)
                if (comando) calcularTiposFluxoNo(comando.get(), tipos);
            return;
        }
        if (no->tipo == NO_DECLARACAO || no->tipo == NO_CONSTANTE ||
            (no->tipo == NO_ATRIBUICAO && no->nome != "__propriedade__" &&
             no->nome != "__indice__")) {
            atualizarTipoAposEscrita(no, tipos);
            return;
        }
        if (no->tipo == NO_SE) {
            auto ramoVerdadeiro = tipos;
            auto ramoFalso = tipos;
            if (no->filhos.size() > 1)
                calcularTiposFluxoNo(no->filhos[1].get(), ramoVerdadeiro);
            if (no->filhos.size() > 2 && no->filhos[2])
                calcularTiposFluxoNo(no->filhos[2].get(), ramoFalso);
            tipos = mesclarTiposFluxo(ramoVerdadeiro, ramoFalso);
            return;
        }
        if (no->tipo == NO_ENQUANTO || no->tipo == NO_REPITA) {
            const size_t indiceBloco = 1;
            auto corpo = tipos;
            if (no->filhos.size() > indiceBloco)
                calcularTiposFluxoNo(no->filhos[indiceBloco].get(), corpo);
            tipos = mesclarTiposFluxo(tipos, corpo); // zero iterações é sempre possível.
            return;
        }
        if (no->tipo == NO_PARA_CADA) {
            auto corpo = tipos;
            corpo.erase(no->nome);
            if (no->filhos.size() > 1)
                calcularTiposFluxoNo(no->filhos[1].get(), corpo);
            tipos = mesclarTiposFluxo(tipos, corpo);
            return;
        }
        if (no->tipo == NO_CONTE) {
            auto corpo = tipos;
            corpo.erase(no->nome);
            if (no->filhos.size() > 2)
                calcularTiposFluxoNo(no->filhos[2].get(), corpo);
            tipos = mesclarTiposFluxo(tipos, corpo);
            return;
        }
        if (no->tipo == NO_CONTEXT_MANAGER) {
            auto corpo = tipos;
            corpo.erase(no->nome);
            if (no->filhos.size() > 1)
                calcularTiposFluxoNo(no->filhos[1].get(), corpo);
            tipos = mesclarTiposFluxo(tipos, corpo);
            return;
        }
        if (no->tipo == NO_TENTE_CAPTURE) {
            auto tentativa = tipos;
            auto captura = tipos;
            if (!no->filhos.empty())
                calcularTiposFluxoNo(no->filhos[0].get(), tentativa);
            captura.erase(no->nome);
            if (no->filhos.size() > 1)
                calcularTiposFluxoNo(no->filhos[1].get(), captura);
            tipos = mesclarTiposFluxo(tentativa, captura);
            return;
        }
        if (no->tipo == NO_ESCOLHA_CASO) {
            std::set<std::string> escritos;
            coletarEscritas(no, escritos);
            for (const auto& nome : escritos) tipos.erase(nome);
            return;
        }

        for (const auto& filho : no->filhos)
            if (filho) calcularTiposFluxoNo(filho.get(), tipos);
        for (const auto& item : no->propriedades)
            if (item.second) calcularTiposFluxoNo(item.second.get(), tipos);
    }

    const MetadadosClasseSemanticosBR* buscarClasse(const std::string& tipo) const {
        auto classe = classesConhecidas.find(tipo);
        return classe == classesConhecidas.end() ? nullptr : &classe->second;
    }

    bool tipoImplementaContratoBR(const std::string& contratoEsperado,
                                  const std::string& tipoRecebido) const {
        auto contrato = classesConhecidas.find(contratoEsperado);
        if (contrato == classesConhecidas.end() || !contrato->second.ehContrato) return false;
        std::string atual = tipoRecebido;
        std::set<std::string> visitadas;
        while (!atual.empty() && visitadas.insert(atual).second) {
            const auto* classe = buscarClasse(atual);
            if (!classe) return false;
            std::string escopo;
            const auto separador = atual.rfind("::");
            if (separador != std::string::npos) escopo = atual.substr(0, separador + 2);
            for (const auto& nomeContrato : classe->contratosImplementados)
                if (nomeContrato == contratoEsperado ||
                    (!escopo.empty() && escopo + nomeContrato == contratoEsperado)) return true;
            if (classe->classeMae.empty()) break;
            atual = escopo.empty() ? classe->classeMae : escopo + classe->classeMae;
        }
        return false;
    }

    bool expressaoCompativelTipoBR(const std::string& esperadoOriginal,
                                   const std::string& recebido,
                                   const NoAST* expressao,
                                   const std::map<std::string, std::string>& tipos) const {
        const std::string esperado = normalizarTipoNativoBR(
            esperadoOriginal.empty() ? "qualquer" : esperadoOriginal);
        const std::string tipoNumericoRestrito = esperado;
        long double minimo = 0.0L;
        long double maximo = 0.0L;
        bool possuiFaixaInteira = true;
        const long double limiteInt64 = static_cast<long double>(std::numeric_limits<int64_t>::max());
        switch (tipoNumericoRestrito == "inteiro8" ? 1 :
                tipoNumericoRestrito == "inteiro16" ? 2 :
                tipoNumericoRestrito == "inteiro32" ? 3 :
                tipoNumericoRestrito == "inteiro64" ? 4 :
                tipoNumericoRestrito == "natural8" ? 5 :
                tipoNumericoRestrito == "natural16" ? 6 :
                tipoNumericoRestrito == "natural32" ? 7 :
                tipoNumericoRestrito == "natural64" ? 8 : 0) {
            case 1: minimo = -128.0L; maximo = 127.0L; break;
            case 2: minimo = -32768.0L; maximo = 32767.0L; break;
            case 3: minimo = -2147483648.0L; maximo = 2147483647.0L; break;
            case 4: minimo = static_cast<long double>(std::numeric_limits<int64_t>::min());
                    maximo = limiteInt64; break;
            case 5: minimo = 0.0L; maximo = 255.0L; break;
            case 6: minimo = 0.0L; maximo = 65535.0L; break;
            case 7: minimo = 0.0L; maximo = 4294967295.0L; break;
            case 8: minimo = 0.0L; maximo = limiteInt64; break;
            default: possuiFaixaInteira = false; break;
        }
        if (possuiFaixaInteira) {
            if (recebido == "qualquer" ||
                normalizarTipoNativoBR(recebido) == tipoNumericoRestrito) return true;
            if (recebido != "inteiro" || !expressao) return false;

            long double valor = 0.0L;
            bool literalConhecido = false;
            if (expressao->tipo == NO_NUMERO_INT) {
                valor = static_cast<long double>(expressao->valInteiro);
                literalConhecido = true;
            } else if (expressao->tipo == NO_OPERACAO_UNARIA &&
                       expressao->operador == "-" && !expressao->filhos.empty() &&
                       expressao->filhos[0] && expressao->filhos[0]->tipo == NO_NUMERO_INT) {
                valor = -static_cast<long double>(expressao->filhos[0]->valInteiro);
                literalConhecido = true;
            } else if (expressao->tipo == NO_IDENTIFICADOR) {
                auto conhecido = tipos.find(expressao->nome);
                return conhecido != tipos.end() &&
                       normalizarTipoNativoBR(conhecido->second) == tipoNumericoRestrito;
            }
            return literalConhecido && valor >= minimo && valor <= maximo;
        }
        if (esperado != "caractere" &&
            tipoCompativelComContratosBR(esperado, recebido)) return true;
        const auto alternativas = dividirTipoCompostoBR(esperado, '|');
        if (alternativas.size() > 1) {
            for (const auto& alternativa : alternativas)
                if (expressaoCompativelTipoBR(alternativa, recebido, expressao, tipos)) return true;
            return false;
        }
        if (!esperado.empty() && esperado.back() == '?')
            return recebido == "nulo" || expressaoCompativelTipoBR(
                esperado.substr(0, esperado.size() - 1), recebido, expressao, tipos);
        if (esperado == "caractere") {
            if (recebido == "caractere") return true;
            if (expressao && expressao->tipo == NO_TEXTO_LITERAL)
                return quantidadeGrafemasUTF8BR(expressao->valTexto, expressao->linha) == 1;
            if (expressao && expressao->tipo == NO_IDENTIFICADOR) {
                auto tipo = tipos.find(expressao->nome);
                return tipo != tipos.end() && tipo->second == "caractere";
            }
            return false;
        }
        return tipoCompativelComContratosBR(esperado, recebido);
    }

    bool tipoCompativelComContratosBR(const std::string& esperadoOriginal,
                                      const std::string& recebidoOriginal) const {
        const std::string esperado = normalizarTipoNativoBR(esperadoOriginal);
        const std::string recebido = normalizarTipoNativoBR(recebidoOriginal);
        if (tipoCompativelBR(esperado, recebido)) return true;
        if (esperado == "instancia") {
            auto classe = classesConhecidas.find(recebido);
            if (classe != classesConhecidas.end() && !classe->second.ehContrato) return true;
        }
        const auto alternativasEsperadas = dividirTipoCompostoBR(esperado, '|');
        const auto alternativasRecebidas = dividirTipoCompostoBR(recebido, '|');
        if (alternativasEsperadas.size() > 1) {
            for (const auto& alternativaRecebida : alternativasRecebidas) {
                bool compativel = false;
                for (const auto& alternativaEsperada : alternativasEsperadas)
                    if (tipoCompativelComContratosBR(alternativaEsperada, alternativaRecebida)) {
                        compativel = true;
                        break;
                    }
                if (!compativel) return false;
            }
            return true;
        }
        if (alternativasRecebidas.size() > 1) {
            for (const auto& alternativaRecebida : alternativasRecebidas)
                if (!tipoCompativelComContratosBR(esperado, alternativaRecebida)) return false;
            return true;
        }
        if (!esperado.empty() && esperado.back() == '?')
            return recebido == "nulo" || tipoCompativelComContratosBR(
                esperado.substr(0, esperado.size() - 1), recebido);
        return tipoImplementaContratoBR(esperado, recebido);
    }

    void validarArgumentosContratadosBR(const NoAST* chamada, const std::string& nome,
        const ContratoFuncaoSemanticoBR& contrato, const std::vector<const NoAST*>& argumentos,
        const std::map<std::string, std::string>& tipos) {
        const size_t limite = std::min(argumentos.size(), contrato.tiposParametros.size());
        std::map<std::string, std::string> bindings;
        for (size_t i = 0; i < limite; ++i) {
            const std::string& esperado = contrato.tiposParametros[i];
            if (esperado.empty()) continue;
            const std::string recebido = inferirTipoExpressaoBR(argumentos[i], tipos);
            if (!unificarTipoGenericoBR(esperado, recebido, bindings) &&
                (tipoContemVariavelGenericaBR(esperado) ||
                 !expressaoCompativelTipoBR(esperado, recebido, argumentos[i], tipos)))
                erros.push_back("Erro semântico [Linha " + std::to_string(argumentos[i] ? argumentos[i]->linha : chamada->linha) +
                    ", Coluna " + std::to_string(argumentos[i] ? argumentos[i]->coluna : chamada->coluna) +
                    "]: argumento " + std::to_string(i + 1) + " de '" + nome +
                    "' espera '" + esperado + "', mas recebeu '" + recebido + "'");
        }
    }

    void validarMetodoClasse(const NoAST* chamada, const std::string& tipo,
        const std::string& metodo, const std::vector<const NoAST*>& argumentos,
        const std::map<std::string, std::string>& tipos) {
        std::string atual = tipo;
        std::set<std::string> visitadas;
        while (!atual.empty() && visitadas.insert(atual).second) {
            const auto* classe = buscarClasse(atual);
            if (!classe) break;
            auto assinatura = classe->metodos.find(metodo);
            if (assinatura != classe->metodos.end()) {
                if (assinatura->second != argumentos.size()) {
                    erros.push_back("Erro semântico [Linha " + std::to_string(chamada->linha) +
                        ", Coluna " + std::to_string(chamada->coluna) +
                        "]: método '" + metodo + "' da classe '" + tipo + "' espera " +
                        std::to_string(assinatura->second) + " argumento(s), mas recebeu " +
                        std::to_string(argumentos.size()));
                } else {
                    auto contrato = classe->contratosMetodos.find(metodo);
                    if (contrato != classe->contratosMetodos.end())
                        validarArgumentosContratadosBR(chamada, tipo + "." + metodo,
                            contrato->second, argumentos, tipos);
                }
                return;
            }
            if (classe->classeMae.empty()) break;
            if (atual.find("::") != std::string::npos)
                atual = atual.substr(0, atual.rfind("::") + 2) + classe->classeMae;
            else atual = classe->classeMae;
        }
        erros.push_back("Erro semântico [Linha " + std::to_string(chamada->linha) +
            ", Coluna " + std::to_string(chamada->coluna) +
            "]: método '" + metodo + "' não declarado na classe '" + tipo + "'");
    }

    bool validarPropriedadeModulo(const NoAST* chamada, const NoAST* receptor,
                                  const std::string& propriedade,
                                  const std::set<std::string>& bloqueados,
                                  const std::vector<const NoAST*>& argumentos, bool eChamada,
                                  const std::map<std::string, std::string>& tipos) {
        if (!receptor || receptor->tipo != NO_IDENTIFICADOR) return false;
        (void)bloqueados; // aliases locais são removidos do mapa ao entrar no escopo.
        auto modulo = modulosPorAlias.find(receptor->nome);
        if (modulo == modulosPorAlias.end()) return false;

        if (!modulo->second.exportacoes.count(propriedade)) {
            erros.push_back("Erro semântico [Linha " + std::to_string(chamada->linha) +
                ", Coluna " + std::to_string(chamada->coluna) +
                "]: módulo '" + receptor->nome + "' não exporta o símbolo '" +
                propriedade + "'");
            return true;
        }

        if (!eChamada) return true;
        auto funcao = modulo->second.funcoes.find(propriedade);
        if (funcao != modulo->second.funcoes.end()) {
            if (funcao->second != argumentos.size())
                erros.push_back("Erro semântico [Linha " + std::to_string(chamada->linha) +
                    ", Coluna " + std::to_string(chamada->coluna) +
                    "]: função exportada '" + receptor->nome + "." + propriedade +
                    "' espera " + std::to_string(funcao->second) +
                    " argumento(s), mas recebeu " + std::to_string(argumentos.size()));
            else {
                auto contrato = modulo->second.contratosFuncoes.find(propriedade);
                if (contrato != modulo->second.contratosFuncoes.end())
                    validarArgumentosContratadosBR(chamada, receptor->nome + "." + propriedade,
                        contrato->second, argumentos, tipos);
            }
            return true;
        }

        auto classe = modulo->second.classes.find(propriedade);
        if (classe != modulo->second.classes.end()) {
            auto construtor = classe->second.metodos.find("construtor");
            if (construtor != classe->second.metodos.end() &&
                construtor->second != argumentos.size())
                erros.push_back("Erro semântico [Linha " + std::to_string(chamada->linha) +
                    ", Coluna " + std::to_string(chamada->coluna) +
                    "]: construtor de '" + receptor->nome + "." + propriedade +
                    "' espera " + std::to_string(construtor->second) +
                    " argumento(s), mas recebeu " + std::to_string(argumentos.size()));
            else {
                auto contrato = classe->second.contratosMetodos.find("construtor");
                if (contrato != classe->second.contratosMetodos.end())
                    validarArgumentosContratadosBR(chamada, receptor->nome + "." + propriedade,
                        contrato->second, argumentos, tipos);
            }
            return true;
        }
        return true;
    }

    void validarChamadaDePropriedade(const NoAST* chamada, const NoAST* acesso,
        const std::vector<const NoAST*>& argumentos, const std::set<std::string>& bloqueados,
        const std::map<std::string, std::string>& tipos) {
        if (!acesso || acesso->tipo != NO_ACESSO_PROPRIEDADE || acesso->filhos.empty()) return;
        const NoAST* receptor = acesso->filhos[0].get();
        if (validarPropriedadeModulo(chamada, receptor, acesso->valTexto, bloqueados,
                                    argumentos, true, tipos)) return;
        const std::string tipoReceptor = inferirTipoExpressaoBR(receptor, tipos);
        if (buscarClasse(tipoReceptor))
            validarMetodoClasse(chamada, tipoReceptor, acesso->valTexto, argumentos, tipos);
    }

    void validarChamadaDeMetodo(const NoAST* chamada, const NoAST* receptor,
        const std::string& metodo, const std::vector<const NoAST*>& argumentos,
        const std::set<std::string>& bloqueados,
        const std::map<std::string, std::string>& tipos) {
        if (validarPropriedadeModulo(chamada, receptor, metodo, bloqueados,
                                    argumentos, true, tipos)) return;
        const std::string tipoReceptor = inferirTipoExpressaoBR(receptor, tipos);
        if (buscarClasse(tipoReceptor))
            validarMetodoClasse(chamada, tipoReceptor, metodo, argumentos, tipos);
    }

    void validarAcessoPropriedade(const NoAST* acesso, const std::set<std::string>& bloqueados,
                                  const std::map<std::string, std::string>& tipos) {
        if (!acesso || acesso->tipo != NO_ACESSO_PROPRIEDADE || acesso->filhos.empty()) return;
        const std::vector<const NoAST*> semArgumentos;
        (void)validarPropriedadeModulo(acesso, acesso->filhos[0].get(),
            acesso->valTexto, bloqueados, semArgumentos, false, tipos);
    }

    void validarParametros(const NoAST* funcao) {
        if (!funcao) return;
        std::set<std::string> vistos;
        for (const auto& parametro : funcao->filhos) {
            if (!parametro || parametro->tipo != NO_IDENTIFICADOR) continue;
            if (!vistos.insert(parametro->nome).second) {
                erros.push_back("Erro semântico [Linha " + std::to_string(parametro->linha) +
                    ", Coluna " + std::to_string(parametro->coluna) +
                    "]: parâmetro duplicado '" + parametro->nome +
                    "' na função/tarefa '" + funcao->nome + "'");
            }
            if (!parametro->operador.empty() && !tipoAnotadoValidoBR(parametro->operador)) {
                erros.push_back("Erro semântico [Linha " + std::to_string(parametro->linha) +
                    ", Coluna " + std::to_string(parametro->coluna) +
                    "]: tipo de parâmetro desconhecido '" + parametro->operador +
                    "' em '" + funcao->nome + "'");
            }
        }
    }

    void validarDeclaracoesRec(const NoAST* no) {
        if (!no) return;
        if ((no->tipo == NO_DECLARACAO || no->tipo == NO_CONSTANTE) &&
            !no->operador.empty() && !tipoAnotadoValidoBR(no->operador)) {
            erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                ", Coluna " + std::to_string(no->coluna) +
                "]: tipo de variável desconhecido '" + no->operador +
                "' em '" + no->nome + "'");
        }
        if (no->tipo == NO_FUNCAO || no->tipo == NO_TAREFA) {
            validarParametros(no);
            if (!no->valTexto.empty() && !tipoAnotadoValidoBR(no->valTexto))
                erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                    ", Coluna " + std::to_string(no->coluna) +
                    "]: tipo de retorno desconhecido '" + no->valTexto +
                    "' em '" + no->nome + "'");
        }
        if (no->tipo == NO_CONTRATO) {
            std::set<std::string> metodos;
            for (const auto& membro : no->filhos) {
                if (!membro || membro->tipo != NO_FUNCAO) continue;
                validarParametros(membro.get());
                if (!metodos.insert(membro->nome).second)
                    erros.push_back("Erro semântico [Linha " + std::to_string(membro->linha) +
                        ", Coluna " + std::to_string(membro->coluna) +
                        "]: método duplicado '" + membro->nome +
                        "' no contrato '" + no->nome + "'");
            }
        }
        if (no->tipo == NO_CLASSE) {
            std::set<std::string> metodos;
            for (const auto& membro : no->filhos) {
                if (!membro) continue;
                if (membro->tipo == NO_FUNCAO || membro->tipo == NO_TAREFA) {
                    if (!metodos.insert(membro->nome).second) {
                        erros.push_back("Erro semântico [Linha " + std::to_string(membro->linha) +
                            ", Coluna " + std::to_string(membro->coluna) +
                            "]: método duplicado '" + membro->nome +
                            "' na classe '" + no->nome + "'");
                    }
                }
            }
        }
        for (const auto& filho : no->filhos)
            if (filho) validarDeclaracoesRec(filho.get());
        for (const auto& item : no->propriedades)
            if (item.second) validarDeclaracoesRec(item.second.get());
    }

    void validarChamada(const NoAST* chamada, const std::string& nome,
                        size_t quantidade, const std::set<std::string>& bloqueados,
                        const std::vector<const NoAST*>& argumentos,
                        const std::map<std::string, std::string>& tipos) {
        if (nome.empty()) return;

        auto assinatura = assinaturas.find(nome);
        if (bloqueados.count(nome) && assinatura == assinaturas.end() &&
            classesConhecidas.find(nome) == classesConhecidas.end()) return;
        if (assinatura != assinaturas.end() && assinatura->second.aridade != quantidade) {
            erros.push_back("Erro semântico [Linha " + std::to_string(chamada->linha) +
                ", Coluna " + std::to_string(chamada->coluna) +
                "]: função/tarefa '" + nome + "' espera " +
                std::to_string(assinatura->second.aridade) + " argumento(s), mas recebeu " +
                std::to_string(quantidade));
            return;
        }
        if (assinatura != assinaturas.end())
            validarArgumentosContratadosBR(chamada, nome, assinatura->second, argumentos, tipos);

        auto classe = classesConhecidas.find(nome);
        if (classe != classesConhecidas.end()) {
            if (classe->second.ehContrato) {
                erros.push_back("Erro semântico [Linha " + std::to_string(chamada->linha) +
                    ", Coluna " + std::to_string(chamada->coluna) +
                    "]: contrato '" + nome + "' é uma interface de compilação e não pode ser instanciado");
                return;
            }
            auto construtor = classe->second.metodos.find("construtor");
            if (construtor != classe->second.metodos.end() &&
                construtor->second != quantidade) {
                erros.push_back("Erro semântico [Linha " + std::to_string(chamada->linha) +
                    ", Coluna " + std::to_string(chamada->coluna) +
                    "]: construtor de '" + nome + "' espera " +
                    std::to_string(construtor->second) + " argumento(s), mas recebeu " +
                    std::to_string(quantidade));
            } else {
                auto contrato = classe->second.contratosMetodos.find("construtor");
                if (contrato != classe->second.contratosMetodos.end())
                    validarArgumentosContratadosBR(chamada, nome, contrato->second, argumentos, tipos);
            }
            return;
        }

        if (!simbolosConhecidos.count(nome)) {
            erros.push_back("Erro semântico [Linha " + std::to_string(chamada->linha) +
                ", Coluna " + std::to_string(chamada->coluna) +
                "]: chamada não resolvida: '" + nome +
                "' não foi declarado, importado ou registrado como função nativa");
        }
    }

    void validarImplementacoesContratosBR(const NoAST* programa) {
        if (!programa) return;
        for (const auto& declaracao : programa->filhos) {
            if (!declaracao || declaracao->tipo != NO_CLASSE) continue;
            std::set<std::string> contratosVistos;
            for (const auto& nomeContrato : dividirTipoCompostoBR(declaracao->operador, ',')) {
                if (nomeContrato.empty()) continue;
                if (!contratosVistos.insert(nomeContrato).second) {
                    erros.push_back("Erro semântico [Linha " + std::to_string(declaracao->linha) +
                        ", Coluna " + std::to_string(declaracao->coluna) +
                        "]: contrato '" + nomeContrato + "' repetido na classe '" + declaracao->nome + "'");
                    continue;
                }
                auto contrato = classesConhecidas.find(nomeContrato);
                if (contrato == classesConhecidas.end() || !contrato->second.ehContrato) {
                    erros.push_back("Erro semântico [Linha " + std::to_string(declaracao->linha) +
                        ", Coluna " + std::to_string(declaracao->coluna) +
                        "]: contrato '" + nomeContrato + "' não declarado ou não é um contrato");
                    continue;
                }
                for (const auto& requisito : contrato->second.contratosMetodos) {
                    const ContratoFuncaoSemanticoBR* implementacao = nullptr;
                    std::string classeAtual = declaracao->nome;
                    std::set<std::string> classesVisitadas;
                    while (!classeAtual.empty() && classesVisitadas.insert(classeAtual).second) {
                        auto classe = classesConhecidas.find(classeAtual);
                        if (classe == classesConhecidas.end() || classe->second.ehContrato) break;
                        auto metodo = classe->second.contratosMetodos.find(requisito.first);
                        if (metodo != classe->second.contratosMetodos.end()) {
                            implementacao = &metodo->second;
                            break;
                        }
                        if (classe->second.classeMae.empty()) break;
                        const auto separador = classeAtual.rfind("::");
                        classeAtual = separador == std::string::npos
                            ? classe->second.classeMae
                            : classeAtual.substr(0, separador + 2) + classe->second.classeMae;
                    }
                    if (!implementacao) {
                        erros.push_back("Erro semântico [Linha " + std::to_string(declaracao->linha) +
                            ", Coluna " + std::to_string(declaracao->coluna) +
                            "]: classe '" + declaracao->nome + "' não implementa o método obrigatório '" +
                            requisito.first + "' do contrato '" + nomeContrato + "'");
                        continue;
                    }
                    const auto& esperado = requisito.second;
                    if (implementacao->aridade != esperado.aridade) {
                        erros.push_back("Erro semântico [Linha " + std::to_string(implementacao->linha) +
                            ", Coluna " + std::to_string(implementacao->coluna) +
                            "]: método '" + requisito.first + "' da classe '" + declaracao->nome +
                            "' deve receber " + std::to_string(esperado.aridade) +
                            " argumento(s) conforme o contrato '" + nomeContrato + "'");
                        continue;
                    }
                    for (size_t i = 0; i < esperado.tiposParametros.size(); ++i) {
                        if (!esperado.tiposParametros[i].empty() &&
                            esperado.tiposParametros[i] != implementacao->tiposParametros[i]) {
                            erros.push_back("Erro semântico [Linha " + std::to_string(implementacao->linha) +
                                ", Coluna " + std::to_string(implementacao->coluna) +
                                "]: parâmetro " + std::to_string(i + 1) + " do método '" + requisito.first +
                                "' deve ter tipo '" + esperado.tiposParametros[i] +
                                "' conforme o contrato '" + nomeContrato + "'");
                        }
                    }
                    if (!esperado.tipoRetorno.empty() &&
                        esperado.tipoRetorno != implementacao->tipoRetorno) {
                        erros.push_back("Erro semântico [Linha " + std::to_string(implementacao->linha) +
                            ", Coluna " + std::to_string(implementacao->coluna) +
                            "]: retorno do método '" + requisito.first + "' deve ser '" +
                            esperado.tipoRetorno + "' conforme o contrato '" + nomeContrato + "'");
                    }
                }
            }
        }
    }

    std::string inferirRetornoFuncao(const NoAST* funcao) const {
        if (!funcao || (funcao->tipo != NO_FUNCAO && funcao->tipo != NO_TAREFA))
            return {};
        std::vector<const NoAST*> comandos;
        for (const auto& item : funcao->propriedades)
            if (item.second) comandos.push_back(item.second.get());
        if (!blocoSempreRetornaBR(comandos)) return {};

        auto tiposLocais = tiposGlobais;
        for (const auto& parametro : funcao->filhos) {
            if (!parametro || parametro->tipo != NO_IDENTIFICADOR) continue;
            tiposLocais.erase(parametro->nome);
            if (!parametro->operador.empty()) tiposLocais[parametro->nome] = parametro->operador;
        }
        std::set<std::string> ambiguos;
        // Apenas escritas sequenciais e simples entram na inferência. Escritas
        // em ramos/laços não estabelecem um tipo garantido para todos os retornos.
        for (const auto& comando : comandos) {
            if (!comando || (comando->tipo != NO_DECLARACAO && comando->tipo != NO_CONSTANTE &&
                             comando->tipo != NO_ATRIBUICAO) || comando->nome.empty() ||
                comando->nome == "__propriedade__" || comando->nome == "__indice__" ||
                comando->filhos.empty()) continue;
            if (ambiguos.count(comando->nome)) continue;
            const std::string recebido = inferirTipoExpressaoBR(comando->filhos[0].get(), tiposLocais);
            const std::string tipoDeclarado = comando->operador.empty()
                ? recebido : normalizarTipoNativoBR(comando->operador);
            auto existente = tiposLocais.find(comando->nome);
            if (recebido == "qualquer" && comando->operador.empty()) {
                tiposLocais.erase(comando->nome);
                ambiguos.insert(comando->nome);
            } else if (existente == tiposLocais.end()) {
                tiposLocais[comando->nome] = tipoDeclarado;
            } else if (existente->second != tipoDeclarado) {
                tiposLocais.erase(existente);
                ambiguos.insert(comando->nome);
            }
        }

        std::vector<const NoAST*> retornos;
        for (const auto& item : funcao->propriedades)
            if (item.second) coletarRetornosBR(item.second.get(), retornos);
        if (retornos.empty()) return {};

        std::string tipoComum;
        for (const NoAST* retorno : retornos) {
            if (!retorno || retorno->filhos.size() != 1) return {};
            const std::string tipo = inferirTipoExpressaoBR(retorno->filhos[0].get(), tiposLocais);
            if (tipo.empty() || tipo == "qualquer") return {};
            tipoComum = unirTiposBR(tipoComum, tipo);
        }
        return tipoComum;
    }

public:
    std::vector<std::string> analisar(
        const NoAST* programa,
        const std::map<std::string, size_t>& assinaturasImportadas = {},
        const std::map<std::string, MetadadosModuloSemanticosBR>& modulosImportados = {},
        const std::map<std::string, MetadadosClasseSemanticosBR>& classesImportadas = {},
        const std::map<std::string, std::string>& retornosImportados = {},
        const std::map<std::string, ContratoFuncaoSemanticoBR>& contratosImportados = {}) {
        assinaturas.clear();
        simbolosConhecidos.clear();
        modulosPorAlias = modulosImportados;
        classesConhecidas = classesImportadas;
        tiposGlobais.clear();
        tiposDeclarados.clear();
        retornosFuncoes = retornosImportados;
        retornosDeclarados.clear();
        retornoDeclaradoAtual.clear();
        funcaoRetornoAtual.clear();
        erros.clear();
        if (!programa || programa->tipo != NO_PROGRAMA) {
            erros.push_back("Erro semântico: programa AST inválido");
            return erros;
        }

        for (const auto& item : assinaturasImportadas) {
            ContratoFuncaoSemanticoBR contrato;
            contrato.aridade = item.second;
            assinaturas[item.first] = contrato;
        }
        for (const auto& item : contratosImportados) assinaturas[item.first] = item.second;

        // Expõe os tipos de classe dos módulos sob chaves qualificadas por alias.
        for (const auto& modulo : modulosPorAlias) {
            for (const auto& classe : modulo.second.classes) {
                const std::string chave = modulo.first + "::" + classe.first;
                auto metadados = classe.second;
                if (!metadados.classeMae.empty())
                    metadados.classeMae = modulo.first + "::" + metadados.classeMae;
                classesConhecidas[chave] = std::move(metadados);
            }
        }

        registrarNomesNativos(simbolosConhecidos);
        coletarSimbolos(programa, simbolosConhecidos);

        std::set<std::string> funcoesVistas;
        std::set<std::string> classesVistas;
        for (const auto& item : programa->filhos) {
            if (!item) continue;
            if (item->tipo == NO_FUNCAO || item->tipo == NO_TAREFA) {
                if (!funcoesVistas.insert(item->nome).second) {
                    erros.push_back("Erro semântico [Linha " + std::to_string(item->linha) +
                        ", Coluna " + std::to_string(item->coluna) +
                        "]: função/tarefa duplicada '" + item->nome + "'");
                } else {
                    const ContratoFuncaoSemanticoBR assinatura = contratoDeFuncaoBR(item.get());
                    assinaturas[item->nome] = assinatura;
                    if (!item->valTexto.empty()) retornosDeclarados[item->nome] = item->valTexto;
                }
            } else if (item->tipo == NO_CONTRATO) {
                if (!classesVistas.insert(item->nome).second) {
                    erros.push_back("Erro semântico [Linha " + std::to_string(item->linha) +
                        ", Coluna " + std::to_string(item->coluna) +
                        "]: declaração de classe/contrato duplicada '" + item->nome + "'");
                    continue;
                }
                MetadadosClasseSemanticosBR metadados;
                metadados.ehContrato = true;
                for (const auto& membro : item->filhos) {
                    if (!membro || membro->tipo != NO_FUNCAO) continue;
                    metadados.metodos[membro->nome] = membro->filhos.size();
                    metadados.contratosMetodos[membro->nome] = contratoDeFuncaoBR(membro.get());
                }
                classesConhecidas[item->nome] = std::move(metadados);
            } else if (item->tipo == NO_CLASSE) {
                if (!classesVistas.insert(item->nome).second) {
                    erros.push_back("Erro semântico [Linha " + std::to_string(item->linha) +
                        ", Coluna " + std::to_string(item->coluna) +
                        "]: declaração de classe/contrato duplicada '" + item->nome + "'");
                    continue;
                }
                MetadadosClasseSemanticosBR metadados;
                metadados.classeMae = item->valTexto;
                metadados.contratosImplementados = dividirTipoCompostoBR(item->operador, ',');
                for (const auto& membro : item->filhos) {
                    if (!membro || (membro->tipo != NO_FUNCAO && membro->tipo != NO_TAREFA))
                        continue;
                    metadados.metodos[membro->nome] = membro->filhos.size();
                    metadados.contratosMetodos[membro->nome] = contratoDeFuncaoBR(membro.get());
                    if (membro->nome == "construtor") {
                        std::map<std::string, std::string> tiposParametros;
                        for (const auto& parametro : membro->filhos)
                            if (parametro && parametro->tipo == NO_IDENTIFICADOR && !parametro->operador.empty())
                                tiposParametros[parametro->nome] = parametro->operador;
                        std::set<std::string> ambiguas;
                        for (const auto& instrucao : membro->propriedades)
                            if (instrucao.second) coletarPropriedadesConstrutorBR(
                                instrucao.second.get(), tiposParametros, metadados.propriedades, ambiguas);
                    }
                }
                classesConhecidas[item->nome] = std::move(metadados);
            }
        }

        validarImplementacoesContratosBR(programa);

        // Resolve retornos de fábricas locais em passes sucessivos, permitindo
        // que uma função retorne outra fábrica declarada adiante no arquivo.
        size_t quantidadeFuncoes = 0;
        for (const auto& item : programa->filhos)
            if (item && (item->tipo == NO_FUNCAO || item->tipo == NO_TAREFA))
                ++quantidadeFuncoes;
        for (size_t passo = 0; passo <= quantidadeFuncoes; ++passo) {
            bool alterou = false;
            for (const auto& item : programa->filhos) {
                if (!item || (item->tipo != NO_FUNCAO && item->tipo != NO_TAREFA)) continue;
                auto assinatura = assinaturas.find(item->nome);
                if (assinatura == assinaturas.end() || !assinatura->second.tipoRetorno.empty()) continue;
                const std::string retorno = inferirRetornoFuncao(item.get());
                if (!retorno.empty()) {
                    assinatura->second.tipoRetorno = retorno;
                    if (classesConhecidas.count(retorno)) retornosFuncoes[item->nome] = retorno;
                    alterou = true;
                }
            }
            if (!alterou) break;
        }

        // Primeira passagem calcula apenas o estado global final, para que
        // funções chamadas depois da inicialização reconheçam globais tipadas.
        for (const auto& item : programa->filhos) {
            if (!item || item->tipo == NO_FUNCAO || item->tipo == NO_TAREFA ||
                item->tipo == NO_CLASSE || item->tipo == NO_CONTRATO) continue;
            calcularTiposFluxoNo(item.get(), tiposGlobais);
        }

        validarDeclaracoesRec(programa);
        std::set<std::string> globaisDinamicos;
        for (const auto& item : programa->filhos) {
            if (!item || item->tipo == NO_FUNCAO || item->tipo == NO_TAREFA ||
                item->tipo == NO_CLASSE || item->tipo == NO_CONTRATO) continue;
            if (ehDeclaracaoDeValor(item.get()) || item->tipo == NO_IMPORTAR)
                coletarEscritas(item.get(), globaisDinamicos);
            else {
                for (const auto& filho : item->filhos)
                    if (filho) coletarEscritas(filho.get(), globaisDinamicos);
            }
        }

        // Segunda passagem valida cada chamada com o estado de tipos vigente
        // naquele ponto do fluxo, mesclando condicionais e laços conservadoramente.
        std::map<std::string, std::string> tiposEmExecucao;
        for (const auto& item : programa->filhos)
            if (item) analisarNo(item.get(), globaisDinamicos, tiposEmExecucao);
        return erros;
    }
};

void AnalisadorSemanticoBR::analisarNo(
    const NoAST* no, const std::set<std::string>& bloqueados,
    std::map<std::string, std::string>& tipos, const std::string& classeAtual) {
    if (!no) return;
    if (no->tipo == NO_BLOCO) {
        analisarBlocoFluxo(no, bloqueados, tipos, classeAtual);
        return;
    }

    if (no->tipo == NO_DECLARACAO || no->tipo == NO_CONSTANTE) {
        if (!no->operador.empty() && !no->filhos.empty()) {
            const std::string recebido = inferirTipoExpressaoBR(no->filhos[0].get(), tipos);
            if (tipoAnotadoValidoBR(no->operador) &&
                !expressaoCompativelTipoBR(no->operador, recebido, no->filhos[0].get(), tipos))
                erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                    ", Coluna " + std::to_string(no->coluna) + "]: variável '" + no->nome +
                    "' declara tipo '" + no->operador + "', mas recebe '" + recebido + "'");
            tiposDeclarados[no->nome] = no->operador;
        } else {
            tiposDeclarados.erase(no->nome);
        }
    } else if (no->tipo == NO_ATRIBUICAO && !no->nome.empty() &&
               no->nome != "__propriedade__" && no->nome != "__indice__" &&
               !no->filhos.empty()) {
        auto declarado = tiposDeclarados.find(no->nome);
        if (declarado != tiposDeclarados.end()) {
            const std::string recebido = inferirTipoExpressaoBR(no->filhos[0].get(), tipos);
            if (!expressaoCompativelTipoBR(declarado->second, recebido, no->filhos[0].get(), tipos))
                erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                    ", Coluna " + std::to_string(no->coluna) + "]: atribuição à variável '" +
                    no->nome + "' espera '" + declarado->second + "', mas recebeu '" + recebido + "'");
        }
    }

    if (no->tipo == NO_DEVOLVA && !retornoDeclaradoAtual.empty()) {
        const NoAST* valorRetornado = no->filhos.empty() ? nullptr : no->filhos[0].get();
        const std::string tipoRecebido = inferirTipoExpressaoBR(valorRetornado, tipos);
        if (!expressaoCompativelTipoBR(retornoDeclaradoAtual, tipoRecebido, valorRetornado, tipos))
            erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                ", Coluna " + std::to_string(no->coluna) + "]: retorno de '" +
                funcaoRetornoAtual + "' espera '" + retornoDeclaradoAtual +
                "', mas recebeu '" + tipoRecebido + "'");
    }

    if (no->tipo == NO_FUNCAO || no->tipo == NO_TAREFA) {
        std::set<std::string> locais = bloqueados;
        std::set<std::string> sombrasLocais;
        for (const auto& parametro : no->filhos) {
            if (!parametro || parametro->tipo != NO_IDENTIFICADOR) continue;
            locais.insert(parametro->nome);
            sombrasLocais.insert(parametro->nome);
        }
        for (const auto& item : no->propriedades) {
            if (!item.second) continue;
            coletarEscritas(item.second.get(), locais);
            coletarEscritas(item.second.get(), sombrasLocais);
        }

        // Corpos de função partem dos tipos globais estáveis; variáveis locais
        // começam sem tipo e são inferidas na ordem real das instruções.
        auto tiposLocais = tiposGlobais;
        auto tiposDeclaradosAnteriores = tiposDeclarados;
        for (const auto& nome : sombrasLocais) {
            tiposLocais.erase(nome);
            tiposDeclarados.erase(nome);
        }
        for (const auto& parametro : no->filhos)
            if (parametro && parametro->tipo == NO_IDENTIFICADOR && !parametro->operador.empty()) {
                tiposLocais[parametro->nome] = parametro->operador;
                tiposDeclarados[parametro->nome] = parametro->operador;
            }
        if (!classeAtual.empty()) tiposLocais["isto"] = classeAtual;

        std::vector<const NoAST*> comandosFuncao;
        for (const auto& item : no->propriedades) if (item.second) comandosFuncao.push_back(item.second.get());
        if (!no->valTexto.empty() && !blocoSempreRetornaBR(comandosFuncao))
            erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                ", Coluna " + std::to_string(no->coluna) + "]: função/tarefa '" +
                no->nome + "' declara retorno '" + no->valTexto +
                "', mas nem todos os caminhos retornam um valor");

        const std::string retornoAnterior = retornoDeclaradoAtual;
        const std::string funcaoAnterior = funcaoRetornoAtual;
        retornoDeclaradoAtual = no->valTexto;
        funcaoRetornoAtual = no->nome;

        auto assinaturasAnteriores = assinaturas;
        auto modulosAnteriores = modulosPorAlias;
        auto classesAnteriores = classesConhecidas;
        auto retornosAnteriores = retornosFuncoes;
        auto retornosDeclaradosAnteriores = retornosDeclarados;
        for (const auto& nome : sombrasLocais) {
            assinaturas.erase(nome);
            modulosPorAlias.erase(nome);
            classesConhecidas.erase(nome);
            retornosFuncoes.erase(nome);
            retornosDeclarados.erase(nome);
        }
        for (const auto& item : no->propriedades)
            if (item.second) analisarNo(item.second.get(), locais, tiposLocais, classeAtual);
        assinaturas.swap(assinaturasAnteriores);
        modulosPorAlias.swap(modulosAnteriores);
        classesConhecidas.swap(classesAnteriores);
        retornosFuncoes.swap(retornosAnteriores);
        retornosDeclarados.swap(retornosDeclaradosAnteriores);
        tiposDeclarados.swap(tiposDeclaradosAnteriores);
        retornoDeclaradoAtual = retornoAnterior;
        funcaoRetornoAtual = funcaoAnterior;
        return;
    }

    if (no->tipo == NO_CONTRATO) return;

    if (no->tipo == NO_CLASSE) {
        for (const auto& membro : no->filhos)
            if (membro && (membro->tipo == NO_FUNCAO || membro->tipo == NO_TAREFA))
                analisarNo(membro.get(), bloqueados, tipos, no->nome);
        return;
    }

    if (no->tipo == NO_SE) {
        if (!no->filhos.empty() && no->filhos[0])
            analisarNo(no->filhos[0].get(), bloqueados, tipos, classeAtual);
        auto ramoVerdadeiro = tipos;
        auto ramoFalso = tipos;
        if (no->filhos.size() > 1)
            analisarBlocoFluxo(no->filhos[1].get(), bloqueados, ramoVerdadeiro, classeAtual);
        if (no->filhos.size() > 2 && no->filhos[2])
            analisarBlocoFluxo(no->filhos[2].get(), bloqueados, ramoFalso, classeAtual);
        tipos = mesclarTiposFluxo(ramoVerdadeiro, ramoFalso);
        return;
    }

    if (no->tipo == NO_ENQUANTO || no->tipo == NO_REPITA) {
        if (!no->filhos.empty() && no->filhos[0])
            analisarNo(no->filhos[0].get(), bloqueados, tipos, classeAtual);
        auto corpo = tipos;
        if (no->filhos.size() > 1)
            analisarBlocoFluxo(no->filhos[1].get(), bloqueados, corpo, classeAtual);
        tipos = mesclarTiposFluxo(tipos, corpo);
        return;
    }

    if (no->tipo == NO_PARA_CADA) {
        if (!no->filhos.empty() && no->filhos[0])
            analisarNo(no->filhos[0].get(), bloqueados, tipos, classeAtual);
        auto corpo = tipos;
        corpo.erase(no->nome);
        auto bloqueadosCorpo = bloqueados;
        if (!no->nome.empty()) bloqueadosCorpo.insert(no->nome);
        if (no->filhos.size() > 1)
            analisarBlocoFluxo(no->filhos[1].get(), bloqueadosCorpo, corpo, classeAtual);
        tipos = mesclarTiposFluxo(tipos, corpo);
        return;
    }

    if (no->tipo == NO_CONTE) {
        for (size_t i = 0; i < std::min<size_t>(2, no->filhos.size()); ++i)
            if (no->filhos[i]) analisarNo(no->filhos[i].get(), bloqueados, tipos, classeAtual);
        auto corpo = tipos;
        corpo.erase(no->nome);
        auto bloqueadosCorpo = bloqueados;
        if (!no->nome.empty()) bloqueadosCorpo.insert(no->nome);
        if (no->filhos.size() > 2)
            analisarBlocoFluxo(no->filhos[2].get(), bloqueadosCorpo, corpo, classeAtual);
        tipos = mesclarTiposFluxo(tipos, corpo);
        return;
    }

    if (no->tipo == NO_CONTEXT_MANAGER) {
        if (!no->filhos.empty() && no->filhos[0])
            analisarNo(no->filhos[0].get(), bloqueados, tipos, classeAtual);
        auto corpo = tipos;
        corpo.erase(no->nome);
        auto bloqueadosCorpo = bloqueados;
        if (!no->nome.empty()) bloqueadosCorpo.insert(no->nome);
        if (no->filhos.size() > 1)
            analisarBlocoFluxo(no->filhos[1].get(), bloqueadosCorpo, corpo, classeAtual);
        tipos = mesclarTiposFluxo(tipos, corpo);
        return;
    }

    if (no->tipo == NO_TENTE_CAPTURE) {
        auto tentativa = tipos;
        auto captura = tipos;
        if (!no->filhos.empty())
            analisarBlocoFluxo(no->filhos[0].get(), bloqueados, tentativa, classeAtual);
        captura.erase(no->nome);
        auto bloqueadosCaptura = bloqueados;
        if (!no->nome.empty()) bloqueadosCaptura.insert(no->nome);
        if (no->filhos.size() > 1)
            analisarBlocoFluxo(no->filhos[1].get(), bloqueadosCaptura, captura, classeAtual);
        tipos = mesclarTiposFluxo(tentativa, captura);
        return;
    }

    if (no->tipo == NO_ESCOLHA_CASO) {
        if (!no->filhos.empty() && no->filhos[0])
            analisarNo(no->filhos[0].get(), bloqueados, tipos, classeAtual);
        std::set<std::string> escritos;
        coletarEscritas(no, escritos);
        for (const auto& nome : escritos) tipos.erase(nome);
        for (size_t i = 1; i < no->filhos.size(); ++i) {
            if (!no->filhos[i]) continue;
            auto ramo = tipos;
            analisarNo(no->filhos[i].get(), bloqueados, ramo, classeAtual);
        }
        return;
    }

    if (no->tipo == NO_CHAMADA_FUNCAO) {
        if (no->nome == "__parenteses__") {
            if (!no->filhos.empty() && no->filhos[0]) {
                const NoAST* chamado = no->filhos[0].get();
                if (chamado->tipo == NO_IDENTIFICADOR) {
                    std::vector<const NoAST*> argumentos;
                    for (size_t i = 1; i < no->filhos.size(); ++i) argumentos.push_back(no->filhos[i].get());
                    validarChamada(no, chamado->nome, argumentos.size(), bloqueados, argumentos, tipos);
                } else if (chamado->tipo == NO_ACESSO_PROPRIEDADE) {
                    std::vector<const NoAST*> argumentos;
                    for (size_t i = 1; i < no->filhos.size(); ++i) argumentos.push_back(no->filhos[i].get());
                    validarChamadaDePropriedade(no, chamado, argumentos, bloqueados, tipos);
                    if (!chamado->filhos.empty() && chamado->filhos[0]) {
                        const std::string receptor = normalizarTipoNativoBR(
                            inferirTipoExpressaoBR(chamado->filhos[0].get(), tipos));
                        const std::string metodo = chamado->valTexto;
                        if (receptor.rfind("mapa<", 0) == 0 && receptor.back() == '>') {
                            const auto tiposMapa = dividirTipoCompostoBR(receptor.substr(5, receptor.size() - 6), ',');
                            if (tiposMapa.size() == 2) {
                                const std::string tipoChave = tiposMapa[0], tipoValor = tiposMapa[1];
                                if ((metodo == "obter" || metodo == "remover" || metodo == "contem") &&
                                    argumentos.size() == 1) {
                                    const std::string recebido = inferirTipoExpressaoBR(argumentos[0], tipos);
                                    if (!expressaoCompativelTipoBR(tipoChave, recebido, argumentos[0], tipos))
                                        erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                                            ", Coluna " + std::to_string(no->coluna) +
                                            "]: mapa espera chave '" + tipoChave + "', mas recebeu '" + recebido + "'");
                                }
                                if (metodo == "definir" && argumentos.size() == 2) {
                                    const std::string recebidoChave = inferirTipoExpressaoBR(argumentos[0], tipos);
                                    const std::string recebidoValor = inferirTipoExpressaoBR(argumentos[1], tipos);
                                    if (!expressaoCompativelTipoBR(tipoChave, recebidoChave, argumentos[0], tipos))
                                        erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                                            ", Coluna " + std::to_string(no->coluna) + "]: chave do mapa espera '" +
                                            tipoChave + "', mas recebeu '" + recebidoChave + "'");
                                    if (!expressaoCompativelTipoBR(tipoValor, recebidoValor, argumentos[1], tipos))
                                        erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                                            ", Coluna " + std::to_string(no->coluna) + "]: valor do mapa espera '" +
                                            tipoValor + "', mas recebeu '" + recebidoValor + "'");
                                }
                            }
                        }
                        if (receptor.rfind("tupla<", 0) == 0 &&
                            (metodo == "adicionar" || metodo == "adicione" ||
                             metodo == "definir" || metodo == "inserir" ||
                             metodo == "remover" || metodo == "limpar"))
                            erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                                ", Coluna " + std::to_string(no->coluna) +
                                "]: tuplas são imutáveis; método '" + metodo + "' não é permitido");
                        if (receptor.rfind("conjunto<", 0) == 0) {
                            const std::string elemento = receptor.substr(9, receptor.size() - 10);
                            const bool metodoUnario = metodo == "adicionar" || metodo == "adicione" ||
                                metodo == "remover" || metodo == "contem";
                            if (metodoUnario && argumentos.size() == 1) {
                                const std::string recebido = inferirTipoExpressaoBR(argumentos[0], tipos);
                                if (!expressaoCompativelTipoBR(elemento, recebido, argumentos[0], tipos))
                                    erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                                        ", Coluna " + std::to_string(no->coluna) +
                                        "]: conjunto<" + elemento + "> não aceita elemento do tipo '" + recebido + "'");
                            }
                            if ((metodo == "uniao" || metodo == "intersecao" || metodo == "diferenca") &&
                                argumentos.size() == 1) {
                                const std::string recebido = normalizarTipoNativoBR(
                                    inferirTipoExpressaoBR(argumentos[0], tipos));
                                if (recebido.rfind("conjunto<", 0) != 0 ||
                                    recebido.substr(9, recebido.size() - 10) != elemento)
                                    erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                                        ", Coluna " + std::to_string(no->coluna) +
                                        "]: operação entre conjuntos exige conjunto<" + elemento +
                                        ">, mas recebeu '" + recebido + "'");
                            }
                        }
                    }
                }
            }
        } else {
            std::vector<const NoAST*> argumentos;
            for (const auto& argumento : no->filhos) argumentos.push_back(argumento.get());
            validarChamada(no, no->nome, argumentos.size(), bloqueados, argumentos, tipos);
        }
    } else if (no->tipo == NO_CHAMADA_METODO) {
        if (no->filhos.size() > 1 && no->filhos[0]) {
            std::vector<const NoAST*> argumentos;
            for (size_t i = 1; i < no->filhos.size(); ++i) argumentos.push_back(no->filhos[i].get());
            validarChamadaDeMetodo(no, no->filhos[0].get(), no->nome,
                argumentos, bloqueados, tipos);

            const std::string receptorOriginal = inferirTipoExpressaoBR(no->filhos[0].get(), tipos);
            const std::string receptor = normalizarTipoNativoBR(receptorOriginal);
            if (receptor.rfind("mapa<", 0) == 0 && receptor.back() == '>') {
                const auto tiposMapa = dividirTipoCompostoBR(receptor.substr(5, receptor.size() - 6), ',');
                if (tiposMapa.size() == 2) {
                    const std::string tipoChave = tiposMapa[0], tipoValor = tiposMapa[1];
                    if ((no->nome == "obter" || no->nome == "remover" || no->nome == "contem") &&
                        argumentos.size() == 1) {
                        const std::string recebido = inferirTipoExpressaoBR(argumentos[0], tipos);
                        if (!expressaoCompativelTipoBR(tipoChave, recebido, argumentos[0], tipos))
                            erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                                ", Coluna " + std::to_string(no->coluna) +
                                "]: mapa espera chave '" + tipoChave + "', mas recebeu '" + recebido + "'");
                    }
                    if (no->nome == "definir" && argumentos.size() == 2) {
                        const std::string recebidoChave = inferirTipoExpressaoBR(argumentos[0], tipos);
                        const std::string recebidoValor = inferirTipoExpressaoBR(argumentos[1], tipos);
                        if (!expressaoCompativelTipoBR(tipoChave, recebidoChave, argumentos[0], tipos))
                            erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                                ", Coluna " + std::to_string(no->coluna) + "]: chave do mapa espera '" +
                                tipoChave + "', mas recebeu '" + recebidoChave + "'");
                        if (!expressaoCompativelTipoBR(tipoValor, recebidoValor, argumentos[1], tipos))
                            erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                                ", Coluna " + std::to_string(no->coluna) + "]: valor do mapa espera '" +
                                tipoValor + "', mas recebeu '" + recebidoValor + "'");
                    }
                }
            }
            if (receptor.rfind("tupla<", 0) == 0 &&
                (no->nome == "adicionar" || no->nome == "adicione" ||
                 no->nome == "definir" || no->nome == "inserir" ||
                 no->nome == "remover" || no->nome == "limpar")) {
                erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                    ", Coluna " + std::to_string(no->coluna) +
                    "]: tuplas são imutáveis; método '" + no->nome + "' não é permitido");
            }
            if (receptor.rfind("conjunto<", 0) == 0) {
                const std::string elemento = receptor.substr(9, receptor.size() - 10);
                const bool metodoUnario = no->nome == "adicionar" || no->nome == "adicione" ||
                    no->nome == "remover" || no->nome == "contem";
                if (metodoUnario && argumentos.size() == 1) {
                    const std::string recebido = inferirTipoExpressaoBR(argumentos[0], tipos);
                    if (!expressaoCompativelTipoBR(elemento, recebido, argumentos[0], tipos))
                        erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                            ", Coluna " + std::to_string(no->coluna) + "]: conjunto<" +
                            elemento + "> não aceita elemento do tipo '" + recebido + "'");
                }
                const bool operacaoEntreConjuntos = no->nome == "uniao" ||
                    no->nome == "intersecao" || no->nome == "diferenca";
                if (operacaoEntreConjuntos && argumentos.size() == 1) {
                    const std::string recebido = normalizarTipoNativoBR(
                        inferirTipoExpressaoBR(argumentos[0], tipos));
                    if (recebido.rfind("conjunto<", 0) != 0 ||
                        recebido.substr(9, recebido.size() - 10) != elemento)
                        erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                            ", Coluna " + std::to_string(no->coluna) +
                            "]: operação entre conjuntos exige conjunto<" + elemento +
                            ">, mas recebeu '" + recebido + "'");
                }
            }
        }
    } else if (no->tipo == NO_ACESSO_PROPRIEDADE) {
        validarAcessoPropriedade(no, bloqueados, tipos);
    } else if (no->tipo == NO_ATRIBUICAO && no->nome == "__indice__" && no->filhos.size() >= 2) {
        const NoAST* alvo = no->filhos[0].get();
        if (alvo && alvo->tipo == NO_ACESSO_INDICE && !alvo->filhos.empty()) {
            const std::string tipoReceptor = normalizarTipoNativoBR(
                inferirTipoExpressaoBR(alvo->filhos[0].get(), tipos));
            if (tipoReceptor.rfind("tupla<", 0) == 0)
                erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                    ", Coluna " + std::to_string(no->coluna) +
                    "]: tuplas são imutáveis; atribuição por índice não é permitida");
            if (tipoReceptor.rfind("mapa<", 0) == 0 && tipoReceptor.back() == '>' &&
                alvo->filhos.size() == 2 && no->filhos.size() >= 2) {
                const auto partes = dividirTipoCompostoBR(tipoReceptor.substr(5, tipoReceptor.size() - 6), ',');
                if (partes.size() == 2) {
                    const std::string chaveRecebida = inferirTipoExpressaoBR(alvo->filhos[1].get(), tipos);
                    const std::string valorRecebido = inferirTipoExpressaoBR(no->filhos[1].get(), tipos);
                    if (!expressaoCompativelTipoBR(partes[0], chaveRecebida, alvo->filhos[1].get(), tipos))
                        erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                            ", Coluna " + std::to_string(no->coluna) +
                            "]: chave do mapa espera '" + partes[0] + "', mas recebeu '" + chaveRecebida + "'");
                    if (!expressaoCompativelTipoBR(partes[1], valorRecebido, no->filhos[1].get(), tipos))
                        erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                            ", Coluna " + std::to_string(no->coluna) +
                            "]: valor do mapa espera '" + partes[1] + "', mas recebeu '" + valorRecebido + "'");
                }
            }
        }
    } else if (no->tipo == NO_ATRIBUICAO && no->nome == "__propriedade__" && no->filhos.size() >= 2) {
        const NoAST* alvo = no->filhos[0].get();
        if (alvo && alvo->tipo == NO_ACESSO_PROPRIEDADE && !alvo->filhos.empty() && alvo->filhos[0]) {
            const std::string tipoReceptor = inferirTipoExpressaoBR(alvo->filhos[0].get(), tipos);
            const std::string esperado = inferirPropriedadeClasseBR(tipoReceptor, alvo->valTexto);
            if (esperado != "qualquer") {
                const std::string recebido = inferirTipoExpressaoBR(no->filhos[1].get(), tipos);
                if (!tipoCompativelComContratosBR(esperado, recebido))
                    erros.push_back("Erro semântico [Linha " + std::to_string(no->linha) +
                        ", Coluna " + std::to_string(no->coluna) + "]: propriedade '" +
                        alvo->valTexto + "' espera '" + esperado + "', mas recebeu '" + recebido + "'");
            }
        }
    }

    for (const auto& filho : no->filhos)
        if (filho) analisarNo(filho.get(), bloqueados, tipos, classeAtual);
    for (const auto& item : no->propriedades)
        if (item.second) analisarNo(item.second.get(), bloqueados, tipos, classeAtual);

    atualizarTipoAposEscrita(no, tipos);
}

static std::vector<std::string> verificarSemanticaBR(
    const NoAST* programa,
    const std::map<std::string, size_t>& assinaturasImportadas = {},
    const std::map<std::string, MetadadosModuloSemanticosBR>& modulosImportados = {},
    const std::map<std::string, MetadadosClasseSemanticosBR>& classesImportadas = {},
    const std::map<std::string, std::string>& retornosImportados = {},
    const std::map<std::string, ContratoFuncaoSemanticoBR>& contratosImportados = {}) {
    AnalisadorSemanticoBR analisador;
    return analisador.analisar(programa, assinaturasImportadas,
        modulosImportados, classesImportadas, retornosImportados, contratosImportados);
}

// ===================== LEXER =====================
class LexerBR {
private:
    std::string codigo;
    size_t pos;
    int linha, coluna;
    std::vector<int> niveis;
    bool inicioLinha;
    
    std::map<std::string, std::string> palavrasReservadas = {
        {"funcao", "funcao"}, {"função", "funcao"},
        {"recebendo", "recebendo"}, {"devolva", "devolva"}, {"retorna", "retorna"}, {"fim", "fim"},
        {"se", "se"}, {"então", "entao"}, {"entao", "entao"},
        {"senão", "senao"}, {"senao", "senao"},
        {"enquanto", "enquanto"}, {"para", "para"}, {"cada", "cada"},
        {"interrompa", "interrompa"}, {"prossiga", "prossiga"},
        {"em", "em"}, {"repita", "repita"}, {"vezes", "vezes"},
        {"conte", "conte"}, {"de", "de"}, {"até", "ate"}, {"ate", "ate"},
        {"como", "como"}, {"maior", "maior"}, {"menor", "menor"}, {"que", "que"},
        {"escolha", "escolha"}, {"caso", "caso"},
        {"padrao", "padrao"}, {"padrão", "padrao"},
        {"tente", "tente"}, {"capture", "capture"}, {"lance", "lance"},
        {"execute", "execute"}, {"paralelo", "paralelo"},
        {"tarefa", "tarefa"}, {"aguarde", "aguarde"},
        {"objetivo", "objetivo"}, {"ia", "ia"},
        {"crie", "crie"}, {"especialidade", "especialidade"},
        {"importar", "importar"}, {"importe", "importe"},
        {"classe", "classe"}, {"contrato", "contrato"}, {"implementa", "implementa"},
        {"constante", "constante"}, {"é", "é"}, {"e", "e"}, {"ou", "ou"},
        {"contém", "contém"},
        {"lista", "lista"}, {"registro", "registro"},


        {"verdadeiro", "verdadeiro"}, {"falso", "falso"}, {"nulo", "nulo"},
        {"explicacao", "explicacao"}, {"explicação", "explicacao"},
        {"teste", "teste"}, {"espere", "espere"}, {"igual", "igual"},
        {"a", "a"}, {"mostre", "mostre"}, {"salve", "salve"},
        {"remova", "remova"}, {"busque", "busque"}, {"acesse", "acesse"},
        {"site", "site"}, {"rota", "rota"}, {"porta", "porta"},
        {"janela", "janela"}, {"campo", "campo"}, {"botao", "botao"},
        {"botão", "botao"}, {"quando", "quando"}, {"clicar", "clicar"},
        {"titulo", "titulo"}, {"título", "titulo"},
        {"largura", "largura"}, {"altura", "altura"}, {"abra", "abra"},
        {"isto", "isto"}, {"onde", "onde"}, {"metodo", "metodo"},
        {"método", "metodo"}, {"herda", "herda"}, {"falhou", "falhou"},
        {"nao", "nao"}, {"não", "nao"}, {"pergunte", "pergunte"},
        {"yield", "yield"}, {"contexto", "contexto"}, {"como", "como"}
    };
    
    char charAtual() const { return pos < codigo.size() ? codigo[pos] : '\0'; }
    
    char avancar() {
        char c = charAtual();
        if (c == '\n') { linha++; coluna = 1; } else { coluna++; }
        pos++;
        return c;
    }
    
    std::string lerIdentificador() {
        std::string r;
        while (pos < codigo.size()) {
            unsigned char c = (unsigned char)codigo[pos];
            if (std::isalnum(c) || c == '_' || c >= 0x80)
                r += avancar();
            else
                break;
        }
        return r;
    }
    
    std::string lerNumero() {
        std::string r;
        if (pos + 1 < codigo.size() && codigo[pos] == '0' &&
            (codigo[pos + 1] == 'x' || codigo[pos + 1] == 'X' ||
             codigo[pos + 1] == 'b' || codigo[pos + 1] == 'B')) {
            const char base = codigo[pos + 1];
            r += avancar(); r += avancar();
            const size_t inicioDigitos = pos;
            while (pos < codigo.size()) {
                const unsigned char ch = static_cast<unsigned char>(codigo[pos]);
                const bool valido = (base == 'x' || base == 'X')
                    ? std::isxdigit(ch) != 0 : (ch == '0' || ch == '1');
                if (!valido) break;
                r += avancar();
            }
            if (pos == inicioDigitos)
                throw std::runtime_error("Erro léxico [Linha " + std::to_string(linha) +
                    ", Coluna " + std::to_string(coluna) + "]: literal hexadecimal/binário sem dígitos");
            return r;
        }
        while (pos < codigo.size() && std::isdigit(static_cast<unsigned char>(codigo[pos])))
            r += avancar();
        if (pos < codigo.size() && codigo[pos] == '.' && pos + 1 < codigo.size() &&
            std::isdigit(static_cast<unsigned char>(codigo[pos + 1]))) {
            r += avancar();
            while (pos < codigo.size() && std::isdigit(static_cast<unsigned char>(codigo[pos])))
                r += avancar();
        }
        if (pos < codigo.size() && (codigo[pos] == 'e' || codigo[pos] == 'E')) {
            r += avancar();
            if (pos < codigo.size() && (codigo[pos] == '+' || codigo[pos] == '-')) r += avancar();
            const size_t inicioExpoente = pos;
            while (pos < codigo.size() && std::isdigit(static_cast<unsigned char>(codigo[pos])))
                r += avancar();
            if (pos == inicioExpoente)
                throw std::runtime_error("Erro léxico [Linha " + std::to_string(linha) +
                    ", Coluna " + std::to_string(coluna) + "]: expoente numérico incompleto");
        }
        return r;
    }
    
    std::string lerTexto(char delim) {
        avancar(); std::string r;
        while (pos < codigo.size() && codigo[pos] != delim) {
            if (codigo[pos] == '\\') {
                avancar(); char esc = avancar();
                switch (esc) {
                    case 'n': r += '\n'; break; case 't': r += '\t'; break;
                    case 'r': r += '\r'; break; case '\\': r += '\\'; break;
                    case '"': r += '"'; break; case '\'': r += '\''; break;
                    default: r += '\\'; r += esc; break;
                }
            } else r += avancar();
        }
        if (pos >= codigo.size() || codigo[pos] != delim)
            throw std::runtime_error("Erro léxico [Linha " + std::to_string(linha) +
                ", Coluna " + std::to_string(coluna) + "]: string sem fechamento");
        avancar();
        return r;
    }
    
    std::string lerFString(char delim) {
        avancar(); std::string r;
        while (pos < codigo.size() && codigo[pos] != delim) {
            if (codigo[pos] == '{') {
                avancar();
                std::string expr;
                int profundidade = 1;
                while (pos < codigo.size() && profundidade > 0) {
                    if (codigo[pos] == '{') profundidade++;
                    else if (codigo[pos] == '}') profundidade--;
                    if (profundidade > 0) expr += avancar();
                    else avancar();
                }
                r += "${" + expr + "}";
            } else if (codigo[pos] == '\\') {
                avancar(); char esc = avancar();
                switch (esc) {
                    case 'n': r += '\n'; break; case 't': r += '\t'; break;
                    case 'r': r += '\r'; break; case '\\': r += '\\'; break;
                    case '"': r += '"'; break; case '\'': r += '\''; break;
                    default: r += '\\'; r += esc; break;
                }
            } else r += avancar();
        }
        if (pos >= codigo.size() || codigo[pos] != delim)
            throw std::runtime_error("Erro léxico [Linha " + std::to_string(linha) +
                ", Coluna " + std::to_string(coluna) + "]: string sem fechamento");
        avancar();
        return r;
    }

public:
    LexerBR(const std::string& src) 
        : codigo(src), pos(0), linha(1), coluna(1), inicioLinha(true) {
        niveis.push_back(0);
        if (codigo.size() >= 3 && (unsigned char)codigo[0] == 0xEF && 
            (unsigned char)codigo[1] == 0xBB && (unsigned char)codigo[2] == 0xBF)
            pos = 3;
    }
    
    std::vector<Token> tokenizar() {
        std::vector<Token> tokens;
        while (pos < codigo.size()) {
            if (codigo[pos] == '\n') {
                tokens.push_back(Token(NOVA_LINHA, "\n", linha, coluna));
                avancar(); inicioLinha = true; continue;
            }
            if (inicioLinha) {
                int esp = 0;
                bool viuEspaco = false, viuTab = false;
                while (pos < codigo.size() && (codigo[pos] == ' ' || codigo[pos] == '\t')) {
                    if (codigo[pos] == ' ') {
                        if (viuTab)
                            throw std::runtime_error("Erro de indentação [Linha " + std::to_string(linha) +
                                ", Coluna " + std::to_string(coluna) + "]: não misture tabs e espaços");
                        viuEspaco = true; ++esp;
                    } else {
                        if (viuEspaco)
                            throw std::runtime_error("Erro de indentação [Linha " + std::to_string(linha) +
                                ", Coluna " + std::to_string(coluna) + "]: não misture tabs e espaços");
                        viuTab = true; esp += 4;
                    }
                    avancar();
                }
                char c = charAtual();
                if (c != '\n' && c != '\r' && c != '\0' && c != '#') {
                    int nivel = niveis.back();
                    if (esp > nivel) {
                        niveis.push_back(esp);
                        tokens.push_back(Token(INDENTAR, "INDENTAR", linha, coluna));
                    } else if (esp < nivel) {
                        while (niveis.size() > 1 && niveis.back() > esp) {
                            niveis.pop_back();
                            tokens.push_back(Token(DESINDENTAR, "DESINDENTAR", linha, coluna));
                        }
                        if (niveis.back() != esp)
                            throw std::runtime_error("Erro de indentação [Linha " + std::to_string(linha) +
                                ", Coluna " + std::to_string(coluna) + "]: nível de indentação inconsistente");
                    }
                }
                inicioLinha = false;
            }
            if (codigo[pos] == ' ' || codigo[pos] == '\t') { avancar(); continue; }
            if (codigo[pos] == '\r') { avancar(); continue; }
            char c = codigo[pos];
            int l = linha, col = coluna;
            if (c == '#') { while (pos < codigo.size() && codigo[pos] != '\n') avancar(); continue; }
            if (c == '/' && pos + 1 < codigo.size() && codigo[pos + 1] == '/') {
                while (pos < codigo.size() && codigo[pos] != '\n') avancar();
                continue;
            }
            if (c == '/' && pos + 1 < codigo.size() && codigo[pos + 1] == '*') {
                avancar(); avancar();
                bool fechado = false;
                while (pos < codigo.size()) {
                    if (codigo[pos] == '*' && pos + 1 < codigo.size() && codigo[pos + 1] == '/') {
                        avancar(); avancar(); fechado = true; break;
                    }
                    if (codigo[pos] == '\n') {
                        tokens.push_back(Token(NOVA_LINHA, "\n", linha, coluna));
                        avancar(); inicioLinha = true;
                    } else avancar();
                }
                if (!fechado)
                    throw std::runtime_error("Erro léxico [Linha " + std::to_string(linha) +
                        ", Coluna " + std::to_string(coluna) + "]: comentário de bloco sem fechamento");
                continue;
            }
            if ((c == 'f' || c == 'F') && pos + 1 < codigo.size() &&
                (codigo[pos + 1] == '"' || codigo[pos + 1] == '\'')) {
                avancar();
                const char delimitador = codigo[pos];
                tokens.push_back(Token(FSTRING, lerFString(delimitador), l, col));
                continue;
            }
            if (c == '"' || c == '\'') {
                std::string texto = lerTexto(c);
                if (texto.find("${") != std::string::npos)
                    tokens.push_back(Token(FSTRING, texto, l, col));
                else
                    tokens.push_back(Token(TEXTO, texto, l, col));
                continue;
            }
            if (std::isdigit(c)) {
                std::string num = lerNumero();
                bool ehInteiro = num.find('.') == std::string::npos;
                tokens.push_back(Token(ehInteiro ? INTEIRO : NUMERO, num, l, col)); continue;
            }
            unsigned char uc = (unsigned char)c;
            if (std::isalpha(uc) || uc == '_' || uc >= 0x80) {
                std::string id = lerIdentificador();
                auto it = palavrasReservadas.find(id);
                if (it != palavrasReservadas.end()) tokens.push_back(Token(PALAVRA_RESERVADA, it->second, l, col));
                else tokens.push_back(Token(IDENTIFICADOR, id, l, col));
                continue;
            }
            if (c == ';') { avancar(); tokens.push_back(Token(PONTO_E_VIRGULA, ";", l, col)); continue; }
            if (c == '@') { avancar(); tokens.push_back(Token(ARROBA, "@", l, col)); continue; }
            if (c == ':') { avancar(); tokens.push_back(Token(DOIS_PONTOS, ":", l, col)); continue; }
            if (c == '.') { avancar(); tokens.push_back(Token(PONTO, ".", l, col)); continue; }
            if (c == ',') { avancar(); tokens.push_back(Token(VIRGULA, ",", l, col)); continue; }
            if (c == '(') { avancar(); tokens.push_back(Token(PAREN_ESQ, "(", l, col)); continue; }
            if (c == ')') { avancar(); tokens.push_back(Token(PAREN_DIR, ")", l, col)); continue; }
            if (c == '[') { avancar(); tokens.push_back(Token(COLCHETE_ESQ, "[", l, col)); continue; }
            if (c == ']') { avancar(); tokens.push_back(Token(COLCHETE_DIR, "]", l, col)); continue; }
            if (c == '{') { avancar(); tokens.push_back(Token(CHAVE_ESQ, "{", l, col)); continue; }
            if (c == '}') { avancar(); tokens.push_back(Token(CHAVE_DIR, "}", l, col)); continue; }
            if ((c == '=' && pos + 1 < codigo.size() && codigo[pos + 1] == '=') ||
                (c == '!' && pos + 1 < codigo.size() && codigo[pos + 1] == '=') ||
                (c == '>' && pos + 1 < codigo.size() && codigo[pos + 1] == '=') ||
                (c == '<' && pos + 1 < codigo.size() && codigo[pos + 1] == '=')) {
                std::string op; op += c; op += codigo[pos + 1];
                avancar(); avancar();
                tokens.push_back(Token(OPERADOR, op, l, col)); continue;
            }
            if (c == '+' || c == '-' || c == '*' || c == '/' || c == '=' || c == '>' || c == '<' || c == '!' || c == '?' || c == '|') {
                std::string op; op += c; avancar();
                tokens.push_back(Token(OPERADOR, op, l, col)); continue;
            }
            throw std::runtime_error("Erro léxico [Linha " + std::to_string(l) +
                ", Coluna " + std::to_string(col) + "]: caractere inválido U+" +
                std::to_string(static_cast<unsigned int>(static_cast<unsigned char>(c))));
        }
        while (niveis.size() > 1) { niveis.pop_back(); tokens.push_back(Token(DESINDENTAR, "DESINDENTAR", linha, coluna)); }
        tokens.push_back(Token(FIM_DE_ARQUIVO, "EOF", linha, coluna));
        return tokens;
    }
};

// ===================== PARSER =====================
class ParserBR {
private:
    std::vector<Token> tokens;
    size_t pos;
    std::vector<std::string> erros;
    
    Token& atual() { return pos < tokens.size() ? tokens[pos] : tokens.back(); }
    Token& avancarToken() { if (pos < tokens.size()) return tokens[pos++]; return tokens.back(); }
    bool verificar(TipoToken t) { return atual().tipo == t; }
    bool verificarPalavra(const std::string& p) { return verificar(PALAVRA_RESERVADA) && atual().valor == p; }

    bool ehNomeFlexivel() const {
        if (pos >= tokens.size()) return false;
        const Token& token = tokens[pos];
        if (token.tipo == IDENTIFICADOR) return true;
        if (token.tipo != PALAVRA_RESERVADA) return false;
        static const std::set<std::string> nomesPermitidos = {
            "a", "tarefa", "funcao", "classe", "metodo", "campo", "porta",
            "onde", "texto", "inteiro", "decimal", "booleano", "variavel"
        };
        return nomesPermitidos.count(token.valor) != 0;
    }

    Token consumirNomeFlexivel(const std::string& mensagem) {
        if (ehNomeFlexivel()) return avancarToken();
        ErroSintaxe(mensagem);
        return tokens.back();
    }
    
    Token consumir(TipoToken t, const std::string& msg) {
        if (verificar(t)) return avancarToken();
        ErroSintaxe(msg); return tokens.back();
    }
    
    Token consumirPalavra(const std::string& p, const std::string& msg) {
        if (verificarPalavra(p)) return avancarToken();
        ErroSintaxe(msg); return tokens.back();
    }
    
    void ErroSintaxe(const std::string& msg) {
        std::string valorToken = atual().valor;
        if (valorToken == "\\n") valorToken = "NOVA_LINHA";
        std::string erro = "Erro Sintático [Linha " + std::to_string(atual().linha) +
                          ", Coluna " + std::to_string(atual().coluna) + "]: " + msg +
                          " (token '" + valorToken + "', tipo " +
                          std::to_string(static_cast<int>(atual().tipo)) + ")";
        erros.push_back(erro);
        throw std::runtime_error(erro);
    }
    
    void pularNovasLinhas() { while (verificar(NOVA_LINHA)) avancarToken(); }
    
    bool fimInstrucao() {
        return verificar(NOVA_LINHA) || verificar(INDENTAR) || 
               verificar(DESINDENTAR) || verificar(FIM_DE_ARQUIVO) || verificarPalavra("fim");
    }
    
    std::unique_ptr<NoAST> criarNo(TipoNo t) { return std::make_unique<NoAST>(t, atual().linha, atual().coluna); }
    
    std::unique_ptr<NoAST> expressao();
    std::unique_ptr<NoAST> expressaoOu();
    std::unique_ptr<NoAST> expressaoLogica();
    std::unique_ptr<NoAST> expressaoComparacao();
    std::unique_ptr<NoAST> expressaoSoma();
    std::unique_ptr<NoAST> expressaoMultiplica();
    std::unique_ptr<NoAST> expressaoUnaria();
    std::unique_ptr<NoAST> chamada();
    std::unique_ptr<NoAST> primario();
    std::unique_ptr<NoAST> parseListaInline();
    std::unique_ptr<NoAST> parseRegistroInline();
    std::unique_ptr<NoAST> parseListaLiteral();
    std::unique_ptr<NoAST> parseRegistroLiteral();
    std::unique_ptr<NoAST> parseBloco();
    std::unique_ptr<NoAST> declaracao();
    std::string parseAnotacaoTipo();
    std::unique_ptr<NoAST> parseFuncao();
    std::unique_ptr<NoAST> parseClasse();
    std::unique_ptr<NoAST> parseContrato();
    std::unique_ptr<NoAST> parseImportacao();
    std::unique_ptr<NoAST> parseImportacaoSeletiva();
    std::unique_ptr<NoAST> parseConstante();
    std::unique_ptr<NoAST> parseSe();
    std::unique_ptr<NoAST> parseEnquanto();
    std::unique_ptr<NoAST> parseParaCada();
    std::unique_ptr<NoAST> parseRepita();
    std::unique_ptr<NoAST> parseConte();
    std::unique_ptr<NoAST> parseTenteCapture();
    std::unique_ptr<NoAST> parseLance();
    std::unique_ptr<NoAST> parseEscolha();
    std::unique_ptr<NoAST> parseExecuteParalelo();
    std::unique_ptr<NoAST> parseTarefa();
    std::unique_ptr<NoAST> parseExplicacao();
    std::unique_ptr<NoAST> parseObjetivo();
    std::unique_ptr<NoAST> parseTeste();
    std::unique_ptr<NoAST> parseMostre();
    std::unique_ptr<NoAST> parseRetorno();
    std::unique_ptr<NoAST> parseSalve();
    std::unique_ptr<NoAST> parseRemova();
    std::unique_ptr<NoAST> parseEspere();
    std::unique_ptr<NoAST> parseAguarde();
    std::unique_ptr<NoAST> parseIAPergunte();
    std::unique_ptr<NoAST> parseIAAgente();
    std::unique_ptr<NoAST> parseSite() { return criarNo(NO_EXPRESSAO_STMT); }
    std::unique_ptr<NoAST> parseJanela() { return criarNo(NO_EXPRESSAO_STMT); }
    std::unique_ptr<NoAST> parseAtribuicaoOuDeclaracao();
    std::unique_ptr<NoAST> parseContextManager();

public:
    ParserBR(const std::vector<Token>& t) : tokens(t), pos(0) {}
    
    std::unique_ptr<NoAST> parse() {
        auto programa = criarNo(NO_PROGRAMA);
        while (!verificar(FIM_DE_ARQUIVO)) {
            pularNovasLinhas();
            if (verificar(FIM_DE_ARQUIVO)) break;
            try {
                auto decl = declaracao();
                if (decl) programa->filhos.push_back(std::move(decl));
            } catch (const std::exception& e) {
                const std::string mensagem = e.what();
                if (std::find(erros.begin(), erros.end(), mensagem) == erros.end())
                    erros.push_back(mensagem);
                while (!verificar(NOVA_LINHA) && !verificar(FIM_DE_ARQUIVO)) avancarToken();
                if (verificar(NOVA_LINHA)) avancarToken();
            }
        }
        return programa;
    }
    
    std::unique_ptr<NoAST> parseExpressaoIsolada() {
        if (verificar(FIM_DE_ARQUIVO)) ErroSintaxe("Expressão interpolada vazia");
        auto resultado = expressao();
        pularNovasLinhas();
        if (!verificar(FIM_DE_ARQUIVO)) ErroSintaxe("Texto inesperado após expressão interpolada");
        return resultado;
    }

    bool temErros() const { return !erros.empty(); }
    std::vector<std::string> getErros() const { return erros; }
};

// Expressões
std::unique_ptr<NoAST> ParserBR::expressao() { return expressaoOu(); }

// "ou" tem precedência menor que "e"; "nao" é sempre unário e é tratado
// em expressaoUnaria(). Esta hierarquia produz a precedência convencional.
std::unique_ptr<NoAST> ParserBR::expressaoOu() {
    auto esq = expressaoLogica();
    while (verificarPalavra("ou")) {
        avancarToken();
        auto dir = expressaoLogica();
        auto no = criarNo(NO_OPERACAO_BINARIA);
        no->operador = "ou";
        no->filhos.push_back(std::move(esq));
        no->filhos.push_back(std::move(dir));
        esq = std::move(no);
    }
    return esq;
}

std::unique_ptr<NoAST> ParserBR::expressaoLogica() {
    auto esq = expressaoComparacao();
    while (verificarPalavra("e")) {
        avancarToken();
        auto dir = expressaoComparacao();
        auto no = criarNo(NO_OPERACAO_BINARIA);
        no->operador = "e";
        no->filhos.push_back(std::move(esq));
        no->filhos.push_back(std::move(dir));
        esq = std::move(no);
    }
    return esq;
}

std::unique_ptr<NoAST> ParserBR::expressaoComparacao() {
    auto esq = expressaoSoma();
    while (true) {
        std::string op;
        if (verificarPalavra("maior") && pos + 1 < tokens.size() &&
            tokens[pos + 1].tipo == PALAVRA_RESERVADA && tokens[pos + 1].valor == "que") {
            avancarToken(); avancarToken();
            op = ">";
        } else if (verificarPalavra("menor") && pos + 1 < tokens.size() &&
                   tokens[pos + 1].tipo == PALAVRA_RESERVADA && tokens[pos + 1].valor == "que") {
            avancarToken(); avancarToken();
            op = "<";
        } else if (verificarPalavra("igual")) {
            avancarToken();
            if (verificarPalavra("a")) avancarToken();
            op = "==";
        } else if (verificarPalavra("contém") || (verificar(IDENTIFICADOR) && atual().valor == "contem")) {
            avancarToken();
            op = "contém";
        } else if (verificar(OPERADOR) &&
                   (atual().valor == "==" || atual().valor == "!=" ||
                    atual().valor == ">" || atual().valor == "<" ||
                    atual().valor == ">=" || atual().valor == "<=")) {
            op = avancarToken().valor;
        } else {
            break;
        }

        auto dir = expressaoSoma();
        auto no = criarNo(NO_OPERACAO_BINARIA);
        no->operador = op;
        no->filhos.push_back(std::move(esq));
        no->filhos.push_back(std::move(dir));
        esq = std::move(no);
    }
    return esq;
}

std::unique_ptr<NoAST> ParserBR::expressaoSoma() {
    auto esq = expressaoMultiplica();
    while (verificar(OPERADOR) && (atual().valor == "+" || atual().valor == "-")) {
        std::string op = avancarToken().valor;
        auto dir = expressaoMultiplica();
        auto no = criarNo(NO_OPERACAO_BINARIA); no->operador = op;
        no->filhos.push_back(std::move(esq)); no->filhos.push_back(std::move(dir));
        esq = std::move(no);
    }
    return esq;
}

std::unique_ptr<NoAST> ParserBR::expressaoMultiplica() {
    auto esq = expressaoUnaria();
    while (verificar(OPERADOR) && (atual().valor == "*" || atual().valor == "/")) {
        std::string op = avancarToken().valor;
        auto dir = expressaoUnaria();
        auto no = criarNo(NO_OPERACAO_BINARIA); no->operador = op;
        no->filhos.push_back(std::move(esq)); no->filhos.push_back(std::move(dir));
        esq = std::move(no);
    }
    return esq;
}

std::unique_ptr<NoAST> ParserBR::expressaoUnaria() {
    if (verificar(OPERADOR) && atual().valor == "-") {
        avancarToken();
        auto no = criarNo(NO_OPERACAO_UNARIA); no->operador = "-";
        no->filhos.push_back(expressaoUnaria());
        return no;
    }
    if (verificarPalavra("nao")) {
        avancarToken();
        auto no = criarNo(NO_OPERACAO_UNARIA); no->operador = "nao";
        no->filhos.push_back(expressaoUnaria());
        return no;
    }
    return chamada();
}

std::unique_ptr<NoAST> ParserBR::chamada() {
    auto expr = primario();
    
    while (true) {
        if (verificar(PONTO)) {
            avancarToken();
            if (verificar(IDENTIFICADOR) || verificar(PALAVRA_RESERVADA)) {
                Token prop = avancarToken();
                auto acesso = criarNo(NO_ACESSO_PROPRIEDADE);
                acesso->valTexto = prop.valor;
                acesso->filhos.push_back(std::move(expr));

                if (verificar(IDENTIFICADOR) || verificar(TEXTO) || verificar(INTEIRO) ||
                    verificar(NUMERO) || verificarPalavra("verdadeiro") ||
                    verificarPalavra("falso") || verificarPalavra("nulo")) {
                    std::vector<std::unique_ptr<NoAST>> args;
                    while (!fimInstrucao() && !verificar(PAREN_DIR) && !verificar(VIRGULA)) {
                        if (verificarPalavra("e")) { avancarToken(); continue; }
                        args.push_back(expressao());
                    }
                    auto chamadaMetodo = criarNo(NO_CHAMADA_METODO);
                    chamadaMetodo->nome = acesso->valTexto;
                    chamadaMetodo->filhos.push_back(std::move(acesso->filhos[0]));
                    for (auto& argumento : args)
                        chamadaMetodo->filhos.push_back(std::move(argumento));
                    expr = std::move(chamadaMetodo);
                } else {
                    expr = std::move(acesso);
                }
            }
            continue;
        }
        
        if (verificar(COLCHETE_ESQ)) {
            avancarToken();
            std::unique_ptr<NoAST> inicio;
            if (verificar(DOIS_PONTOS)) inicio = criarNo(NO_NULO);
            else inicio = expressao();

            if (verificar(DOIS_PONTOS)) {
                avancarToken();
                std::unique_ptr<NoAST> fim =
                    (verificar(DOIS_PONTOS) || verificar(COLCHETE_DIR))
                        ? criarNo(NO_NULO) : expressao();
                std::unique_ptr<NoAST> passo = criarNo(NO_NULO);
                if (verificar(DOIS_PONTOS)) {
                    avancarToken();
                    if (!verificar(COLCHETE_DIR)) passo = expressao();
                }
                consumir(COLCHETE_DIR, "Esperava ']' após fatia");
                auto no = criarNo(NO_ACESSO_FATIA);
                no->filhos.push_back(std::move(expr));
                no->filhos.push_back(std::move(inicio));
                no->filhos.push_back(std::move(fim));
                no->filhos.push_back(std::move(passo));
                expr = std::move(no);
            } else {
                if (!inicio || inicio->tipo == NO_NULO)
                    ErroSintaxe("Índice de lista vazio; use ':' para criar uma fatia");
                consumir(COLCHETE_DIR, "Esperava ']'");
                auto no = criarNo(NO_ACESSO_INDICE);
                no->filhos.push_back(std::move(expr));
                no->filhos.push_back(std::move(inicio));
                expr = std::move(no);
            }
            continue;
        }
        
        if (verificar(PAREN_ESQ)) {
            avancarToken();
            std::vector<std::unique_ptr<NoAST>> args;
            pularNovasLinhas();
            if (!verificar(PAREN_DIR)) {
                args.push_back(expressao());
                while (verificar(VIRGULA) || verificarPalavra("e")) {
                    avancarToken(); pularNovasLinhas();
                    if (verificar(PAREN_DIR)) break;
                    args.push_back(expressao());
                }
            }
            consumir(PAREN_DIR, "Esperava ')'");
            auto no = criarNo(NO_CHAMADA_FUNCAO); no->nome = "__parenteses__";
            no->filhos.push_back(std::move(expr));
            for (auto& a : args) no->filhos.push_back(std::move(a));
            expr = std::move(no); continue;
        }
        
        if (expr->tipo == NO_IDENTIFICADOR && !fimInstrucao() &&
            !verificar(OPERADOR) && !verificar(PAREN_DIR) && !verificar(VIRGULA) &&
            !verificar(COLCHETE_DIR) && !verificar(PONTO)) {
            std::vector<std::unique_ptr<NoAST>> args;
            while (!fimInstrucao() && !verificar(PAREN_DIR) && !verificar(VIRGULA)) {
                if (verificar(PALAVRA_RESERVADA) || (verificar(IDENTIFICADOR) && atual().valor == "contem")) {
                    std::string v = atual().valor;
                    if (v == "e" || v == "fim" || v == "entao" || v == "senao" || v == "como" ||
                        v == "igual" || v == "maior" || v == "menor" || v == "nao" || v == "contém" || v == "contem") break;
                    if (v == "ate" || v == "de" || v == "em" || v == "que") break;
                    if (v == "vezes") break;
                }
                args.push_back(expressao());
                if (verificarPalavra("e")) { avancarToken(); continue; }
                if (verificar(VIRGULA)) { avancarToken(); continue; }
                break;
            }
            // Palavras de controle/comparação (por exemplo "igual" e
            // "como") encerram a expressão; não podem virar chamada natural
            // vazia como "valor()". Chamadas sem argumentos usam ().
            if (args.empty()) break;
            auto no = criarNo(NO_CHAMADA_FUNCAO); no->nome = expr->nome;
            for (auto& a : args) no->filhos.push_back(std::move(a));
            expr = std::move(no); continue;
        }
        break;
    }
    return expr;
}

std::unique_ptr<NoAST> ParserBR::primario() {
    pularNovasLinhas();
    if (verificarPalavra("aguarde")) {
        avancarToken();
        auto no = criarNo(NO_AGUARDE);
        no->filhos.push_back(expressao());
        return no;
    }
    if (verificarPalavra("nulo")) { avancarToken(); return criarNo(NO_NULO); }
    if (verificarPalavra("verdadeiro")) { avancarToken(); auto no = criarNo(NO_BOOLEANO); no->valBooleano = true; return no; }
    if (verificarPalavra("falso")) { avancarToken(); auto no = criarNo(NO_BOOLEANO); no->valBooleano = false; return no; }
    if (verificar(TEXTO)) { auto no = criarNo(NO_TEXTO_LITERAL); no->valTexto = avancarToken().valor; return no; }
    if (verificar(FSTRING)) {
        auto no = criarNo(NO_TEXTO_INTERPOLADO);
        const std::string fstr = avancarToken().valor;
        size_t pos = 0;
        while (pos < fstr.size()) {
            const size_t inicio = fstr.find("${", pos);
            if (inicio == std::string::npos) {
                if (pos < fstr.size()) {
                    auto literal = std::make_unique<NoAST>(NO_TEXTO_LITERAL, no->linha, no->coluna);
                    literal->valTexto = fstr.substr(pos);
                    no->filhos.push_back(std::move(literal));
                }
                break;
            }
            if (inicio > pos) {
                auto literal = std::make_unique<NoAST>(NO_TEXTO_LITERAL, no->linha, no->coluna);
                literal->valTexto = fstr.substr(pos, inicio - pos);
                no->filhos.push_back(std::move(literal));
            }
            const size_t fim = fstr.find("}", inicio + 2);
            if (fim == std::string::npos)
                ErroSintaxe("F-string sem fechamento '}' na interpolação");
            const std::string codigoExpr = fstr.substr(inicio + 2, fim - inicio - 2);
            LexerBR lexerExpr(codigoExpr);
            ParserBR parserExpr(lexerExpr.tokenizar());
            no->filhos.push_back(parserExpr.parseExpressaoIsolada());
            pos = fim + 1;
        }
        return no;
    }
    if (verificar(INTEIRO)) {
        const std::string literal = avancarToken().valor;
        auto no = criarNo(NO_NUMERO_INT);
        if (literal.size() > 2 && literal[0] == '0' && (literal[1] == 'b' || literal[1] == 'B'))
            no->valInteiro = std::stoll(literal.substr(2), nullptr, 2);
        else if (literal.size() > 2 && literal[0] == '0' && (literal[1] == 'x' || literal[1] == 'X'))
            no->valInteiro = std::stoll(literal.substr(2), nullptr, 16);
        else no->valInteiro = std::stoll(literal);
        return no;
    }
    if (verificar(NUMERO)) {
        auto no = criarNo(NO_NUMERO_DEC);
        no->valDecimal = std::stod(avancarToken().valor);
        return no;
    }
    if (verificar(PAREN_ESQ)) { avancarToken(); auto e = expressao(); consumir(PAREN_DIR, "Esperava ')'"); return e; }
        if (verificar(COLCHETE_ESQ)) return parseListaInline();
        if (verificar(CHAVE_ESQ)) return parseRegistroInline();
        if (atual().valor=="lista" && (verificar(PALAVRA_RESERVADA)||verificar(IDENTIFICADOR))) {
            avancarToken();
            if (verificar(COLCHETE_ESQ)) {
                auto no = criarNo(NO_LISTA_COMPREHENSION);
                no->filhos.push_back(expressao());
                consumirPalavra("para", "Esperava 'para'");
                no->nome = consumirNomeFlexivel("Esperava variável").valor;
                consumirPalavra("em", "Esperava 'em'");
                no->filhos.push_back(expressao());
                if (verificarPalavra("se")) {
                    avancarToken();
                    auto cond = criarNo(NO_SE);
                    cond->filhos.push_back(expressao());
                    no->filhos.push_back(std::move(cond));
                }
                consumir(COLCHETE_DIR, "Esperava ']'");
                return no;
            }
            return parseListaLiteral();
        }
    if (verificarPalavra("registro")) return parseRegistroLiteral();
    if (ehNomeFlexivel()) { auto no = criarNo(NO_IDENTIFICADOR); no->nome = avancarToken().valor; return no; }
    if (verificar(PALAVRA_RESERVADA) && atual().valor == "isto") { avancarToken(); auto no = criarNo(NO_IDENTIFICADOR); no->nome = "isto"; return no; }
    throw std::runtime_error("Expressão inesperada [linha " + std::to_string(atual().linha) + ", coluna " + std::to_string(atual().coluna) + ", token '" + atual().valor + "', tipo " + std::to_string(static_cast<int>(atual().tipo)) + "]");
}

std::unique_ptr<NoAST> ParserBR::parseListaInline() {
    avancarToken();
    auto no = criarNo(NO_LISTA_LITERAL);
    if (!verificar(COLCHETE_DIR) && !verificar(FIM_DE_ARQUIVO)) {
        auto primeiro=expressao();
        if(verificarPalavra("para")) {
            auto compreensao=criarNo(NO_LISTA_COMPREHENSION);
            compreensao->filhos.push_back(std::move(primeiro));
            consumirPalavra("para","Esperava 'para' na comprehension");
            compreensao->nome=consumir(IDENTIFICADOR,"Esperava variável da comprehension").valor;
            consumirPalavra("em","Esperava 'em' na comprehension");
            compreensao->filhos.push_back(expressao());
            if(verificarPalavra("se")) {
                avancarToken();
                auto condicao=criarNo(NO_SE);
                condicao->filhos.push_back(expressao());
                compreensao->filhos.push_back(std::move(condicao));
            }
            consumir(COLCHETE_DIR,"Esperava ']' após comprehension");
            return compreensao;
        }
        no->filhos.push_back(std::move(primeiro));
        while(verificar(VIRGULA)) {
            avancarToken();
            if(verificar(COLCHETE_DIR))break;
            no->filhos.push_back(expressao());
        }
    }
    consumir(COLCHETE_DIR,"Esperava ']'");
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseRegistroInline() {
    avancarToken(); auto no = criarNo(NO_REGISTRO_LITERAL);
    if (!verificar(CHAVE_DIR)) {
        while (!verificar(FIM_DE_ARQUIVO) && !verificar(CHAVE_DIR)) {
            Token chave;
            if (verificar(TEXTO) || verificar(IDENTIFICADOR)) chave = avancarToken();
            else { avancarToken(); ErroSintaxe("Esperava chave"); }
            consumir(DOIS_PONTOS, "Esperava ':'");
            auto no2 = criarNo(NO_REGISTRO_LITERAL); no2->nome = chave.valor;
            no2->filhos.push_back(expressao());
            no->filhos.push_back(std::move(no2));
            if (verificar(VIRGULA)) avancarToken(); else break;
        }
    }
    consumir(CHAVE_DIR, "Esperava '}'"); return no;
}

std::unique_ptr<NoAST> ParserBR::parseListaLiteral() {
    avancarToken(); auto no = criarNo(NO_LISTA_LITERAL);
    consumir(INDENTAR, "Esperava indentação após 'lista'");
    while (!verificar(DESINDENTAR) && !verificar(FIM_DE_ARQUIVO)) {
        pularNovasLinhas();
        if (verificar(DESINDENTAR) || verificar(FIM_DE_ARQUIVO)) break;
        no->filhos.push_back(expressao());
    }
    consumir(DESINDENTAR, "Esperava fim da lista");
    if (verificarPalavra("fim")) avancarToken();
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseRegistroLiteral() {
    avancarToken(); auto no = criarNo(NO_REGISTRO_LITERAL);
    consumir(INDENTAR, "Esperava indentação após 'registro'");
    while (!verificar(DESINDENTAR) && !verificar(FIM_DE_ARQUIVO)) {
        pularNovasLinhas();
        if (verificar(DESINDENTAR) || verificar(FIM_DE_ARQUIVO)) break;
        Token prop;
        if (verificar(IDENTIFICADOR)) prop = avancarToken();
        else { avancarToken(); ErroSintaxe("Esperava nome da propriedade"); }
        if (verificar(DOIS_PONTOS)) avancarToken();
        auto no2 = criarNo(NO_REGISTRO_LITERAL); no2->nome = prop.valor;
        no2->filhos.push_back(expressao());
        no->filhos.push_back(std::move(no2));
    }
    consumir(DESINDENTAR, "Esperava fim do registro");
    if (verificarPalavra("fim")) avancarToken();
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseBloco() {
    auto no = criarNo(NO_BLOCO);
    // O lexer emite NOVA_LINHA antes de INDENTAR; consuma a quebra
    // de linha do cabeçalho antes de verificar o início do bloco.
    pularNovasLinhas();
    consumir(INDENTAR, "Esperava indentação");
    while (!verificar(DESINDENTAR) && !verificar(FIM_DE_ARQUIVO)) {
        pularNovasLinhas();
        if (verificar(DESINDENTAR) || verificar(FIM_DE_ARQUIVO)) break;
        no->filhos.push_back(declaracao());
    }
    consumir(DESINDENTAR, "Esperava fim do bloco");
    if (verificarPalavra("fim")) avancarToken();
    return no;
}

std::unique_ptr<NoAST> ParserBR::declaracao() {
    pularNovasLinhas();
    const bool declaracaoCrie = atual().valor == "crie" &&
        pos + 1 < tokens.size() && tokens[pos + 1].valor != "agente" &&
        tokens[pos + 1].valor != "site" && tokens[pos + 1].valor != "janela";
    if (atual().valor == "variavel" || atual().valor == "vari\u00e1vel" ||
        atual().valor == "seja" || atual().valor == "defina" ||
        atual().valor == "declare" || atual().valor == "declarar" ||
        atual().valor == "var" || atual().valor == "let" ||
        atual().valor == "definir" || atual().valor == "inicie" ||
        atual().valor == "inicialize" || atual().valor == "estabeleca" ||
        atual().valor == "estabele\u00e7a" || atual().valor == "mutavel" ||
        atual().valor == "mut\u00e1vel" || atual().valor == "criar" ||
        atual().valor == "armazene" || atual().valor == "guarde" ||
        declaracaoCrie) {
        const std::string forma = avancarToken().valor;
        const std::string nome = consumirNomeFlexivel("Esperava nome após '" + forma + "'").valor;
        auto no = criarNo(NO_DECLARACAO);
        no->nome = nome;
        if (verificar(DOIS_PONTOS)) {
            avancarToken();
            no->operador = parseAnotacaoTipo();
        } else if (verificarPalavra("como")) {
            avancarToken();
            no->operador = parseAnotacaoTipo();
        } else if (forma == "declare") {
            ErroSintaxe("A forma 'declare' exige um tipo após 'como' ou ':'");
        }
        if (verificar(OPERADOR) && atual().valor == "=") avancarToken();
        else if (verificarPalavra("é")) avancarToken();
        else ErroSintaxe("Esperava '=' ou 'é' após a declaração da variável");
        no->filhos.push_back(expressao());
        return no;
    }
    if (verificar(FIM_DE_ARQUIVO)) return nullptr;
    
    // Verificar decorators
    std::vector<std::string> decorators;
    while (verificar(ARROBA)) {
        avancarToken();
        if (ehNomeFlexivel()) {
            decorators.push_back(avancarToken().valor);
        } else {
            ErroSintaxe("Esperava nome do decorator após @");
        }
    }
    
    if (verificarPalavra("funcao")) {
        auto no = parseFuncao();
        // Aplicar decorators
        for (auto& dec : decorators) {
            auto decNo = criarNo(NO_DECORATOR);
            decNo->nome = dec;
            decNo->filhos.push_back(std::move(no));
            no = std::move(decNo);
        }
        return no;
    }
    if (verificarPalavra("classe")) return parseClasse();
    if (verificarPalavra("contrato")) return parseContrato();
    if (verificarPalavra("importar")) return parseImportacao();
    if (verificarPalavra("de")) return parseImportacaoSeletiva();
    if (verificarPalavra("constante")) return parseConstante();
    if (verificarPalavra("se")) return parseSe();
    if (verificarPalavra("enquanto")) return parseEnquanto();
    if (verificarPalavra("para")) return parseParaCada();
    if (verificarPalavra("repita")) return parseRepita();
    if (verificarPalavra("conte")) return parseConte();
    if (verificarPalavra("interrompa")) { auto no = criarNo(NO_PARE); avancarToken(); return no; }
    if (verificarPalavra("prossiga")) { auto no = criarNo(NO_PROSSIGA); avancarToken(); return no; }
    if (verificarPalavra("contexto")) return parseContextManager();
    if (verificarPalavra("tente")) return parseTenteCapture();
    if (verificarPalavra("lance")) return parseLance();
    if (verificarPalavra("escolha")) return parseEscolha();
    if (verificarPalavra("execute")) return parseExecuteParalelo();
    if (verificarPalavra("tarefa")) return parseTarefa();
    if (verificarPalavra("explicacao")) return parseExplicacao();
    if (verificarPalavra("objetivo")) return parseObjetivo();
    if (verificarPalavra("teste")) return parseTeste();
    if (verificarPalavra("mostre")) return parseMostre();
    if (verificarPalavra("devolva")) return parseRetorno();
    if (verificarPalavra("salve")) return parseSalve();
    if (verificarPalavra("remova")) return parseRemova();
    if (verificarPalavra("espere")) return parseEspere();
    if (verificarPalavra("aguarde")) return parseAguarde();
    if (verificarPalavra("pergunte")) return parseIAPergunte();
    if (verificarPalavra("crie")) {
        avancarToken();
        if (atual().valor == "agente") return parseIAAgente();
        if (verificarPalavra("site") || verificarPalavra("janela")) { /* skip */ return criarNo(NO_EXPRESSAO_STMT); }
        auto no = criarNo(NO_EXPRESSAO_STMT);
        auto id = criarNo(NO_IDENTIFICADOR); id->nome = "crie";
        no->filhos.push_back(std::move(id));
        return no;
    }
    return parseAtribuicaoOuDeclaracao();
}

std::string ParserBR::parseAnotacaoTipo() {
    std::string tipo;
    int profundidadeGenerica = 0, profundidadeRegistro = 0;
    while (!fimInstrucao()) {
        if (profundidadeGenerica == 0 && profundidadeRegistro == 0 &&
            (verificar(VIRGULA) || verificarPalavra("e") || verificarPalavra("retorna") ||
             verificarPalavra("é") || (verificar(OPERADOR) && atual().valor == "="))) break;
        Token token = avancarToken();
        if (token.valor == "<") ++profundidadeGenerica;
        else if (token.valor == ">") --profundidadeGenerica;
        else if (token.valor == "{") ++profundidadeRegistro;
        else if (token.valor == "}") --profundidadeRegistro;
        tipo += token.valor;
        if (profundidadeGenerica < 0 || profundidadeRegistro < 0)
            ErroSintaxe("Anotação composta com fechamento inesperado");
    }
    if (tipo.empty() || profundidadeGenerica != 0 || profundidadeRegistro != 0)
        ErroSintaxe("Esperava um tipo válido após ':' ou 'retorna'");
    return tipo;
}

std::unique_ptr<NoAST> ParserBR::parseFuncao() {
    avancarToken(); auto no = criarNo(NO_FUNCAO);
    no->nome = consumirNomeFlexivel("Esperava nome da função").valor;
    if (verificarPalavra("recebendo")) {
        avancarToken();
        if (ehNomeFlexivel()) {
            auto parametro = primario();
            if (verificar(DOIS_PONTOS)) { avancarToken(); parametro->operador = parseAnotacaoTipo(); }
            no->filhos.push_back(std::move(parametro));
            while (verificar(VIRGULA) || verificarPalavra("e")) {
                avancarToken();
                auto proximo = primario();
                if (verificar(DOIS_PONTOS)) { avancarToken(); proximo->operador = parseAnotacaoTipo(); }
                no->filhos.push_back(std::move(proximo));
            }
        }
    }
    if (verificarPalavra("retorna")) { avancarToken(); no->valTexto = parseAnotacaoTipo(); }
    auto bloco = parseBloco();
    for (auto& f : bloco->filhos) no->propriedades[std::to_string(no->propriedades.size())] = std::move(f);
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseClasse() {
    avancarToken(); auto no = criarNo(NO_CLASSE);
    no->nome = consumir(IDENTIFICADOR, "Esperava nome da classe").valor;
    if (verificarPalavra("herda")) {
        avancarToken();
        no->valTexto = consumir(IDENTIFICADOR, "Esperava nome da classe base").valor;
    }
    if (verificarPalavra("implementa")) {
        avancarToken();
        while (true) {
            const std::string contrato = consumir(IDENTIFICADOR,
                "Esperava nome do contrato após 'implementa'").valor;
            if (!no->operador.empty()) no->operador += ",";
            no->operador += contrato;
            if (verificar(VIRGULA) || verificarPalavra("e")) avancarToken();
            else break;
        }
    }
    auto bloco = parseBloco();
    for (auto& f : bloco->filhos) no->filhos.push_back(std::move(f));
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseContrato() {
    avancarToken();
    auto no = criarNo(NO_CONTRATO);
    no->nome = consumir(IDENTIFICADOR, "Esperava nome do contrato").valor;
    pularNovasLinhas();
    consumir(INDENTAR, "Esperava indentação após a declaração do contrato");
    while (!verificar(DESINDENTAR) && !verificar(FIM_DE_ARQUIVO)) {
        pularNovasLinhas();
        if (verificar(DESINDENTAR) || verificar(FIM_DE_ARQUIVO)) break;
        if (!verificarPalavra("funcao"))
            ErroSintaxe("Contratos aceitam apenas assinaturas declaradas com 'funcao'");
        avancarToken();
        auto metodo = criarNo(NO_FUNCAO);
        metodo->nome = consumirNomeFlexivel("Esperava nome do método no contrato").valor;
        if (verificarPalavra("recebendo")) {
            avancarToken();
            if (ehNomeFlexivel()) {
                auto parametro = primario();
                if (verificar(DOIS_PONTOS)) { avancarToken(); parametro->operador = parseAnotacaoTipo(); }
                metodo->filhos.push_back(std::move(parametro));
                while (verificar(VIRGULA) || verificarPalavra("e")) {
                    avancarToken();
                    auto proximo = primario();
                    if (verificar(DOIS_PONTOS)) { avancarToken(); proximo->operador = parseAnotacaoTipo(); }
                    metodo->filhos.push_back(std::move(proximo));
                }
            }
        }
        if (verificarPalavra("retorna")) { avancarToken(); metodo->valTexto = parseAnotacaoTipo(); }
        no->filhos.push_back(std::move(metodo));
        pularNovasLinhas();
    }
    consumir(DESINDENTAR, "Esperava fim das assinaturas do contrato");
    if (verificarPalavra("fim")) avancarToken();
    if (no->filhos.empty()) ErroSintaxe("Um contrato precisa declarar ao menos um método");
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseImportacao() {
    avancarToken(); auto no = criarNo(NO_IMPORTAR);
    if (verificar(TEXTO) || verificar(IDENTIFICADOR)) no->valTexto = avancarToken().valor;
    else ErroSintaxe("Esperava caminho do módulo após 'importar'");
    if (verificarPalavra("como")) {
        avancarToken();
        if(verificar(IDENTIFICADOR)||verificar(PALAVRA_RESERVADA)||verificar(TEXTO))no->nome=avancarToken().valor;
        else ErroSintaxe("Esperava alias do módulo após 'como'");
    }
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseImportacaoSeletiva() {
    avancarToken();
    auto no = criarNo(NO_IMPORTAR);
    no->operador = "seletivo";
    if (verificar(TEXTO) || verificar(IDENTIFICADOR)) no->valTexto = avancarToken().valor;
    else ErroSintaxe("Esperava caminho do módulo após 'de'");
    consumirPalavra("importe", "Esperava 'importe' após o caminho do módulo");
    do {
        std::string nome;
        if (verificar(IDENTIFICADOR) || verificar(TEXTO) || verificar(PALAVRA_RESERVADA))
            nome = avancarToken().valor;
        else {
            ErroSintaxe("Esperava nome de símbolo a importar");
            break;
        }
        auto simbolo = criarNo(NO_IDENTIFICADOR);
        simbolo->nome = nome;
        if (verificarPalavra("como")) {
            avancarToken();
            if(verificar(IDENTIFICADOR)||verificar(PALAVRA_RESERVADA)||verificar(TEXTO))simbolo->valTexto=avancarToken().valor;
            else ErroSintaxe("Esperava alias do símbolo após 'como'");
        }
        no->filhos.push_back(std::move(simbolo));
        if (verificarPalavra("e") || verificar(VIRGULA)) avancarToken();
        else break;
    } while (!fimInstrucao());
    if (no->filhos.empty()) ErroSintaxe("A importação seletiva exige ao menos um símbolo");
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseConstante() {
    avancarToken();
    auto nome = consumirNomeFlexivel("Esperava nome da constante").valor;
    auto no = criarNo(NO_CONSTANTE);
    no->nome = nome;
    if (verificar(DOIS_PONTOS)) {
        avancarToken();
        no->operador = parseAnotacaoTipo();
    } else if (verificarPalavra("como")) {
        avancarToken();
        no->operador = parseAnotacaoTipo();
    }
    if (verificarPalavra("é")) avancarToken();
    else if (verificar(OPERADOR) && atual().valor == "=") avancarToken();
    else ErroSintaxe("Esperava 'é' ou '='");
    no->filhos.push_back(expressao());
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseSe() {
    avancarToken(); auto no = criarNo(NO_SE);
    no->filhos.push_back(expressao());
    if (verificarPalavra("entao")) avancarToken();
    no->filhos.push_back(parseBloco());
    if (verificarPalavra("senao")) {
        avancarToken();
        if (verificarPalavra("se"))
            no->filhos.push_back(parseSe());
        else
            no->filhos.push_back(parseBloco());
    } else {
        no->filhos.push_back(nullptr);
    }
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseEnquanto() {
    avancarToken(); auto no = criarNo(NO_ENQUANTO);
    no->filhos.push_back(expressao()); no->filhos.push_back(parseBloco());
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseParaCada() {
    avancarToken(); auto no = criarNo(NO_PARA_CADA);
    consumirPalavra("cada", "Esperava 'cada'"); no->nome = consumirNomeFlexivel("Esperava variável").valor;
    consumirPalavra("em", "Esperava 'em'"); no->filhos.push_back(expressao()); no->filhos.push_back(parseBloco());
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseRepita() {
    avancarToken(); auto no = criarNo(NO_REPITA);
    no->filhos.push_back(expressao());
    if (verificarPalavra("vezes")) avancarToken();
    no->filhos.push_back(parseBloco());
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseContextManager() {
    avancarToken(); auto no = criarNo(NO_CONTEXT_MANAGER);
    // Formato: contexto variavel é expressao como
    if (ehNomeFlexivel()) {
        no->nome = consumirNomeFlexivel("Esperava nome do contexto").valor;
        if (verificarPalavra("é")) avancarToken();
        else if (verificar(OPERADOR) && atual().valor == "=") avancarToken();
        else ErroSintaxe("Esperava 'é' ou '=' após nome do contexto");
        no->filhos.push_back(expressao());
        if (verificarPalavra("como")) avancarToken();
        no->filhos.push_back(parseBloco());
    } else {
        ErroSintaxe("Esperava nome do contexto");
    }
    return no;
}
std::unique_ptr<NoAST> ParserBR::parseConte() {
    avancarToken(); auto no = criarNo(NO_CONTE);
    consumirPalavra("de", "Esperava 'de'"); no->filhos.push_back(expressao());
    consumirPalavra("ate", "Esperava 'até'"); no->filhos.push_back(expressao());
    if (verificarPalavra("como")) avancarToken();
    no->nome = consumirNomeFlexivel("Esperava variável do contador").valor;
    no->filhos.push_back(parseBloco());
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseTenteCapture() {
    avancarToken(); auto no = criarNo(NO_TENTE_CAPTURE);
    no->filhos.push_back(parseBloco());
    if (verificarPalavra("capture")) {
        avancarToken();
        no->nome = verificar(IDENTIFICADOR) ? avancarToken().valor : "erro";
        no->filhos.push_back(parseBloco());
    }
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseLance() {
    avancarToken();
    auto no=criarNo(NO_LANCE);
    if(fimInstrucao()) {
        auto mensagem=criarNo(NO_TEXTO_LITERAL);
        mensagem->valTexto="Erro lançado";
        no->filhos.push_back(std::move(mensagem));
    } else no->filhos.push_back(expressao());
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseEscolha() {
    avancarToken(); auto no = criarNo(NO_ESCOLHA_CASO);
    no->filhos.push_back(expressao());
    consumir(INDENTAR, "Esperava indentação após 'escolha'");
    while (!verificar(DESINDENTAR) && !verificar(FIM_DE_ARQUIVO)) {
        pularNovasLinhas();
        if (verificar(DESINDENTAR) || verificar(FIM_DE_ARQUIVO)) break;
        if (verificarPalavra("caso")) {
            avancarToken();
            auto casoNo = criarNo(NO_ESCOLHA_CASO); casoNo->nome = "caso";
            casoNo->filhos.push_back(expressao());
            while (!verificar(DESINDENTAR) && !verificar(FIM_DE_ARQUIVO) && 
                   !verificar(NOVA_LINHA) && !verificarPalavra("caso") && !verificarPalavra("padrao")) {
                casoNo->filhos.push_back(declaracao());
            }
            no->filhos.push_back(std::move(casoNo));
        } else if (verificarPalavra("padrao")) {
            avancarToken();
            auto padraoNo = criarNo(NO_ESCOLHA_CASO); padraoNo->nome = "padrao";
            while (!verificar(DESINDENTAR) && !verificar(FIM_DE_ARQUIVO) && 
                   !verificar(NOVA_LINHA) && !verificarPalavra("caso")) {
                padraoNo->filhos.push_back(declaracao());
            }
            no->filhos.push_back(std::move(padraoNo));
        } else break;
    }
    consumir(DESINDENTAR, "Esperava fim do escolha");
    if (verificarPalavra("fim")) avancarToken();
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseExecuteParalelo() {
    avancarToken(); consumirPalavra("em", "Esperava 'em'"); consumirPalavra("paralelo", "Esperava 'paralelo'");
    auto no = criarNo(NO_EXECUTE_PARALELO); no->filhos.push_back(parseBloco());
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseTarefa() {
    avancarToken(); auto no = criarNo(NO_TAREFA);
    no->nome = consumirNomeFlexivel("Esperava nome da tarefa").valor;
    if (verificarPalavra("recebendo")) {
        avancarToken();
        if (ehNomeFlexivel()) {
            auto parametro = primario();
            if (verificar(DOIS_PONTOS)) { avancarToken(); parametro->operador = parseAnotacaoTipo(); }
            no->filhos.push_back(std::move(parametro));
            while (verificar(VIRGULA) || verificarPalavra("e")) {
                avancarToken();
                auto proximo = primario();
                if (verificar(DOIS_PONTOS)) { avancarToken(); proximo->operador = parseAnotacaoTipo(); }
                no->filhos.push_back(std::move(proximo));
            }
        }
    }
    if (verificarPalavra("retorna")) { avancarToken(); no->valTexto = parseAnotacaoTipo(); }
    auto bloco = parseBloco();
    for (auto& f : bloco->filhos) no->propriedades[std::to_string(no->propriedades.size())] = std::move(f);
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseExplicacao() {
    avancarToken(); auto no = criarNo(NO_BLOCO);
    while (!verificarPalavra("fim") && !verificar(FIM_DE_ARQUIVO)) { no->valTexto += atual().valor + " "; avancarToken(); }
    if (verificarPalavra("fim")) avancarToken();
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseObjetivo() {
    avancarToken(); auto no = criarNo(NO_BLOCO);
    while (!verificarPalavra("fim") && !verificar(FIM_DE_ARQUIVO)) { no->valTexto += atual().valor + " "; avancarToken(); }
    if (verificarPalavra("fim")) avancarToken();
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseTeste() {
    avancarToken(); auto no = criarNo(NO_BLOCO);
    no->nome = consumir(TEXTO, "Esperava nome do teste").valor;
    auto bloco = parseBloco();
    for (auto& f : bloco->filhos) no->filhos.push_back(std::move(f));
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseMostre() {
    avancarToken(); auto no = criarNo(NO_MOSTRE); no->filhos.push_back(expressao());
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseRetorno() {
    avancarToken(); auto no = criarNo(NO_DEVOLVA);
    if (verificarPalavra("yield")) {
        avancarToken();
        no->tipo = NO_YIELD;
        if (!fimInstrucao()) no->filhos.push_back(expressao());
    } else if (!fimInstrucao()) {
        no->filhos.push_back(expressao());
    }
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseSalve() {
    avancarToken(); auto no = criarNo(NO_SALVE); no->filhos.push_back(expressao());
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseRemova() {
    avancarToken(); auto no = criarNo(NO_REMOVA); no->filhos.push_back(expressao());
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseEspere() {
    avancarToken(); auto no = criarNo(NO_ESPERE); no->filhos.push_back(expressao());
    if (verificarPalavra("igual")) { avancarToken(); if (verificarPalavra("a")) avancarToken(); no->nome = "igual"; no->filhos.push_back(expressao()); }
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseAguarde() {
    avancarToken(); auto no = criarNo(NO_AGUARDE); no->filhos.push_back(expressao());
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseIAPergunte() {
    avancarToken(); auto no = criarNo(NO_IA_PERGUNTE);
    if (verificarPalavra("para")) avancarToken();
    consumirPalavra("ia", "Esperava 'ia'"); no->filhos.push_back(expressao());
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseIAAgente() {
    avancarToken(); auto no = criarNo(NO_IA_AGENTE);
    no->valTexto = verificar(TEXTO) ? avancarToken().valor : "geral";
    no->filhos.push_back(parseBloco());
    return no;
}

std::unique_ptr<NoAST> ParserBR::parseAtribuicaoOuDeclaracao() {
    const bool anotacaoComDoisPontos = ehNomeFlexivel() && pos + 2 < tokens.size() &&
        tokens[pos + 1].tipo == DOIS_PONTOS &&
        (tokens[pos + 2].tipo == PALAVRA_RESERVADA || tokens[pos + 2].tipo == IDENTIFICADOR);
    const bool anotacaoComComo = ehNomeFlexivel() && pos + 2 < tokens.size() &&
        tokens[pos + 1].valor == "como" &&
        (tokens[pos + 2].tipo == PALAVRA_RESERVADA || tokens[pos + 2].tipo == IDENTIFICADOR);
    if (anotacaoComDoisPontos || anotacaoComComo) {
        auto nome = avancarToken().valor;
        avancarToken();
        auto no = criarNo(NO_DECLARACAO);
        no->nome = nome;
        no->operador = parseAnotacaoTipo();
        if (verificarPalavra("é")) avancarToken();
        else if (verificar(OPERADOR) && atual().valor == "=") avancarToken();
        else ErroSintaxe("Esperava '=' ou 'é' após a anotação do tipo");
        no->filhos.push_back(expressao());
        return no;
    }
    if (ehNomeFlexivel() && pos + 1 < tokens.size()) {
        Token prox = tokens[pos + 1];
        if ((prox.tipo == PALAVRA_RESERVADA && prox.valor == "é") ||
            (prox.tipo == OPERADOR && prox.valor == "=")) {
            auto nome = avancarToken().valor; avancarToken();
            auto no = criarNo(NO_ATRIBUICAO); no->nome = nome;
            no->filhos.push_back(expressao()); return no;
        }
    }
    if ((ehNomeFlexivel() || (verificar(PALAVRA_RESERVADA) && atual().valor == "isto"))) {
        size_t posSalva = pos;
        try {
            auto expr = chamada();
            if (verificarPalavra("é") || (verificar(OPERADOR) && atual().valor == "=")) {
                avancarToken(); auto no = criarNo(NO_ATRIBUICAO);
                no->nome = expr && expr->tipo==NO_ACESSO_INDICE ? "__indice__"
                    : (expr && expr->tipo==NO_ACESSO_FATIA ? "__fatia__" : "__propriedade__");
                no->filhos.push_back(std::move(expr)); no->filhos.push_back(expressao());
                return no;
            }
            auto stmt = criarNo(NO_EXPRESSAO_STMT); stmt->filhos.push_back(std::move(expr));
            return stmt;
        } catch (...) { pos = posSalva; }
    }
    auto no = criarNo(NO_EXPRESSAO_STMT); no->filhos.push_back(expressao());
    return no;
}

// ===================== VM (Máquina Virtual) =====================
static std::vector<std::string> verificarProjetoModulosBR(
    const NoAST* raiz, const std::string& caminhoRaiz);

class VMBR {
private:
    std::vector<std::map<std::string, Valor>> escopos;
    std::shared_ptr<std::vector<std::map<std::string, Valor>>> ambienteLexicoAtivo;
    std::vector<Valor> bancoDados;
    std::map<std::string, std::shared_ptr<ModuloBR>> modulos;
    std::vector<Valor> pilhaReceptores;
    std::vector<GeradorBR*> pilhasGeradores;
    int callDepth;
    int profundidadeLacos = 0;
    std::string diretorioBase;
    
    Valor executarNo(NoAST* no) {
        if (!no) return Valor::criarNulo();
        
        switch (no->tipo) {
            case NO_NUMERO_INT: return Valor::criarInteiro(no->valInteiro);
            case NO_NUMERO_DEC: return Valor::criarDecimal(no->valDecimal);
            case NO_TEXTO_LITERAL: return Valor::criarTexto(no->valTexto);
            case NO_TEXTO_INTERPOLADO: {
                std::string resultado;
                for (const auto& parte : no->filhos)
                    if (parte) resultado += executarNo(parte.get()).paraTexto();
                return Valor::criarTexto(resultado);
            }
            case NO_BOOLEANO: return Valor::criarBooleano(no->valBooleano);
            case NO_NULO: return Valor::criarNulo();
            case NO_IDENTIFICADOR: {
                if (no->nome == "isto" && !pilhaReceptores.empty())
                    return pilhaReceptores.back();
                for (auto it = escopos.rbegin(); it != escopos.rend(); ++it) {
                    auto encontrado = it->find(no->nome);
                    if (encontrado != it->end()) return encontrado->second;
                }
                throw ErroRuntime("Variável '" + no->nome + "' não declarada", no->linha, no->coluna);
            }
            case NO_OPERACAO_BINARIA: {
                if (no->filhos.size() != 2)
                    throw ErroRuntime("Operação binária incompleta", no->linha, no->coluna);
                const std::string op = no->operador;
                auto esq = executarNo(no->filhos[0].get());

                // Avaliação curta: o segundo operando só é executado quando necessário.
                if (op == "e") {
                    if (!esq.paraBooleano()) return Valor::criarBooleano(false);
                    return Valor::criarBooleano(executarNo(no->filhos[1].get()).paraBooleano());
                }
                if (op == "ou") {
                    if (esq.paraBooleano()) return Valor::criarBooleano(true);
                    return Valor::criarBooleano(executarNo(no->filhos[1].get()).paraBooleano());
                }

                auto dir = executarNo(no->filhos[1].get());
                if (op == "contém")
                    return Valor::criarBooleano(valorContemBR(esq, dir));
                if (op == "+") {
                    if (esq.tipo == VAL_TEXTO || dir.tipo == VAL_TEXTO) return Valor::criarTexto(esq.paraTexto() + dir.paraTexto());
                    if (esq.tipo == VAL_INTEIRO && dir.tipo == VAL_INTEIRO) return Valor::criarInteiro(esq.inteiro + dir.inteiro);
                    return Valor::criarDecimal(esq.paraNumero() + dir.paraNumero());
                }
                if (op == "-") { return esq.tipo == VAL_INTEIRO && dir.tipo == VAL_INTEIRO ? Valor::criarInteiro(esq.inteiro - dir.inteiro) : Valor::criarDecimal(esq.paraNumero() - dir.paraNumero()); }
                if (op == "*") { return esq.tipo == VAL_INTEIRO && dir.tipo == VAL_INTEIRO ? Valor::criarInteiro(esq.inteiro * dir.inteiro) : Valor::criarDecimal(esq.paraNumero() * dir.paraNumero()); }
                if (op == "/") { double d = dir.paraNumero(); if (d == 0.0) throw ErroRuntime("Divisão por zero", no->linha, no->coluna); return Valor::criarDecimal(esq.paraNumero() / d); }
                if (op == "==") return Valor::criarBooleano(esq.paraTexto() == dir.paraTexto());
                if (op == "!=") return Valor::criarBooleano(esq.paraTexto() != dir.paraTexto());
                if (op == ">") return Valor::criarBooleano(esq.paraNumero() > dir.paraNumero());
                if (op == "<") return Valor::criarBooleano(esq.paraNumero() < dir.paraNumero());
                if (op == ">=") return Valor::criarBooleano(esq.paraNumero() >= dir.paraNumero());
                if (op == "<=") return Valor::criarBooleano(esq.paraNumero() <= dir.paraNumero());
                throw ErroRuntime("Operador desconhecido: " + op, no->linha, no->coluna);
            }
            case NO_OPERACAO_UNARIA: {
                auto val = executarNo(no->filhos[0].get());
                if (no->operador == "-") return val.tipo == VAL_INTEIRO ? Valor::criarInteiro(-val.inteiro) : Valor::criarDecimal(-val.paraNumero());
                if (no->operador == "nao") return Valor::criarBooleano(!val.paraBooleano());
                throw ErroRuntime("Operador unário desconhecido: " + no->operador, no->linha, no->coluna);
            }
            case NO_ATRIBUICAO: {
                if (no->nome == "__propriedade__" || no->nome == "__indice__" || no->nome == "__fatia__") {
                    NoAST* acesso = no->filhos[0].get();
                    auto valor = executarNo(no->filhos[1].get());
                    if (no->nome == "__fatia__") {
                        if (acesso->tipo != NO_ACESSO_FATIA || acesso->filhos.size() != 4 ||
                            acesso->filhos[0]->tipo != NO_IDENTIFICADOR)
                            throw ErroRuntime("Atribuição por fatia exige uma variável de lista ou texto", no->linha, no->coluna);
                        Valor alvo = executarNo(acesso->filhos[0].get());
                        Valor inicio = executarNo(acesso->filhos[1].get());
                        Valor fim = executarNo(acesso->filhos[2].get());
                        Valor passo = executarNo(acesso->filhos[3].get());
                        Valor atualizado = atribuirFatiaBR(alvo, inicio, fim, passo, valor, no->linha);
                        atribuirVariavel(acesso->filhos[0]->nome, atualizado);
                        return valor;
                    }
                    if (no->nome=="__indice__" && acesso->tipo==NO_ACESSO_INDICE &&
                        acesso->filhos.size()==2) {
                        Valor alvo=executarNo(acesso->filhos[0].get());
                        Valor indiceValor=executarNo(acesso->filhos[1].get());
                        if(alvo.tipo==VAL_MAPA) {
                            definirMapaBR(alvo, indiceValor, valor);
                            if(acesso->filhos[0]->tipo==NO_IDENTIFICADOR)
                                atribuirVariavel(acesso->filhos[0]->nome,alvo);
                            else throw ErroRuntime("Atribuição por chave exige uma variável de mapa",no->linha,no->coluna);
                        } else {
                            const int indice=static_cast<int>(indiceValor.paraNumero());
                            if(alvo.tipo!=VAL_LISTA)throw ErroRuntime("Atribuição por índice exige lista ou mapa",no->linha,no->coluna);
                            if(indice<0||indice>=static_cast<int>(alvo.lista.size()))
                                throw ErroRuntime("Índice fora da lista",no->linha,no->coluna);
                            alvo.lista.definir(static_cast<size_t>(indice), valor);
                            if(acesso->filhos[0]->tipo==NO_IDENTIFICADOR)
                                atribuirVariavel(acesso->filhos[0]->nome,alvo);
                            else throw ErroRuntime("Atribuição por índice exige variável de lista",no->linha,no->coluna);
                        }
                    } else if (acesso->tipo == NO_ACESSO_PROPRIEDADE && !acesso->filhos.empty()) {
                        auto alvo = executarNo(acesso->filhos[0].get());
                        const std::string& prop = acesso->valTexto;
                        if (alvo.tipo == VAL_REGISTRO) {
                            alvo.registro.definir(prop, valor);
                            if(acesso->filhos[0]->tipo==NO_IDENTIFICADOR) {
                                const std::string& raiz=acesso->filhos[0]->nome;
                                bool atualizado=false;
                                for(auto it=escopos.rbegin();it!=escopos.rend();++it) {
                                    auto existente=it->find(raiz);
                                    if(existente!=it->end()){existente->second=alvo;atualizado=true;break;}
                                }
                                if(!atualizado)definirVariavel(raiz,alvo);
                            }
                        } else if (alvo.tipo == VAL_INSTANCIA && alvo.camposInstancia) {
                            (*alvo.camposInstancia)[prop] = valor;
                        } else {
                            throw ErroRuntime("Não é possível definir a propriedade '" + prop + "' neste valor", no->linha, no->coluna);
                        }
                    }
                    return valor;
                }
                auto valor = executarNo(no->filhos[0].get());
                atribuirVariavel(no->nome, valor);
                return valor;
            }
            case NO_DECLARACAO: case NO_CONSTANTE: {
                auto valor = executarNo(no->filhos[0].get());
                definirVariavel(no->nome, valor);
                return valor;
            }
            case NO_LISTA_LITERAL: {
                auto lista = Valor::criarLista();
                for (auto& f : no->filhos) lista.lista.push_back(executarNo(f.get()));
                return lista;
            }
            case NO_LISTA_COMPREHENSION: {
                auto lista = Valor::criarLista();
                auto colecao = executarNo(no->filhos[1].get());
                if (colecao.tipo == VAL_LISTA || colecao.tipo == VAL_TUPLA ||
                    colecao.tipo == VAL_CONJUNTO) {
                    for (const auto& item : colecao.lista) {
                        escopos.emplace_back();
                        struct GuardaEscopoComprehensionBR {
                            std::vector<std::map<std::string,Valor>>& escopos;
                            ~GuardaEscopoComprehensionBR(){if(!escopos.empty())escopos.pop_back();}
                        } guardaEscopo{escopos};
                        definirVariavel(no->nome, item);
                        bool incluir = true;
                        if (no->filhos.size() >= 3 && no->filhos[2]) {
                            try {
                                const NoAST* condicao=no->filhos[2].get();
                                if(condicao->tipo==NO_SE && !condicao->filhos.empty())
                                    incluir=executarNo(condicao->filhos[0].get()).paraBooleano();
                                else incluir=executarNo(no->filhos[2].get()).paraBooleano();
                            } catch (...) { incluir = false; }
                        }
                        if (incluir) lista.lista.push_back(executarNo(no->filhos[0].get()));
                    }
                }
                return lista;
            }
            case NO_REGISTRO_LITERAL: {
                auto reg = Valor::criarRegistro();
                for (auto& f : no->filhos) {
                    if (f->filhos.empty()) reg.registro.definir(f->nome, Valor::criarNulo());
                    else reg.registro.definir(f->nome, executarNo(f->filhos[0].get()));
                }
                return reg;
            }
            case NO_ACESSO_PROPRIEDADE: {
                auto obj = executarNo(no->filhos[0].get());
                std::string prop = no->valTexto;
                if (obj.tipo == VAL_REGISTRO) {
                    auto it = obj.registro.find(prop);
                    return it != obj.registro.end() ? it->second : Valor::criarNulo();
                }
                if (obj.tipo == VAL_INSTANCIA && obj.camposInstancia) {
                    auto it = obj.camposInstancia->find(prop);
                    if (it != obj.camposInstancia->end()) return it->second;
                    if (obj.classe && obj.classe->metodos.count(prop)) return Valor::criarFuncao(obj.classe->metodos.at(prop));
                    return Valor::criarNulo();
                }
                if (obj.tipo == VAL_LISTA || obj.tipo == VAL_TUPLA) {
                    if (prop == "tamanho" || prop == "comprimento")
                        return Valor::criarInteiro(static_cast<int64_t>(obj.lista.size()));
                    if (obj.tipo == VAL_TUPLA && prop == "vazio")
                        return Valor::criarBooleano(obj.lista.empty());
                    try { return obj.lista[std::stoi(prop)]; } catch (...) { return Valor::criarNulo(); }
                }
                if (obj.tipo == VAL_CONJUNTO) {
                    if (prop == "tamanho" || prop == "comprimento")
                        return Valor::criarInteiro(static_cast<int64_t>(obj.lista.size()));
                    if (prop == "vazio") return Valor::criarBooleano(obj.lista.empty());
                }
                if (obj.tipo == VAL_MAPA) {
                    if (prop == "tamanho" || prop == "comprimento")
                        return Valor::criarInteiro(static_cast<int64_t>(obj.lista.size() / 2));
                    if (prop == "vazio") return Valor::criarBooleano(obj.lista.empty());
                }
                if (obj.tipo == VAL_TEXTO) {
                    if (prop == "tamanho" || prop == "comprimento")
                        return Valor::criarInteiro(quantidadeGrafemasUTF8BR(obj.texto, no->linha));
                    if (prop == "pontos_codigo")
                        return Valor::criarInteiro(quantidadePontosCodigoUTF8BR(obj.texto, no->linha));
                    if (prop == "bytes")
                        return Valor::criarInteiro(static_cast<int64_t>(obj.texto.size()));
                    if (prop == "vazio")
                        return Valor::criarBooleano(obj.texto.empty());
                }
                if (obj.tipo == VAL_MODULO && obj.modulo) {
                    auto it = obj.modulo->exportacoes.find(prop);
                    if (it != obj.modulo->exportacoes.end()) return it->second;
                }
                throw ErroRuntime("Propriedade '" + prop + "' não encontrada", no->linha, no->coluna);
            }
            case NO_ACESSO_INDICE: {
                auto obj = executarNo(no->filhos[0].get());
                auto idx = executarNo(no->filhos[1].get());
                if (obj.tipo == VAL_MAPA) return obterMapaBR(obj, idx);
                int i = (int)idx.paraNumero();
                if (obj.tipo == VAL_LISTA || obj.tipo == VAL_TUPLA) {
                    if (i < 0 || i >= (int)obj.lista.size())
                        throw ErroRuntime(obj.tipo == VAL_TUPLA ? "Índice fora da tupla" : "Índice fora da lista", no->linha, no->coluna);
                    return obj.lista[static_cast<size_t>(i)];
                }
                if (obj.tipo == VAL_TEXTO)
                    return acessarIndiceTextoUTF8BR(obj, idx, no->linha);
                return Valor::criarNulo();
            }
            case NO_ACESSO_FATIA: {
                if (no->filhos.size() != 4)
                    throw ErroRuntime("Fatia incompleta", no->linha, no->coluna);
                Valor objeto = executarNo(no->filhos[0].get());
                Valor inicio = executarNo(no->filhos[1].get());
                Valor fim = executarNo(no->filhos[2].get());
                Valor passo = executarNo(no->filhos[3].get());
                return fatiarValorBR(objeto, inicio, fim, passo, no->linha);
            }
            case NO_CHAMADA_FUNCAO: {
                if (no->nome == "__parenteses__") {
                    NoAST* callee = no->filhos[0].get();
                    std::vector<Valor> args;
                    for (size_t i = 1; i < no->filhos.size(); i++) args.push_back(executarNo(no->filhos[i].get()));
                    if (callee->tipo == NO_ACESSO_PROPRIEDADE && !callee->filhos.empty()) {
                        auto receptor = executarNo(callee->filhos[0].get());
                        Valor resultado=chamarMetodoObjeto(receptor, callee->valTexto, args, no->linha);
                        if(callee->filhos[0]->tipo==NO_IDENTIFICADOR&&
                           (receptor.tipo==VAL_LISTA || receptor.tipo==VAL_CONJUNTO || receptor.tipo==VAL_MAPA))
                            atribuirVariavel(callee->filhos[0]->nome,receptor);
                        return resultado;
                    }
                    if (callee->tipo == NO_IDENTIFICADOR) {
                        for (auto it = escopos.rbegin(); it != escopos.rend(); ++it) {
                            auto encontrado = it->find(callee->nome);
                            if (encontrado == it->end()) continue;
                            const Valor& valorChamada = encontrado->second;
                            if (valorChamada.tipo == VAL_FUNCAO && valorChamada.funcao)
                                return executarCorpoFuncao(valorChamada.funcao, args, no->linha);
                            if (valorChamada.tipo == VAL_CLASSE && valorChamada.classe)
                                return instanciarClasse(valorChamada.classe, args, no->linha);
                            throw ErroRuntime("O valor informado não é uma função ou classe chamável", no->linha, no->coluna);
                        }
                        return chamarFuncao(callee->nome, args, no->linha);
                    }
                    auto valorChamada = executarNo(callee);
                    if (valorChamada.tipo == VAL_FUNCAO && valorChamada.funcao)
                        return executarCorpoFuncao(valorChamada.funcao, args, no->linha);
                    if (valorChamada.tipo == VAL_CLASSE && valorChamada.classe)
                        return instanciarClasse(valorChamada.classe, args, no->linha);
                    throw ErroRuntime("O valor informado não é uma função ou classe chamável", no->linha, no->coluna);
                }
                std::vector<Valor> args;
                for (auto& f : no->filhos) args.push_back(executarNo(f.get()));
                return chamarFuncao(no->nome, args, no->linha);
            }
            case NO_CHAMADA_METODO: {
                auto obj = executarNo(no->filhos[0].get());
                std::vector<Valor> args;
                for (size_t i = 1; i < no->filhos.size(); i++) args.push_back(executarNo(no->filhos[i].get()));
                Valor resultado=chamarMetodoObjeto(obj, no->nome, args, no->linha);
                if(no->filhos[0]->tipo==NO_IDENTIFICADOR&&
                   (obj.tipo==VAL_LISTA||obj.tipo==VAL_CONJUNTO||obj.tipo==VAL_MAPA))
                    atribuirVariavel(no->filhos[0]->nome,obj);
                return resultado;
            }
            case NO_LANCE: {
                std::string mensagem=no->filhos.empty()?"Erro lançado":executarNo(no->filhos[0].get()).paraTexto();
                throw ErroRuntime(mensagem,no->linha,no->coluna);
            }
            case NO_MOSTRE: {
                auto val = executarNo(no->filhos[0].get());
                std::cout << val.paraTexto() << std::endl;
                return Valor::criarNulo();
            }
            case NO_YIELD: {
                Valor val=no->filhos.empty()?Valor::criarNulo():executarNo(no->filhos[0].get());
                if(!pilhasGeradores.empty()) {
                    pilhasGeradores.back()->publicar(val);
                    return Valor::criarNulo();
                }
                return val;
            }
            case NO_PARE:
                if (profundidadeLacos <= 0)
                    throw ErroRuntime("'interrompa' só pode ser usado dentro de um laço", no->linha, no->coluna);
                throw InterromperBR{};
            case NO_PROSSIGA:
                if (profundidadeLacos <= 0)
                    throw ErroRuntime("'prossiga' só pode ser usado dentro de um laço", no->linha, no->coluna);
                throw ProsseguirBR{};
            case NO_DEVOLVA: {
                // O sinal de retorno sobe até executarCorpoFuncao. Se não houver
                // função/tarefa para consumi-lo, VMBR::executar rejeita o retorno
                // no limite do programa. Não dependa do contador para esta regra.
                Valor valor = no->filhos.empty() ? Valor::criarNulo() : executarNo(no->filhos[0].get());
                throw RetornoBR(valor);
            }
            case NO_SALVE: {
                auto val = executarNo(no->filhos[0].get());
                bancoDados.push_back(val);
                std::cout << "[Banco de Dados BR] Registro salvo: " << val.paraTexto() << std::endl;
                return Valor::criarNulo();
            }
            case NO_REMOVA: {
                auto val = executarNo(no->filhos[0].get());
                for (auto it = bancoDados.begin(); it != bancoDados.end(); ++it) {
                    if (it->paraTexto() == val.paraTexto()) { bancoDados.erase(it); break; }
                }
                return Valor::criarNulo();
            }
            case NO_SE: {
                if (executarNo(no->filhos[0].get()).paraBooleano())
                    return executarNo(no->filhos[1].get());
                return no->filhos.size() > 2 && no->filhos[2]
                    ? executarNo(no->filhos[2].get())
                    : Valor::criarNulo();
            }
            case NO_ENQUANTO: {
                Valor resultado;
                while (executarNo(no->filhos[0].get()).paraBooleano()) {
                    try {
                        GuardaNivelLacoBR guardaLaco(profundidadeLacos);
                        resultado = executarBloco(no->filhos[1].get());
                    } catch (const ProsseguirBR&) {
                        continue;
                    } catch (const InterromperBR&) {
                        break;
                    }
                }
                return resultado;
            }
            case NO_PARA_CADA: {
                auto colecao = executarNo(no->filhos[0].get());
                Valor resultado;
                auto executarItem = [&](const Valor& item) {
                    try {
                        GuardaNivelLacoBR guardaLaco(profundidadeLacos);
                        GuardaPilhaEscoposBR guardaEscopos(escopos);
                        escopos.push_back({});
                        definirVariavel(no->nome, item);
                        resultado = executarBloco(no->filhos[1].get());
                        return 0;
                    } catch (const ProsseguirBR&) { return 1; }
                      catch (const InterromperBR&) { return 2; }
                };
                if (colecao.tipo == VAL_LISTA || colecao.tipo == VAL_TUPLA ||
                    colecao.tipo == VAL_CONJUNTO) {
                    for (const auto& item : colecao.lista)
                        if (executarItem(item) == 2) break;
                } else if (colecao.tipo == VAL_MAPA) {
                    for (size_t i = 0; i + 1 < colecao.lista.size(); i += 2)
                        if (executarItem(colecao.lista[i]) == 2) break;
                } else if (colecao.tipo == VAL_TEXTO) {
                    const auto limites = limitesGrafemasUTF8BR(colecao.texto, no->linha);
                    for (size_t i = 0; i + 1 < limites.size(); ++i) {
                        const auto item = Valor::criarTexto(
                            colecao.texto.substr(limites[i], limites[i+1] - limites[i]));
                        if (executarItem(item) == 2) break;
                    }
                } else if (colecao.tipo == VAL_GERADOR && colecao.gerador) {
                    Valor item;
                    while (colecao.gerador->proximo(item))
                        if (executarItem(item) == 2) break;
                } else {
                    throw ErroRuntime("'para cada' exige uma lista, texto ou gerador", no->linha, no->coluna);
                }
                return resultado;
            }
            case NO_REPITA: {
                auto vezes = executarNo(no->filhos[0].get());
                int n = (int)vezes.paraNumero();
                for (int i = 0; i < n; i++) {
                    try {
                        GuardaNivelLacoBR guardaLaco(profundidadeLacos);
                        executarBloco(no->filhos[1].get());
                    } catch (const ProsseguirBR&) {
                        continue;
                    } catch (const InterromperBR&) {
                        break;
                    }
                }
                return Valor::criarNulo();
            }
            case NO_CONTE: {
                auto inicio = executarNo(no->filhos[0].get());
                auto fim = executarNo(no->filhos[1].get());
                Valor resultado;
                for (int i = (int)inicio.paraNumero(); i <= (int)fim.paraNumero(); i++) {
                    try {
                        GuardaNivelLacoBR guardaLaco(profundidadeLacos);
                        GuardaPilhaEscoposBR guardaEscopos(escopos);
                        escopos.push_back({});
                        definirVariavel(no->nome, Valor::criarInteiro(i));
                        resultado = executarBloco(no->filhos[2].get());
                    } catch (const ProsseguirBR&) {
                        continue;
                    } catch (const InterromperBR&) {
                        break;
                    }
                }
                return resultado;
            }
            case NO_ESCOLHA_CASO: {
                auto expr = executarNo(no->filhos[0].get());
                bool executou = false;
                for (size_t i = 1; i < no->filhos.size(); i++) {
                    auto caso = no->filhos[i].get();
                    if (caso->nome == "caso") {
                        auto valCaso = executarNo(caso->filhos[0].get());
                        if (expr.paraTexto() == valCaso.paraTexto()) {
                            for (size_t j = 1; j < caso->filhos.size(); j++) executarNo(caso->filhos[j].get());
                            executou = true; break;
                        }
                    } else if (caso->nome == "padrao" && !executou) {
                        for (auto& f : caso->filhos) executarNo(f.get());
                        executou = true; break;
                    }
                }
                return Valor::criarNulo();
            }
            case NO_TENTE_CAPTURE: {
                auto executarCaptura = [&](const std::string& mensagem) -> Valor {
                    if (no->filhos.size() < 2)
                        throw ErroRuntime(mensagem, no->linha, no->coluna);
                    GuardaPilhaEscoposBR guarda(escopos);
                    escopos.emplace_back();
                    definirVariavel(no->nome, Valor::criarTexto(mensagem));
                    return executarBloco(no->filhos[1].get());
                };
                try {
                    return executarBloco(no->filhos[0].get());
                } catch (const ErroRuntime& e) {
                    return executarCaptura(e.mensagem);
                } catch (const std::exception& e) {
                    return executarCaptura(e.what());
                }
            }
            case NO_ESPERE: {
                if (no->filhos.empty())
                    throw ErroRuntime("A instrução 'espere' exige uma condição", no->linha, no->coluna);
                auto condicao = executarNo(no->filhos[0].get());
                if (no->filhos.size() > 1) {
                    const auto esperado = executarNo(no->filhos[1].get());
                    if (condicao.paraTexto() != esperado.paraTexto())
                        throw ErroRuntime("A comparação de 'espere' falhou: esperado " +
                            esperado.paraTexto() + ", recebido " + condicao.paraTexto(), no->linha, no->coluna);
                } else if (!condicao.paraBooleano()) {
                    throw ErroRuntime("Falha na asserção 'espere'", no->linha, no->coluna);
                }
                return condicao;
            }
            case NO_AGUARDE: {
                auto aguardado = executarNo(no->filhos[0].get());
                if (aguardado.tipo == VAL_TAREFA && aguardado.tarefa) {
                    if (!aguardado.tarefa->futuro.valid())
                        throw ErroRuntime("Tarefa inválida ou já consumida", no->linha, no->coluna);
                    return aguardado.tarefa->futuro.get();
                }
                return aguardado;
            }
            case NO_IA_PERGUNTE: return chamarServicoNativo("IA", "PERGUNTAR", {executarNo(no->filhos[0].get())});
            case NO_DECORATOR: {
                // Executar a função decorada
                auto funcNo = no->filhos[0].get();
                if (funcNo->tipo == NO_FUNCAO) {
                    auto fn = std::make_shared<FuncaoBR>(funcNo->nome);
                    for (auto& f : funcNo->filhos) if (f->tipo == NO_IDENTIFICADOR) fn->parametros.push_back(f->nome);
                    fn->corpoAST = funcNo;
                    auto funcVal = Valor::criarFuncao(fn);
                    
                    // Buscar o decorator
                    Valor decoradorVal;
                    for (auto it = escopos.rbegin(); it != escopos.rend(); ++it) {
                        auto encontrado = it->find(no->nome);
                        if (encontrado != it->end()) { decoradorVal = encontrado->second; break; }
                    }
                    
                    if (decoradorVal.tipo == VAL_FUNCAO && decoradorVal.funcao) {
                        // Aplicar decorator: decorador(original)
                        std::vector<Valor> args = {funcVal};
                        Valor resultado = chamarFuncao(no->nome, args, no->linha);
                        if (resultado.tipo == VAL_FUNCAO) {
                            definirVariavel(funcNo->nome, resultado);
                            return resultado;
                        }
                    }
                    
                    // Se não encontrou decorator, retorna função original
                    definirVariavel(funcNo->nome, funcVal);
                    return funcVal;
                }
                return Valor::criarNulo();
            }
            case NO_FUNCAO: case NO_TAREFA: {
                auto fn = std::make_shared<FuncaoBR>(no->nome);
                fn->eTarefa = (no->tipo == NO_TAREFA);
                if (ambienteLexicoAtivo) {
                    *ambienteLexicoAtivo = escopos;
                    fn->ambienteCapturado = ambienteLexicoAtivo;
                }
                fn->eGeradora = ASTContemYield(no);
                for (auto& f : no->filhos) if (f->tipo == NO_IDENTIFICADOR) fn->parametros.push_back(f->nome);
                fn->corpoAST = no;
                definirVariavel(no->nome, Valor::criarFuncao(fn));
                if (ambienteLexicoAtivo) *ambienteLexicoAtivo = escopos;
                GerenciadorMemoriaBR::registrar(fn);
                return Valor::criarNulo();
            }
            case NO_CONTRATO:
                return Valor::criarNulo();
            case NO_CLASSE: {
                auto cls = std::make_shared<ClasseBR>(no->nome);
                cls->classeMae = no->valTexto;
                if (!cls->classeMae.empty()) {
                    Valor pai;
                    for (auto it = escopos.rbegin(); it != escopos.rend(); ++it) {
                        auto encontrado = it->find(cls->classeMae);
                        if (encontrado != it->end()) { pai = encontrado->second; break; }
                    }
                    if (pai.tipo != VAL_CLASSE || !pai.classe)
                        throw ErroRuntime("Classe base '" + cls->classeMae + "' não encontrada", no->linha, no->coluna);
                    cls->campos = pai.classe->campos;
                    cls->metodos = pai.classe->metodos;
                }
                for (auto& f : no->filhos) {
                    if (f->tipo == NO_IDENTIFICADOR) cls->campos.push_back(f->nome);
                    if (f->tipo == NO_FUNCAO || f->tipo == NO_TAREFA) {
                        auto fn = std::make_shared<FuncaoBR>(f->nome);
                        fn->eTarefa = (f->tipo == NO_TAREFA);
                        fn->eGeradora = ASTContemYield(f.get());
                        for (auto& p : f->filhos) if (p->tipo == NO_IDENTIFICADOR) fn->parametros.push_back(p->nome);
                        fn->corpoAST = f.get();
                        cls->metodos[f->nome] = fn;
                    }
                }
                definirVariavel(no->nome, Valor::criarClasse(cls));
                return Valor::criarNulo();
            }
            case NO_IMPORTAR: {
                if(no->operador!="seletivo")return importarModulo(no->valTexto,no->nome);
                const std::string oculto="$br_import_seletivo_"+std::to_string(no->linha)+"_"+no->valTexto;
                (void)importarModulo(no->valTexto,oculto);
                std::shared_ptr<ModuloBR> modulo;
                for(auto it=escopos.rbegin();it!=escopos.rend();++it) {
                    auto valor=it->find(oculto);
                    if(valor!=it->end()&&valor->second.tipo==VAL_MODULO) {modulo=valor->second.modulo;break;}
                }
                if(!modulo)throw ErroRuntime("Não foi possível carregar módulo seletivo '"+no->valTexto+"'",no->linha,no->coluna);
                for(const auto& simbolo:no->filhos)if(simbolo) {
                    auto exportado=modulo->exportacoes.find(simbolo->nome);
                    if(exportado==modulo->exportacoes.end()) {
                        // Contratos são símbolos apenas de compilação. Eles são
                        // exportados pelo grafo semântico, mas não criam valores
                        // nem bindings no ambiente da VM.
                        bool contratoCompilacao=false;
                        if(modulo->arvore) for(const auto& declaracao:modulo->arvore->filhos)
                            if(declaracao && declaracao->tipo==NO_CONTRATO &&
                               declaracao->nome==simbolo->nome) {
                                contratoCompilacao=true;
                                break;
                            }
                        if(contratoCompilacao) continue;
                        throw ErroRuntime("Símbolo '"+simbolo->nome+"' não exportado pelo módulo '"+no->valTexto+"'",simbolo->linha,simbolo->coluna);
                    }
                    definirVariavel(simbolo->valTexto.empty()?simbolo->nome:simbolo->valTexto,exportado->second);
                }
                return Valor::criarNulo();
            }
            case NO_CONTEXT_MANAGER: {
                auto recurso = executarNo(no->filhos[0].get());
                Valor valorContexto = recurso;
                if (temMetodo(recurso, "entrar")) {
                    auto entrada = chamarMetodoObjeto(recurso, "entrar", std::vector<Valor>{}, no->linha);
                    if (entrada.tipo != VAL_NULO) valorContexto = entrada;
                }
                definirVariavel(no->nome, valorContexto);
                try {
                    auto resultado = executarBloco(no->filhos[1].get());
                    if (temMetodo(recurso, "sair"))
                        chamarMetodoObjeto(recurso, "sair", std::vector<Valor>{}, no->linha);
                    return resultado;
                } catch (...) {
                    auto erroOriginal = std::current_exception();
                    if (temMetodo(recurso, "sair")) {
                        try { chamarMetodoObjeto(recurso, "sair", std::vector<Valor>{}, no->linha); }
                        catch (...) { /* preserva a falha original do bloco */ }
                    }
                    std::rethrow_exception(erroOriginal);
                }
            }
            case NO_EXECUTE_PARALELO: {
                std::vector<std::future<Valor>> futuros;
                std::vector<std::map<std::string, Valor>> ambiente = escopos;
                auto cacheModulos = modulos;
                const std::string base = diretorioBase;
                for (auto& instrucao : no->filhos[0]->filhos) {
                    NoAST* instrucaoPtr = instrucao.get();
                    futuros.push_back(std::async(std::launch::async,
                        [instrucaoPtr, ambiente, cacheModulos, base]() mutable {
                            GuardaTrabalhadorBR guardaTrabalhador;
                            VMBR trabalhador(base);
                            trabalhador.escopos = ambiente;
                            trabalhador.modulos = cacheModulos;
                            trabalhador.profundidadeLacos = 0;
                            return trabalhador.executarNo(instrucaoPtr);
                        }));
                }
                auto resultados = Valor::criarLista();
                for (auto& futuro : futuros) resultados.lista.push_back(futuro.get());
                return resultados;
            }
            case NO_EXPRESSAO_STMT: return no->filhos.empty() ? Valor::criarNulo() : executarNo(no->filhos[0].get());
            case NO_BLOCO: return executarBloco(no);
            case NO_PROGRAMA: { Valor r; for (auto& f : no->filhos) r = executarNo(f.get()); return r; }
            default: return Valor::criarNulo();
        }
    }
    
    Valor executarBloco(NoAST* no) {
        if (!no) return Valor::criarNulo();
        GuardaPilhaEscoposBR guarda(escopos);
        escopos.emplace_back();
        Valor resultado;
        for (auto& f : no->filhos) resultado = executarNo(f.get());
        return resultado;
    }
    
    void definirVariavel(const std::string& nome, const Valor& val) {
        if (escopos.empty()) escopos.emplace_back();
        escopos.back()[nome] = val;
    }

    void atribuirVariavel(const std::string& nome, const Valor& val) {
        for (auto it=escopos.rbegin();it!=escopos.rend();++it) {
            auto existente=it->find(nome);
            if(existente!=it->end()){existente->second=val;return;}
        }
        definirVariavel(nome,val);
    }

    bool temMetodo(const Valor& objeto, const std::string& nome) const {
        return objeto.tipo == VAL_INSTANCIA && objeto.classe &&
               objeto.classe->metodos.find(nome) != objeto.classe->metodos.end();
    }

    Valor executarCorpoFuncao(std::shared_ptr<FuncaoBR> fn,
                              const std::vector<Valor>& argumentos, int linha,
                              const Valor* receptor = nullptr, bool executarTarefaSincrona = false,
                              GeradorBR* geradorAtual = nullptr) {
        if (!fn || !fn->corpoAST)
            throw ErroRuntime("Função sem corpo executável", linha);
        if (callDepth >= MAX_CALL_DEPTH)
            throw ErroRuntime("Limite de profundidade de chamadas excedido", linha);
        if (argumentos.size() != fn->parametros.size()) {
            throw ErroRuntime("Função '" + fn->nome + "' esperava " +
                std::to_string(fn->parametros.size()) + " argumento(s), recebeu " +
                std::to_string(argumentos.size()), linha);
        }

        // Nenhuma instrução do corpo é executada até o primeiro pedido de item.
        // O contexto é compartilhado entre produtor e rastreador: as capturas
        // existem uma única vez e podem ser enumeradas sem contagem duplicada.
        if (fn->eGeradora && !geradorAtual) {
            auto contexto = std::make_shared<ContextoExecucaoAssincronaBR>();
            contexto->funcao = Valor::criarFuncao(fn);
            contexto->argumentos = argumentos;
            contexto->captura = fn->ambienteCapturado;
            if (!contexto->captura) contexto->ambiente = escopos;
            contexto->modulos = modulos;
            contexto->diretorioBase = diretorioBase;
            contexto->linha = linha;
            if (receptor) contexto->receptor = *receptor;

            auto gerador = std::make_shared<GeradorBR>();
            gerador->rastrearCapturas = [contexto](const CallbackValorRastreadoBR& callback) {
                contexto->percorrer(callback);
            };
            gerador->produtor = [contexto](GeradorBR* estado) mutable {
                GuardaTrabalhadorBR guardaTrabalhador;
                auto fnCapturada = contexto->funcao.funcao;
                VMBR trabalhador(contexto->diretorioBase);
                trabalhador.escopos = contexto->captura ? *contexto->captura : contexto->ambiente;
                trabalhador.ambienteLexicoAtivo = contexto->captura;
                trabalhador.modulos = contexto->modulos;
                (void)trabalhador.executarCorpoFuncao(fnCapturada, contexto->argumentos,
                    contexto->linha, contexto->receptor ? &(*contexto->receptor) : nullptr,
                    true, estado);
            };
            return Valor::criarGerador(std::move(gerador));
        }

        if (fn->eTarefa && !executarTarefaSincrona) {
            auto contexto = std::make_shared<ContextoExecucaoAssincronaBR>();
            contexto->funcao = Valor::criarFuncao(fn);
            contexto->argumentos = argumentos;
            contexto->captura = fn->ambienteCapturado;
            if (!contexto->captura) contexto->ambiente = escopos;
            contexto->modulos = modulos;
            contexto->diretorioBase = diretorioBase;
            contexto->linha = linha;
            if (receptor) contexto->receptor = *receptor;

            auto tarefa = std::make_shared<TarefaBR>();
            tarefa->rastrearCapturas = [contexto](const CallbackValorRastreadoBR& callback) {
                contexto->percorrer(callback);
            };
            tarefa->futuro = std::async(std::launch::async, [contexto]() mutable {
                GuardaTrabalhadorBR guardaTrabalhador;
                auto fnCapturada = contexto->funcao.funcao;
                VMBR trabalhador(contexto->diretorioBase);
                trabalhador.escopos = contexto->captura ? *contexto->captura : contexto->ambiente;
                trabalhador.ambienteLexicoAtivo = contexto->captura;
                trabalhador.modulos = contexto->modulos;
                return trabalhador.executarCorpoFuncao(fnCapturada, contexto->argumentos,
                    contexto->linha, contexto->receptor ? &(*contexto->receptor) : nullptr, true);
            }).share();
            return Valor::criarTarefa(tarefa);
        }

        GuardaProfundidadeChamadaBR guardaChamada(callDepth);
        GuardaPilhaValoresBR guardaReceptores(pilhaReceptores);
        if (receptor) pilhaReceptores.push_back(*receptor);
        auto ambienteAtivoAnterior = ambienteLexicoAtivo;
        const bool jaNoAmbienteCapturado = fn->ambienteCapturado &&
            fn->ambienteCapturado == ambienteLexicoAtivo;
        const auto escoposAnteriores = escopos;
        const bool restaurarEscoposChamador = fn->ambienteCapturado && !jaNoAmbienteCapturado;
        if (restaurarEscoposChamador) escopos = *fn->ambienteCapturado;
        const size_t quantidadeEscoposCapturados = fn->ambienteCapturado ? escopos.size() : 0;
        struct GuardaAmbienteChamadorBR {
            std::vector<std::map<std::string, Valor>>& atual;
            const std::vector<std::map<std::string, Valor>>& anterior;
            bool restaurar;
            ~GuardaAmbienteChamadorBR() { if (restaurar) atual = anterior; }
        } guardaAmbienteChamador{escopos, escoposAnteriores, restaurarEscoposChamador};
        GuardaPilhaEscoposBR guardaEscopos(escopos);
        GuardaProfundidadeLacosBR guardaLacos(profundidadeLacos);
        if (auto modulo = fn->modulo.lock()) escopos.push_back(modulo->ambiente);
        escopos.emplace_back();
        if (receptor) definirVariavel("isto", *receptor);
        for (size_t i = 0; i < fn->parametros.size(); ++i)
            definirVariavel(fn->parametros[i], argumentos[i]);
        auto ambienteDaAtivacao = std::make_shared<std::vector<std::map<std::string, Valor>>>(escopos);
        ambienteLexicoAtivo = ambienteDaAtivacao;
        struct GuardaAmbienteAtivoBR {
            std::shared_ptr<std::vector<std::map<std::string, Valor>>>& atual;
            std::shared_ptr<std::vector<std::map<std::string, Valor>>> anterior;
            ~GuardaAmbienteAtivoBR() { atual = std::move(anterior); }
        } guardaAmbienteAtivo{ambienteLexicoAtivo, ambienteAtivoAnterior};

        if (geradorAtual) pilhasGeradores.push_back(geradorAtual);
        struct GuardaGeradorBR {
            std::vector<GeradorBR*>& pilha; bool ativo;
            ~GuardaGeradorBR(){if(ativo&&!pilha.empty())pilha.pop_back();}
        } guardaGerador{pilhasGeradores,geradorAtual != nullptr};

        Valor resultado;
        NoAST* corpo = fn->corpoAST;
        try {
            for (size_t i = 0; i < corpo->propriedades.size(); ++i) {
                auto it = corpo->propriedades.find(std::to_string(i));
                if (it != corpo->propriedades.end() && it->second)
                    resultado = executarNo(it->second.get());
            }
            for (auto& instrucao : corpo->filhos) {
                if (instrucao->tipo != NO_IDENTIFICADOR)
                    resultado = executarNo(instrucao.get());
            }
        } catch (const RetornoBR& retorno) {
            resultado = retorno.valor;
        }
        *ambienteDaAtivacao = escopos;
        if (fn->ambienteCapturado) {
            auto& ambientePai = *fn->ambienteCapturado;
            const size_t quantidade = std::min(quantidadeEscoposCapturados,
                std::min(ambientePai.size(), escopos.size()));
            for (size_t i = 0; i < quantidade; ++i) ambientePai[i] = escopos[i];
        }
        return resultado;
    }

    Valor instanciarClasse(const std::shared_ptr<ClasseBR>& classe,
                           const std::vector<Valor>& argumentos, int linha) {
        if (!classe) throw ErroRuntime("Classe inválida", linha);
        Valor instancia = Valor::criarInstancia(classe);
        std::string construtor;
        if (classe->metodos.count("construtor")) construtor = "construtor";
        else if (classe->metodos.count("inicializar")) construtor = "inicializar";
        else if (classe->metodos.count("__init__")) construtor = "__init__";
        if (!construtor.empty()) {
            chamarMetodoObjeto(instancia, construtor, argumentos, linha);
        } else if (!argumentos.empty()) {
            throw ErroRuntime("A classe '" + classe->nome + "' não possui construtor que aceite argumentos", linha);
        }
        return instancia;
    }
    
    Valor chamarFuncao(const std::string& nome, std::vector<Valor>& args, int linha) {
        if (nome == "coletar_lixo" && args.empty())
            return Valor::criarInteiro(static_cast<int64_t>(GerenciadorMemoriaBR::coletarFuncoesInterpretadas()));
        Valor resultadoSQLite;
        if(chamarBuiltinSQLite(nome,args,resultadoSQLite)) return resultadoSQLite;

        auto comoSequencia = [&](const Valor& valor, const std::string& nomeTipo) -> std::vector<Valor> {
            if (valor.tipo == VAL_LISTA || valor.tipo == VAL_TUPLA || valor.tipo == VAL_CONJUNTO)
                return std::vector<Valor>(valor.lista.begin(), valor.lista.end());
            if (valor.tipo == VAL_MAPA) {
                std::vector<Valor> chaves;
                for (size_t i = 0; i + 1 < valor.lista.size(); i += 2) chaves.push_back(valor.lista[i]);
                return chaves;
            }
            throw ErroRuntime("'" + nomeTipo + "' exige uma lista, tupla, conjunto ou mapa", linha);
        };
        if (nome == "tupla" || nome == "criar_tupla" || nome == "para_tupla") {
            std::vector<Valor> valores;
            if (args.size() == 1 && (nome == "para_tupla" ||
                args[0].tipo == VAL_LISTA || args[0].tipo == VAL_TUPLA || args[0].tipo == VAL_CONJUNTO))
                valores = comoSequencia(args[0], nome);
            else valores = args;
            return criarTuplaDeValoresBR(valores);
        }
        if (nome == "conjunto" || nome == "criar_conjunto" || nome == "para_conjunto") {
            std::vector<Valor> valores;
            if (args.size() == 1 && (nome == "para_conjunto" ||
                args[0].tipo == VAL_LISTA || args[0].tipo == VAL_TUPLA || args[0].tipo == VAL_CONJUNTO))
                valores = comoSequencia(args[0], nome);
            else valores = args;
            return criarConjuntoDeValoresBR(valores);
        }
        if (nome == "mapa" || nome == "criar_mapa") {
            if (args.size() % 2 != 0)
                throw ErroRuntime("'mapa' exige pares de chave e valor", linha);
            if (args.size() > 200000) throw ErroRuntime("Mapa excede o limite de entradas", linha);
            Valor mapa = Valor::criarMapa();
            for (size_t i = 0; i < args.size(); i += 2)
                definirMapaBR(mapa, args[i], args[i + 1]);
            return mapa;
        }
        if (nome == "para_mapa" && args.size() == 1) {
            if (args[0].tipo == VAL_MAPA) return args[0];
            if (args[0].tipo == VAL_REGISTRO) {
                Valor mapa = Valor::criarMapa();
                for (const auto& item : args[0].registro)
                    definirMapaBR(mapa, Valor::criarTexto(item.first), item.second);
                return mapa;
            }
            throw ErroRuntime("'para_mapa' exige um registro ou mapa", linha);
        }
        if (nome == "para_lista" && args.size() == 1) {
            if (args[0].tipo == VAL_LISTA) return args[0];
            if (args[0].tipo == VAL_TUPLA || args[0].tipo == VAL_CONJUNTO) {
                Valor lista = Valor::criarLista();
                for (const auto& item : args[0].lista) lista.lista.push_back(item);
                return lista;
            }
            if (args[0].tipo == VAL_MAPA) {
                Valor lista = Valor::criarLista();
                for (size_t i = 0; i + 1 < args[0].lista.size(); i += 2)
                    lista.lista.push_back(args[0].lista[i]);
                return lista;
            }
            throw ErroRuntime("'para_lista' exige uma lista, tupla, conjunto ou mapa", linha);
        }

        // ==== GUI nativa ====
        if (nome == "gui_criar_janela" && args.size() == 3)
            return Valor::criarBooleano(obterServicoGUIBR().criarJanela(
                args[0].paraTexto(), static_cast<int>(args[1].paraNumero()),
                static_cast<int>(args[2].paraNumero())));
        if (nome == "gui_adicionar_botao" && (args.size() == 4 || args.size() == 5)) {
            std::function<void()> acao;
            if (args.size() == 5) {
                if (args[4].tipo != VAL_TEXTO)
                    throw ErroRuntime("O evento do botão deve ser informado pelo nome da função", linha);
                std::shared_ptr<FuncaoBR> manipulador;
                for (auto escopo = escopos.rbegin(); escopo != escopos.rend() && !manipulador; ++escopo) {
                    auto encontrado = escopo->find(args[4].texto);
                    if (encontrado != escopo->end() && encontrado->second.tipo == VAL_FUNCAO)
                        manipulador = encontrado->second.funcao;
                }
                if (!manipulador || !manipulador->corpoAST)
                    throw ErroRuntime("Função de evento '" + args[4].texto + "' não encontrada", linha);
                if (!manipulador->parametros.empty())
                    throw ErroRuntime("A função de evento do botão não pode exigir parâmetros", linha);
                const auto ambienteClique = escopos;
                const auto modulosClique = modulos;
                const std::string baseClique = diretorioBase;
                acao = [manipulador, ambienteClique, modulosClique, baseClique]() {
                    GuardaTrabalhadorBR guardaTrabalhador;
                    VMBR trabalhador(baseClique);
                    trabalhador.escopos = ambienteClique;
                    trabalhador.modulos = modulosClique;
                    (void)trabalhador.executarCorpoFuncao(manipulador, {}, 0);
                };
            }
            return Valor::criarBooleano(obterServicoGUIBR().adicionarBotao(
                args[0].paraTexto(), args[1].paraTexto(),
                static_cast<int>(args[2].paraNumero()),
                static_cast<int>(args[3].paraNumero()), std::move(acao)));
        }
        if (nome == "gui_adicionar_campo" && (args.size() == 4 || args.size() == 5))
            return Valor::criarBooleano(obterServicoGUIBR().adicionarCampo(
                args[0].paraTexto(), args[1].paraTexto(),
                static_cast<int>(args[2].paraNumero()),
                static_cast<int>(args[3].paraNumero()),
                args.size() == 5 ? static_cast<int>(args[4].paraNumero()) : 200));
        if (nome == "gui_adicionar_rotulo" && args.size() == 4)
            return Valor::criarBooleano(obterServicoGUIBR().adicionarRotulo(
                args[0].paraTexto(), args[1].paraTexto(),
                static_cast<int>(args[2].paraNumero()),
                static_cast<int>(args[3].paraNumero())));
        if (nome == "gui_obter_valor_campo" && args.size() == 1)
            return Valor::criarTexto(obterServicoGUIBR().obterValorCampo(args[0].paraTexto()));
        if (nome == "gui_definir_valor_campo" && args.size() == 2)
            return Valor::criarBooleano(obterServicoGUIBR().definirValorCampo(
                args[0].paraTexto(), args[1].paraTexto()));
        if (nome == "gui_acionar_botao" && args.size() == 1)
            return Valor::criarBooleano(obterServicoGUIBR().acionarBotao(args[0].paraTexto()));
        if (nome == "gui_esta_visivel" && args.empty())
            return Valor::criarBooleano(obterServicoGUIBR().estaVisivel());
        if (nome == "gui_mostrar" && args.empty()) {
            obterServicoGUIBR().mostrar();
            return Valor::criarNulo();
        }
        if (nome == "gui_fechar" && args.empty()) {
            obterServicoGUIBR().fechar();
            return Valor::criarBooleano(true);
        }

        if (nome == "leia_arquivo" && args.size() >= 1) return Valor::criarTexto(ServicoArquivo::ler(args[0].paraTexto()));
        if (nome == "tipo_de" && args.size() >= 1) {
            static const std::map<TipoValor, std::string> nomes = {
                {VAL_INTEIRO, "inteiro"}, {VAL_DECIMAL, "decimal"}, {VAL_TEXTO, "texto"},
                {VAL_BOOLEANO, "booleano"}, {VAL_NULO, "nulo"}, {VAL_LISTA, "lista"},
                {VAL_TUPLA, "tupla"}, {VAL_CONJUNTO, "conjunto"}, {VAL_MAPA, "mapa"}, {VAL_REGISTRO, "registro"}, {VAL_FUNCAO, "funcao"}, {VAL_CLASSE, "classe"},
                {VAL_MODULO, "modulo"}, {VAL_INSTANCIA, "instancia"}, {VAL_TAREFA, "tarefa"},
                {VAL_GERADOR, "gerador"}, {VAL_CLOSURE_BC, "funcao"}
            };
            auto it = nomes.find(args[0].tipo);
            return Valor::criarTexto(it != nomes.end() ? it->second : "desconhecido");
        }
        if (nome == "para_inteiro") return Valor::criarInteiro((int64_t)args[0].paraNumero());
        if (nome == "para_decimal") return Valor::criarDecimal(args[0].paraNumero());
        if (nome == "tamanho_lista") return Valor::criarInteiro((int64_t)args[0].lista.size());
        if (nome == "texto_contem" && args.size() >= 2) return Valor::criarBooleano(args[0].paraTexto().find(args[1].paraTexto()) != std::string::npos);
        if (nome == "texto_substituir" && args.size() >= 3) {
            std::string txt = args[0].paraTexto(), antigo = args[1].paraTexto(), novo = args[2].paraTexto();
            size_t pos = 0;
            while ((pos = txt.find(antigo, pos)) != std::string::npos) { txt.replace(pos, antigo.length(), novo); pos += novo.length(); }
            return Valor::criarTexto(txt);
        }
        if (nome == "acesse" && args.size() >= 1) {
            RespostaHTTP resp = ServicoRede::http_get(args[0].paraTexto());
            return resp.falhou ? Valor::criarTexto("[Erro] " + resp.erro) : Valor::criarTexto(resp.conteudo);
        }
        if (nome == "http_get" && args.size() == 1) {
            RespostaHTTP resp = ServicoRede::http_get(args[0].paraTexto());
            return resp.falhou ? Valor::criarTexto("[Erro] " + resp.erro) : Valor::criarTexto(resp.conteudo);
        }
        
        // ==== HTTP Server ====
        if (nome == "servico_http" && (args.size() == 1 || args.size() == 2)) {
            const int porta = static_cast<int>(args[0].paraNumero());
            const std::string endereco = args.size() == 2 ? args[1].paraTexto() : "127.0.0.1";
            return Valor::criarInteiro(ServicoRede::criar_servidor(porta, endereco));
        }
        if (nome == "servidor_rota" && args.size() == 4) {
            if (args[0].tipo != VAL_INTEIRO || args[1].tipo != VAL_TEXTO ||
                args[2].tipo != VAL_TEXTO)
                throw ErroRuntime("servidor_rota exige id, método, caminho e manipulador", linha);
            std::shared_ptr<FuncaoBR> handler;
            if (args[3].tipo == VAL_FUNCAO) handler = args[3].funcao;
            else if (args[3].tipo == VAL_TEXTO) {
                for (auto escopo = escopos.rbegin(); escopo != escopos.rend() && !handler; ++escopo) {
                    auto item = escopo->find(args[3].texto);
                    if (item != escopo->end() && item->second.tipo == VAL_FUNCAO)
                        handler = item->second.funcao;
                }
            }
            if (!handler || !handler->corpoAST)
                throw ErroRuntime("Manipulador HTTP deve ser uma função BR existente", linha);
            const int id = static_cast<int>(args[0].paraNumero());
            const std::string metodoHTTP = args[1].texto, caminhoHTTP = args[2].texto;
            const auto escoposHTTP = escopos;
            const auto modulosHTTP = modulos;
            const std::string baseHTTP = diretorioBase;
            const bool adicionada = ServicoRede::adicionar_rota(id, metodoHTTP, caminhoHTTP,
                [handler, escoposHTTP, modulosHTTP, baseHTTP](const RequisicaoHTTP& requisicao) {
                    VMBR trabalhador(baseHTTP);
                    trabalhador.escopos = escoposHTTP;
                    trabalhador.modulos = modulosHTTP;
                    const Valor argumento = requisicaoHTTPParaValor(requisicao);
                    const Valor retorno = trabalhador.executarCorpoFuncao(handler, {argumento}, 0);
                    return valorParaRespostaHTTP(retorno);
                });
            return Valor::criarBooleano(adicionada);
        }
        if (nome == "servidor_middleware" && args.size() == 2) {
            if (args[0].tipo != VAL_INTEIRO)
                throw ErroRuntime("servidor_middleware exige o identificador do servidor", linha);
            std::shared_ptr<FuncaoBR> manipulador;
            if (args[1].tipo == VAL_FUNCAO) manipulador = args[1].funcao;
            else if (args[1].tipo == VAL_TEXTO) {
                for (auto escopo = escopos.rbegin(); escopo != escopos.rend() && !manipulador; ++escopo) {
                    auto item = escopo->find(args[1].texto);
                    if (item != escopo->end() && item->second.tipo == VAL_FUNCAO)
                        manipulador = item->second.funcao;
                }
            }
            if (!manipulador || !manipulador->corpoAST)
                throw ErroRuntime("Middleware deve ser uma função BR existente", linha);

            const auto escoposHTTP = escopos;
            const auto modulosHTTP = modulos;
            const std::string baseHTTP = diretorioBase;
            const int id = static_cast<int>(args[0].paraNumero());
            const bool adicionada = ServicoRede::adicionar_middleware(id,
                [manipulador, escoposHTTP, modulosHTTP, baseHTTP](
                    const RequisicaoHTTP& requisicao, RespostaServidor& resposta) {
                    try {
                        VMBR trabalhador(baseHTTP);
                        trabalhador.escopos = escoposHTTP;
                        trabalhador.modulos = modulosHTTP;
                        const Valor argumento = requisicaoHTTPParaValor(requisicao);
                        const Valor retorno = trabalhador.executarCorpoFuncao(manipulador, {argumento}, 0);
                        return valorParaDecisaoMiddlewareHTTP(retorno, resposta);
                    } catch (const std::exception& erro) {
                        resposta = RespostaServidor::erroInterno();
                        resposta.conteudo = "Falha no middleware BR: " + std::string(erro.what());
                        return false;
                    } catch (...) {
                        resposta = RespostaServidor::erroInterno();
                        resposta.conteudo = "Falha desconhecida no middleware BR";
                        return false;
                    }
                });
            return Valor::criarBooleano(adicionada);
        }
        if (nome == "servidor_websocket" && args.size() == 3) {
            if (args[0].tipo != VAL_INTEIRO || args[1].tipo != VAL_TEXTO)
                throw ErroRuntime("servidor_websocket exige id, caminho e função", linha);
            std::shared_ptr<FuncaoBR> manipulador;
            if (args[2].tipo == VAL_FUNCAO) manipulador = args[2].funcao;
            else if (args[2].tipo == VAL_TEXTO) {
                for (auto escopo = escopos.rbegin(); escopo != escopos.rend() && !manipulador; ++escopo) {
                    auto item = escopo->find(args[2].texto);
                    if (item != escopo->end() && item->second.tipo == VAL_FUNCAO)
                        manipulador = item->second.funcao;
                }
            }
            if (!manipulador || !manipulador->corpoAST)
                throw ErroRuntime("Manipulador WebSocket deve ser uma função BR existente", linha);
            const int id = static_cast<int>(args[0].paraNumero());
            const std::string caminhoWs = args[1].texto;
            const auto escoposWs = escopos;
            const auto modulosWs = modulos;
            const std::string baseWs = diretorioBase;
            const bool adicionada = ServicoRede::adicionar_websocket(id, caminhoWs,
                [manipulador, escoposWs, modulosWs, baseWs](
                    const RequisicaoHTTP& requisicao, const std::string& mensagem) {
                    VMBR trabalhador(baseWs);
                    trabalhador.escopos = escoposWs;
                    trabalhador.modulos = modulosWs;
                    const Valor reqValor = requisicaoHTTPParaValor(requisicao);
                    const Valor retorno = trabalhador.executarCorpoFuncao(
                        manipulador, {reqValor, Valor::criarTexto(mensagem)}, 0);
                    return retorno.paraTexto();
                });
            return Valor::criarBooleano(adicionada);
        }
        if (nome == "servidor_iniciar" && args.size() == 1)
            return Valor::criarBooleano(ServicoRede::iniciar_servidor(static_cast<int>(args[0].paraNumero())));
        if (nome == "servidor_parar" && args.size() == 1)
            return Valor::criarBooleano(ServicoRede::parar_servidor(static_cast<int>(args[0].paraNumero())));
        if (nome == "servidor_rodando" && args.size() == 1)
            return Valor::criarBooleano(ServicoRede::servidor_rodando(static_cast<int>(args[0].paraNumero())));
        if (nome == "servidor_porta" && args.size() == 1)
            return Valor::criarInteiro(ServicoRede::porta_servidor(static_cast<int>(args[0].paraNumero())));
        if (nome == "servidor_parar_todos")
            return Valor::criarBooleano((ServicoRede::parar_todos_servidores(), true));
        if (nome == "websocket_conectar" && args.size() == 1)
            return Valor::criarInteiro(ServicoRede::websocket_conectar(args[0].paraTexto()));
        if (nome == "websocket_enviar" && args.size() == 2)
            return Valor::criarBooleano(ServicoRede::websocket_enviar(
                static_cast<int>(args[0].paraNumero()), args[1].paraTexto()));
        if (nome == "websocket_receber" && args.size() == 1)
            return Valor::criarTexto(ServicoRede::websocket_receber(static_cast<int>(args[0].paraNumero())));
        if (nome == "websocket_ping" && (args.size() == 1 || args.size() == 2))
            return Valor::criarBooleano(ServicoRede::websocket_ping(
                static_cast<int>(args[0].paraNumero()), args.size() == 2 ? args[1].paraTexto() : ""));
        if (nome == "websocket_fechar" && args.size() == 1)
            return Valor::criarBooleano(ServicoRede::websocket_fechar(static_cast<int>(args[0].paraNumero())));


        
        Valor funcVal;
        for (auto it = escopos.rbegin(); it != escopos.rend(); ++it) {
            auto encontrado = it->find(nome);
            if (encontrado != it->end()) { funcVal = encontrado->second; break; }
        }
        
        if (funcVal.tipo == VAL_FUNCAO && funcVal.funcao)
            return executarCorpoFuncao(funcVal.funcao, args, linha);
        if (funcVal.tipo == VAL_CLASSE && funcVal.classe)
            return instanciarClasse(funcVal.classe, args, linha);
        throw ErroRuntime("Função ou classe '" + nome + "' não encontrada", linha);
    }
    
    Valor chamarMetodoObjeto(Valor& obj, const std::string& metodo, const std::vector<Valor>& args, int linha) {
        if (obj.tipo == VAL_INTEIRO) {
            std::vector<Valor> chamada;
            if ((metodo == "obter" || metodo == "postar" || metodo == "put" ||
                 metodo == "deletar" || metodo == "remover" || metodo == "patch") && args.size() == 2) {
                const std::string verbo = metodo == "obter" ? "GET" :
                    (metodo == "postar" ? "POST" : (metodo == "put" ? "PUT" :
                    ((metodo == "deletar" || metodo == "remover") ? "DELETE" : "PATCH")));
                chamada = {obj, Valor::criarTexto(verbo), args[0], args[1]};
                return chamarFuncao("servidor_rota", chamada, linha);
            }
            if (metodo == "rota" && args.size() == 3) {
                chamada = {obj, args[0], args[1], args[2]};
                return chamarFuncao("servidor_rota", chamada, linha);
            }
            if (metodo == "middleware" && args.size() == 1) {
                chamada = {obj, args[0]};
                return chamarFuncao("servidor_middleware", chamada, linha);
            }
            if (metodo == "websocket" && args.size() == 2) {
                chamada = {obj, args[0], args[1]};
                return chamarFuncao("servidor_websocket", chamada, linha);
            }
            if ((metodo == "inicie" || metodo == "iniciar") && args.empty()) {
                chamada = {obj};
                return chamarFuncao("servidor_iniciar", chamada, linha);
            }
            if ((metodo == "pare" || metodo == "parar") && args.empty()) {
                chamada = {obj};
                return chamarFuncao("servidor_parar", chamada, linha);
            }
            if ((metodo == "rodando" || metodo == "esta_rodando") && args.empty()) {
                chamada = {obj};
                return chamarFuncao("servidor_rodando", chamada, linha);
            }
            if (metodo == "porta" && args.empty()) {
                chamada = {obj};
                return chamarFuncao("servidor_porta", chamada, linha);
            }
        }
        if (obj.tipo == VAL_TEXTO) {
            if ((metodo == "pontos_quebra_linha" || metodo == "pontos_quebra_obrigatorios") && args.empty()) {
                Valor resultado = Valor::criarLista();
                const auto oportunidades = unicode18::lineBreakOpportunities(obj.texto);
                for (const auto& oportunidade : oportunidades)
                    if (metodo == "pontos_quebra_linha" || oportunidade.mandatory)
                        resultado.lista.push_back(Valor::criarInteiro(static_cast<int64_t>(oportunidade.byteOffset)));
                return resultado;
            }
            if (metodo == "frases" && args.empty()) {
                Valor resultado = Valor::criarLista();
                for (const auto& frase : unicode18::sentences(obj.texto))
                    resultado.lista.push_back(Valor::criarTexto(frase));
                return resultado;
            }
            if (metodo == "palavras" && args.empty()) {
                Valor resultado = Valor::criarLista();
                for (const auto& palavra : unicode18::words(obj.texto))
                    resultado.lista.push_back(Valor::criarTexto(palavra));
                return resultado;
            }
            if (metodo == "tamanho" || metodo == "comprimento") return Valor::criarInteiro(quantidadeGrafemasUTF8BR(obj.texto, linha));
            if (metodo == "normalizar" && args.size() == 1) {
                try { return Valor::criarTexto(unicode18::normalizeUtf8(obj.texto, args[0].paraTexto())); }
                catch (const std::exception& e) { throw ErroRuntime(e.what(), linha); }
            }
            if (metodo == "contem" && args.size() >= 1) return Valor::criarBooleano(obj.texto.find(args[0].paraTexto()) != std::string::npos);
            if (metodo == "substituir" && args.size() >= 2) {
                std::string r = obj.texto; size_t pos = 0;
                while ((pos = r.find(args[0].paraTexto(), pos)) != std::string::npos) { r.replace(pos, args[0].paraTexto().length(), args[1].paraTexto()); pos += args[0].paraTexto().length(); }
                return Valor::criarTexto(r);
            }
        }
        if (obj.tipo == VAL_LISTA) {
            if (metodo == "tamanho" || metodo == "comprimento") return Valor::criarInteiro((int64_t)obj.lista.size());
            if (metodo == "adicionar" || metodo == "adicione") { if (!args.empty()) obj.lista.push_back(args[0]); return obj; }
            if (metodo == "definir" && args.size()>=2) {
                int idx=static_cast<int>(args[0].paraNumero());
                if(idx<0||idx>=static_cast<int>(obj.lista.size()))throw ErroRuntime("Índice fora da lista",0);
                obj.lista.definir(static_cast<size_t>(idx), args[1]);return args[1];
            }
            if (metodo == "inserir" && args.size()>=2) {
                int idx=static_cast<int>(args[0].paraNumero());
                if(idx<0||idx>static_cast<int>(obj.lista.size()))throw ErroRuntime("Índice fora da lista",0);
                obj.lista.insert(obj.lista.begin()+idx,args[1]);return obj;
            }
            if (metodo == "remover" && !args.empty()) {
                int idx=static_cast<int>(args[0].paraNumero());
                if(idx<0||idx>=static_cast<int>(obj.lista.size()))throw ErroRuntime("Índice fora da lista",0);
                Valor removido=obj.lista[static_cast<size_t>(idx)];obj.lista.erase(obj.lista.begin()+idx);return removido;
            }
            if (metodo == "limpar") {obj.lista.clear();return Valor::criarNulo();}
            if (metodo == "contem" && !args.empty()) {
                return Valor::criarBooleano(std::any_of(obj.lista.begin(),obj.lista.end(),
                    [&](const Valor& item){return item.paraTexto()==args[0].paraTexto();}));
            }
            if (metodo == "obter" && !args.empty()) {
                int idx = (int)args[0].paraNumero();
                return (idx >= 0 && idx < (int)obj.lista.size()) ? obj.lista[idx] : Valor::criarNulo();
            }
            if (metodo == "primeiro") return obj.lista.empty() ? Valor::criarNulo() : obj.lista[0];
            if (metodo == "ultimo") return obj.lista.empty() ? Valor::criarNulo() : obj.lista.back();
        }
        if (obj.tipo == VAL_TUPLA) {
            if (metodo == "tamanho" || metodo == "comprimento")
                return Valor::criarInteiro(static_cast<int64_t>(obj.lista.size()));
            if (metodo == "obter" && args.size() == 1) {
                const int64_t indice = static_cast<int64_t>(args[0].paraNumero());
                if (indice < 0 || static_cast<size_t>(indice) >= obj.lista.size())
                    throw ErroRuntime("Índice fora da tupla", linha);
                return obj.lista[static_cast<size_t>(indice)];
            }
            if (metodo == "primeiro" && args.empty())
                return obj.lista.empty() ? Valor::criarNulo() : obj.lista.front();
            if (metodo == "ultimo" && args.empty())
                return obj.lista.empty() ? Valor::criarNulo() : obj.lista.back();
            if (metodo == "para_lista" && args.empty()) {
                Valor lista = Valor::criarLista();
                for (const auto& item : obj.lista) lista.lista.push_back(item);
                return lista;
            }
            if (metodo == "definir" || metodo == "adicionar" || metodo == "inserir" ||
                metodo == "remover" || metodo == "limpar")
                throw ErroRuntime("Tuplas são imutáveis", linha);
        }
        if (obj.tipo == VAL_CONJUNTO) {
            if ((metodo == "tamanho" || metodo == "comprimento") && args.empty())
                return Valor::criarInteiro(static_cast<int64_t>(obj.lista.size()));
            if (metodo == "vazio" && args.empty())
                return Valor::criarBooleano(obj.lista.empty());
            if (metodo == "contem" && args.size() == 1)
                return Valor::criarBooleano(valorContemBR(obj, args[0]));
            if (metodo == "adicionar" || metodo == "adicione") {
                if (args.size() != 1) throw ErroRuntime("'adicionar' exige um elemento", linha);
                inserirElementoConjuntoBR(obj, args[0]);
                return obj;
            }
            if (metodo == "remover" && args.size() == 1) {
                for (size_t i = 0; i < obj.lista.size(); ++i) {
                    if (mesmoElementoConjuntoBR(obj.lista[i], args[0])) {
                        obj.lista.erase(obj.lista.begin() + static_cast<std::ptrdiff_t>(i));
                        return Valor::criarBooleano(true);
                    }
                }
                return Valor::criarBooleano(false);
            }
            if (metodo == "limpar" && args.empty()) {
                obj.lista.clear();
                return obj;
            }
            if ((metodo == "uniao" || metodo == "intersecao" || metodo == "diferenca") && args.size() == 1) {
                if (args[0].tipo != VAL_CONJUNTO)
                    throw ErroRuntime("Operação entre conjuntos exige outro conjunto", linha);
                Valor resultado = Valor::criarConjunto();
                for (const auto& item : obj.lista) {
                    const bool existe = valorContemBR(args[0], item);
                    if (metodo == "uniao" || (metodo == "intersecao" && existe) ||
                        (metodo == "diferenca" && !existe))
                        inserirElementoConjuntoBR(resultado, item);
                }
                if (metodo == "uniao")
                    for (const auto& item : args[0].lista) inserirElementoConjuntoBR(resultado, item);
                return resultado;
            }
            if (metodo == "para_lista" && args.empty()) {
                Valor lista = Valor::criarLista();
                for (const auto& item : obj.lista) lista.lista.push_back(item);
                return lista;
            }
            if (metodo == "para_tupla" && args.empty())
                return criarTuplaDeValoresBR(std::vector<Valor>(obj.lista.begin(), obj.lista.end()));
        }
        if (obj.tipo == VAL_MAPA) {
            if ((metodo == "tamanho" || metodo == "comprimento") && args.empty())
                return Valor::criarInteiro(static_cast<int64_t>(obj.lista.size() / 2));
            if (metodo == "vazio" && args.empty())
                return Valor::criarBooleano(obj.lista.empty());
            if ((metodo == "obter" || metodo == "get") && args.size() == 1)
                return obterMapaBR(obj, args[0]);
            if (metodo == "definir" && args.size() == 2) {
                definirMapaBR(obj, args[0], args[1]);
                return args[1];
            }
            if ((metodo == "contem" || metodo == "contem_chave") && args.size() == 1)
                return Valor::criarBooleano(localizarChaveMapaBR(obj, args[0]) != static_cast<size_t>(-1));
            if (metodo == "remover" && args.size() == 1)
                return Valor::criarBooleano(removerMapaBR(obj, args[0]));
            if (metodo == "limpar" && args.empty()) {
                obj.lista.clear();
                return obj;
            }
            if (metodo == "chaves" && args.empty()) {
                Valor lista = Valor::criarLista();
                for (size_t i = 0; i + 1 < obj.lista.size(); i += 2) lista.lista.push_back(obj.lista[i]);
                return lista;
            }
            if (metodo == "valores" && args.empty()) {
                Valor lista = Valor::criarLista();
                for (size_t i = 1; i + 1 < obj.lista.size(); i += 2) lista.lista.push_back(obj.lista[i]);
                return lista;
            }
            if (metodo == "entradas" && args.empty()) {
                Valor lista = Valor::criarLista();
                for (size_t i = 0; i + 1 < obj.lista.size(); i += 2)
                    lista.lista.push_back(criarTuplaDeValoresBR({obj.lista[i], obj.lista[i + 1]}));
                return lista;
            }
            if (metodo == "para_registro" && args.empty()) {
                Valor registro = Valor::criarRegistro();
                for (size_t i = 0; i + 1 < obj.lista.size(); i += 2) {
                    if (obj.lista[i].tipo != VAL_TEXTO)
                        throw ErroRuntime("para_registro exige chaves textuais", linha);
                    registro.registro.definir(obj.lista[i].texto, obj.lista[i + 1]);
                }
                return registro;
            }
        }
        if (obj.tipo == VAL_REGISTRO) {
            if (metodo == "obter" && !args.empty()) { auto it = obj.registro.find(args[0].paraTexto()); return it != obj.registro.end() ? it->second : Valor::criarNulo(); }
            if (metodo == "definir" && args.size() >= 2) { obj.registro[args[0].paraTexto()] = args[1]; return obj; }
            if (metodo == "tamanho" || metodo == "comprimento") return Valor::criarInteiro((int64_t)obj.registro.size());
            if (metodo == "chaves") { auto lista = Valor::criarLista(); for (auto& [k, v] : obj.registro) lista.lista.push_back(Valor::criarTexto(k)); return lista; }
            if (metodo == "valores") { auto lista = Valor::criarLista(); for (auto& [k, v] : obj.registro) lista.lista.push_back(v); return lista; }
        }
        if (obj.tipo == VAL_INSTANCIA && obj.classe) {
            auto it = obj.classe->metodos.find(metodo);
            if (it != obj.classe->metodos.end())
                return executarCorpoFuncao(it->second, args, linha, &obj);
        }
        if (obj.tipo == VAL_MODULO && obj.modulo) {
            auto it = obj.modulo->exportacoes.find(metodo);
            if (it != obj.modulo->exportacoes.end()) {
                if (it->second.tipo == VAL_FUNCAO && it->second.funcao)
                    return executarCorpoFuncao(it->second.funcao, args, linha);
                if (it->second.tipo == VAL_CLASSE && it->second.classe)
                    return instanciarClasse(it->second.classe, args, linha);
                return it->second;
            }
        }
        throw ErroRuntime("Método '" + metodo + "' não encontrado no objeto", linha);
    }
    
    Valor importarModulo(const std::string& nome, const std::string& alias) {
        std::string nomeReal = nome;
        std::string nomeLocal = alias.empty() ? nomeReal : alias;
        if (nomeReal.size() > 3 && nomeReal.substr(nomeReal.size() - 3) == ".br")
            nomeReal = nomeReal.substr(0, nomeReal.size() - 3);
        if (nomeReal.size() >= 2 && nomeReal.front() == '"' && nomeReal.back() == '"')
            nomeReal = nomeReal.substr(1, nomeReal.size() - 2);

        std::filesystem::path pedido(nomeReal);
        if (pedido.extension() != ".br") pedido += ".br";
        std::vector<std::filesystem::path> candidatos;
        auto adicionar = [&](const std::filesystem::path& p) {
            candidatos.push_back(p.lexically_normal());
        };
        std::filesystem::path base = diretorioBase.empty()
            ? std::filesystem::current_path()
            : std::filesystem::path(diretorioBase);
        const std::string nomePacote = pedido.stem().string();
        if (pedido.is_absolute()) adicionar(pedido);
        else {
            for (auto atual = base; !atual.empty();) {
                adicionar(atual / pedido);
                adicionar(atual / "lib" / pedido);
                if (!pedido.has_parent_path() && !nomePacote.empty()) {
                    adicionar(atual / nomePacote / (nomePacote + ".br"));
                    adicionar(atual / "lib" / nomePacote / (nomePacote + ".br"));
                }
                const auto pai = atual.parent_path();
                if (pai == atual) break;
                atual = pai;
            }
            const auto cwd = std::filesystem::current_path();
            adicionar(cwd / pedido);
            adicionar(cwd / "lib" / pedido);
            if (!pedido.has_parent_path() && !nomePacote.empty())
                adicionar(cwd / "lib" / nomePacote / (nomePacote + ".br"));
        }

        std::string caminhoEncontrado;
        for (const auto& candidato : candidatos) {
            std::error_code ec;
            if (std::filesystem::is_regular_file(candidato, ec)) {
                caminhoEncontrado = candidato.string();
                break;
            }
        }
        if (caminhoEncontrado.empty())
            throw ErroRuntime("Módulo '" + nomeReal + "' não encontrado a partir de '" + base.string() + "'");

        std::error_code erroCaminho;
        std::filesystem::path caminhoCanonico = std::filesystem::weakly_canonical(caminhoEncontrado, erroCaminho);
        if (erroCaminho) {
            erroCaminho.clear();
            caminhoCanonico = std::filesystem::absolute(caminhoEncontrado, erroCaminho);
            if (erroCaminho) caminhoCanonico = std::filesystem::path(caminhoEncontrado);
            caminhoCanonico = caminhoCanonico.lexically_normal();
        }
        const std::string chaveCache = caminhoCanonico.generic_string();

        auto existente = modulos.find(chaveCache);
        if (existente != modulos.end()) {
            if (existente->second->carregando)
                throw ErroRuntime("Importação circular detectada ao carregar o módulo '" + nomeReal + "'");
            definirVariavel(nomeLocal, Valor::criarModulo(existente->second));
            return Valor::criarNulo();
        }

        std::string codigo = ServicoArquivo::ler(caminhoEncontrado);
        LexerBR lexer(codigo);
        auto tokens = lexer.tokenizar();
        ParserBR parser(tokens);
        auto arvoreUnica = parser.parse();
        if (parser.temErros())
            throw ErroRuntime("O módulo '" + nomeReal + "' contém erros de sintaxe");
        const auto errosProjetoModulo = verificarProjetoModulosBR(
            arvoreUnica.get(), caminhoEncontrado);
        if (!errosProjetoModulo.empty())
            throw ErroRuntime("O módulo '" + nomeReal + "': " + errosProjetoModulo.front());

        auto mod = std::make_shared<ModuloBR>(nomeReal);
        mod->caminho = caminhoEncontrado;
        mod->arvore = std::shared_ptr<NoAST>(arvoreUnica.release());
        mod->carregando = true;
        modulos[chaveCache] = mod;

        struct GuardaDiretorioModuloBR {
            std::string& destino;
            std::string anterior;
            ~GuardaDiretorioModuloBR() { destino = anterior; }
        } guardaDiretorio{diretorioBase, diretorioBase};
        const size_t separadorModulo = caminhoEncontrado.find_last_of("/\\");
        if (separadorModulo != std::string::npos)
            diretorioBase = caminhoEncontrado.substr(0, separadorModulo);

        try {
            {
                GuardaPilhaEscoposBR guarda(escopos);
                escopos.emplace_back();
                executarNo(mod->arvore.get());
                mod->ambiente = escopos.back();
            }
            for (auto& [exportado, valor] : mod->ambiente) {
                mod->exportacoes[exportado] = valor;
                if (valor.tipo == VAL_FUNCAO && valor.funcao) {
                    valor.funcao->donoAST = mod->arvore;
                    valor.funcao->modulo = mod;
                    mod->exportacoes[exportado] = valor;
                } else if (valor.tipo == VAL_CLASSE && valor.classe) {
                    valor.classe->donoAST = mod->arvore;
                    valor.classe->modulo = mod;
                    for (auto& [nomeMetodo, metodo] : valor.classe->metodos) {
                        if (metodo) {
                            metodo->donoAST = mod->arvore;
                            metodo->modulo = mod;
                        }
                    }
                    mod->exportacoes[exportado] = valor;
                }
            }
            mod->carregando = false;
            definirVariavel(nomeLocal, Valor::criarModulo(mod));
            return Valor::criarNulo();
        } catch (...) {
            modulos.erase(chaveCache);
            throw;
        }
    }
    
    Valor chamarServicoNativo(const std::string& servico, const std::string& metodo, const std::vector<Valor>& args) {
        if (servico == "SISTEMA" && metodo == "MOSTRAR") {
            std::cout << args[0].paraTexto() << std::endl; return Valor::criarNulo();
        }
        if (servico == "IA" && metodo == "PERGUNTAR") {
            std::string p = args[0].paraTexto();
            std::string pl = p; std::transform(pl.begin(), pl.end(), pl.begin(), ::tolower);
            if (pl.find("buraco negro") != std::string::npos) return Valor::criarTexto("Um buraco negro é uma região do espaço-tempo de onde nada, nem mesmo a luz, pode escapar.");
            if (pl.find("brasil") != std::string::npos) return Valor::criarTexto("O Brasil foi descoberto por Pedro Álvares Cabral em 22 de abril de 1500.");
            if (pl.find("capital") != std::string::npos && pl.find("frança") != std::string::npos) return Valor::criarTexto("A capital da França é Paris.");
            if (pl.find("capital") != std::string::npos && pl.find("japão") != std::string::npos) return Valor::criarTexto("A capital do Japão é Tóquio.");
            if (pl.find("programação") != std::string::npos || pl.find("programacao") != std::string::npos) return Valor::criarTexto("Programação é o processo de criar instruções para computadores executarem.");
            return Valor::criarTexto("[IA BR] Resposta para: '" + p + "'. (IA nativa em desenvolvimento)");
        }
        if (servico == "BANCO" && metodo == "EXECUTAR") {
            // SQLite nativo real
            std::string query = args[0].paraTexto();
            std::string resultado = executarSQLite(query);
            return Valor::criarTexto(resultado);
        }
        if (servico == "GUI") {
            static ServicoGUI gui;
            if (metodo == "CRIAR_JANELA" && args.size() >= 3) {
                gui.criarJanela(args[0].paraTexto(), (int)args[1].paraNumero(), (int)args[2].paraNumero());
                return Valor::criarNulo();
            }
            if (metodo == "ADICIONAR_BOTAO" && args.size() >= 4) {
                std::string id = args[0].paraTexto();
                std::string texto = args[1].paraTexto();
                int x = (int)args[2].paraNumero();
                int y = (int)args[3].paraNumero();
                gui.adicionarBotao(id, texto, x, y, []() {
                    std::cout << "[GUI] Botão clicado!" << std::endl;
                });
                return Valor::criarNulo();
            }
            if (metodo == "ADICIONAR_CAMPO" && args.size() >= 4) {
                gui.adicionarCampo(args[0].paraTexto(), args[1].paraTexto(), 
                                  (int)args[2].paraNumero(), (int)args[3].paraNumero(), 
                                  args.size() >= 5 ? (int)args[4].paraNumero() : 200);
                return Valor::criarNulo();
            }
            if (metodo == "MOSTRAR") {
                gui.mostrar();
                return Valor::criarNulo();
            }
        }
        throw ErroRuntime("Serviço nativo '" + servico + ":" + metodo + "' não implementado");
    }

public:
    VMBR(const std::string& baseDir = "") : callDepth(0), diretorioBase(baseDir) {
        escopos.push_back({});
    }
    ~VMBR() {
        ambienteLexicoAtivo.reset();
        escopos.clear();
        modulos.clear();
        if (brTrabalhadoresAtivos.load(std::memory_order_acquire)==0 &&
            brExecucoesPrincipaisAtivas.load(std::memory_order_acquire)==0)
            (void)GerenciadorMemoriaBR::coletarFuncoesInterpretadas();
    }
    
    Valor executar(NoAST* ast) {
        GuardaExecucaoPrincipalBR execucaoPrincipal;
        try {
            Valor resultado = executarNo(ast);
            (void)GerenciadorMemoriaBR::coletarFuncoesInterpretadas();
            return resultado;
        }
        catch (const RetornoBR&) {
            throw ErroRuntime("'devolva' não pode ser usado fora de uma função ou tarefa");
        }
        catch (const ErroRuntime& e) {
            std::cerr << "Erro [Linha " << e.linha << "]: " << e.mensagem << std::endl;
            throw;
        }
        catch (const std::exception& e) { std::cerr << "Erro: " << e.what() << std::endl; throw; }
    }
};

// ===================== COMPILADOR E VM BRC1 =====================
// Compilador sobre a AST oficial do runtime. Formato binário versionado,
// big-endian e protegido por checksum FNV-1a. Sem fallback para Python.

enum OpBRC : uint8_t {
    BC_LINE=1, BC_CONST, BC_LOAD, BC_STORE, BC_POP, BC_ADD, BC_SUB, BC_MUL,
    BC_DIV, BC_EQ, BC_NE, BC_GT, BC_LT, BC_GE, BC_LE, BC_NEG, BC_NOT,
    BC_PRINT, BC_JUMP, BC_JUMP_FALSE, BC_CALL, BC_RETURN, BC_ASSERT, BC_HALT, BC_SCOPE_IN, BC_SCOPE_OUT,
    BC_LIST, BC_RECORD, BC_PROPERTY, BC_INDEX, BC_SET_PROPERTY, BC_METHOD, BC_CLASS, BC_IMPORT,
    BC_LIST_NEW, BC_LIST_APPEND, BC_SET_PROPERTY_ROOT, BC_AWAIT, BC_YIELD,
    BC_TRY_BEGIN, BC_TRY_END, BC_RETHROW, BC_CONTEXT_ENTER, BC_CONTEXT_EXIT, BC_DEFINE,
    BC_SET_INDEX_ROOT, BC_METHOD_ROOT, BC_THROW, BC_PARALLEL, BC_ITER_NEXT,
    BC_MAKE_CLOSURE, BC_CALL_VALUE, BC_CONTAINS, BC_SLICE,
    BC_SLICE_STEP, BC_SET_SLICE_ROOT
};
static void bc8(std::vector<uint8_t>& b,uint8_t v){b.push_back(v);}
static void bc16(std::vector<uint8_t>& b,uint16_t v){b.push_back(v>>8);b.push_back(v);}
static void bc32(std::vector<uint8_t>& b,uint32_t v){b.push_back(v>>24);b.push_back(v>>16);b.push_back(v>>8);b.push_back(v);}
static void bc64(std::vector<uint8_t>& b,uint64_t v){for(int s=56;s>=0;s-=8)b.push_back(static_cast<uint8_t>(v>>s));}
static void bcstr(std::vector<uint8_t>& b,const std::string& s){
    if(s.size()>1024u*1024u)throw std::runtime_error("Texto BRC1 muito grande");
    bc32(b,static_cast<uint32_t>(s.size()));b.insert(b.end(),s.begin(),s.end());
}
static uint32_t bcHash(const std::vector<uint8_t>& b){
    uint32_t h=2166136261u;for(uint8_t c:b){h^=c;h*=16777619u;}return h;
}
class BCReader {
    const std::vector<uint8_t>& b; size_t p=0;
public:
    explicit BCReader(const std::vector<uint8_t>& x):b(x){}
    size_t left()const{return p<=b.size()?b.size()-p:0;}
    uint8_t u8(){if(left()<1)throw std::runtime_error("BRC1 truncado");return b[p++];}
    uint16_t u16(){uint16_t x=u8();return static_cast<uint16_t>((x<<8)|u8());}
    uint32_t u32(){return(static_cast<uint32_t>(u8())<<24)|(static_cast<uint32_t>(u8())<<16)|(static_cast<uint32_t>(u8())<<8)|u8();}
    uint64_t u64(){uint64_t x=0;for(int i=0;i<8;++i)x=(x<<8)|u8();return x;}
    std::string str(){uint32_t n=u32();if(n>1024u*1024u||left()<n)throw std::runtime_error("String BRC1 fora dos limites");std::string x(b.begin()+p,b.begin()+p+n);p+=n;return x;}
    std::vector<uint8_t> bytes(uint32_t n){if(left()<n)throw std::runtime_error("Seção BRC1 incompleta");std::vector<uint8_t>x(b.begin()+p,b.begin()+p+n);p+=n;return x;}
};
struct FuncaoBC {
    std::string nome;
    std::vector<std::string> params;
    std::vector<uint8_t> codigo;
    bool tarefa=false;
    bool geradora=false;
};
struct ClasseBC {std::string nome;std::string classeMae;std::vector<std::string> campos;std::map<std::string,std::string> metodos;};
struct ModuloBC {
    std::string caminho, initFunction, prefixo;
    std::shared_ptr<NoAST> ast;
    std::set<std::string> globais;
    std::map<std::string,uint32_t> imports, aliases;
    std::map<std::string,std::string> simbolos;
};
struct ModuloRuntimeBC {
    std::string caminho, initFunction;
    std::map<std::string,std::string> exportacoes;
};

class CompiladorBRC1 {
    struct ContextoLacoBRC1 {
        std::vector<size_t> saltosInterrompa;
        std::vector<size_t> saltosProssiga;
        size_t profundidadeDesenrolamento = 0;
    };
    struct AcaoDesenrolamentoBRC1 {
        enum class Tipo { Escopo, Captura, Contexto } tipo;
        std::string recurso;
    };
    std::vector<ContextoLacoBRC1> lacos;
    std::vector<AcaoDesenrolamentoBRC1> desenrolamentos;
    std::vector<Valor> constantes;std::vector<FuncaoBC> funcoes;
    std::set<std::string> nomes, funcoesCompiladas;
    std::map<std::string,ClasseBC> classes;
    std::vector<ModuloBC> modulos;std::map<std::string,uint32_t> indiceModulos;
    std::map<std::string,uint32_t> importsAtuais,aliasesAtuais;
    std::map<std::string,std::string> simbolosAtuais;
    std::set<std::string> globaisAtuais,locaisAtuais;
    std::string prefixoAtual,diretorioRaiz;
    std::vector<uint8_t> principal;std::vector<uint8_t>* out=&principal;bool emFuncao=false;unsigned temp=0;
    size_t constante(const Valor& v){
        for(size_t i=0;i<constantes.size();++i){const Valor&a=constantes[i];if(a.tipo!=v.tipo)continue;
            if((v.tipo==VAL_INTEIRO&&a.inteiro==v.inteiro)||(v.tipo==VAL_DECIMAL&&a.decimal==v.decimal)||
               (v.tipo==VAL_TEXTO&&a.texto==v.texto)||(v.tipo==VAL_BOOLEANO&&a.booleano==v.booleano)||v.tipo==VAL_NULO)return i;}
        constantes.push_back(v);return constantes.size()-1;
    }
    size_t texto(const std::string& s){return constante(Valor::criarTexto(s));}
    void op(uint8_t x){out->push_back(x);}void arg(uint32_t x){bc32(*out,x);}
    void opArg(uint8_t x,uint32_t y){op(x);arg(y);}
    void linha(const NoAST*n){if(n&&n->linha>0)opArg(BC_LINE,static_cast<uint32_t>(n->linha));}
    size_t salto(uint8_t x){op(x);size_t p=out->size();arg(0);return p;}
    void corrigirPara(size_t p,size_t destino){
        if(p+4>out->size())throw std::runtime_error("BRC1: posição de salto inválida durante a compilação");
        uint32_t d=static_cast<uint32_t>(destino);
        (*out)[p]=d>>24;(*out)[p+1]=d>>16;(*out)[p+2]=d>>8;(*out)[p+3]=d;
    }
    void corrigir(size_t p){corrigirPara(p,out->size());}
    void entrarLaco(){ContextoLacoBRC1 c;c.profundidadeDesenrolamento=desenrolamentos.size();lacos.push_back(std::move(c));}
    void resolverLaco(size_t destinoProssiga,size_t destinoInterrompa){
        if(lacos.empty())throw std::runtime_error("BRC1: pilha de laços inconsistente");
        auto contexto=std::move(lacos.back());lacos.pop_back();
        for(size_t p:contexto.saltosProssiga)corrigirPara(p,destinoProssiga);
        for(size_t p:contexto.saltosInterrompa)corrigirPara(p,destinoInterrompa);
    }
    void desenrolarRegioesLaco(){
        if(lacos.empty())return;
        const size_t base=lacos.back().profundidadeDesenrolamento;
        for(size_t i=desenrolamentos.size();i>base;--i){
            const auto& acao=desenrolamentos[i-1];
            if(acao.tipo==AcaoDesenrolamentoBRC1::Tipo::Escopo)op(BC_SCOPE_OUT);
            else if(acao.tipo==AcaoDesenrolamentoBRC1::Tipo::Captura)op(BC_TRY_END);
            else {op(BC_TRY_END);op(BC_CONTEXT_EXIT);arg(static_cast<uint32_t>(texto(acao.recurso)));op(BC_SCOPE_OUT);}
        }
    }
    [[noreturn]] void falha(const NoAST*n,const std::string& m)const{throw std::runtime_error("BRC1 linha "+std::to_string(n?n->linha:0)+": "+m);}
    void expr(const NoAST*n);void stmt(const NoAST*n);
    void func(const NoAST*n,const std::string& nomeCodigo,bool tarefa=false);
    void classe(const NoAST*n);
    std::string nomeGlobal(const std::string& nome) const {
        if(!locaisAtuais.count(nome)) {
            auto selecionado=simbolosAtuais.find(nome);
            if(selecionado!=simbolosAtuais.end())return selecionado->second;
        }
        return (!prefixoAtual.empty() && globaisAtuais.count(nome) && !locaisAtuais.count(nome))
            ? prefixoAtual+nome : nome;
    }
    static void coletarGlobais(NoAST* ast,std::set<std::string>& saida) {
        if(!ast)return;
        for(const auto& n:ast->filhos)if(n && (n->tipo==NO_DECLARACAO||n->tipo==NO_CONSTANTE||n->tipo==NO_FUNCAO||n->tipo==NO_TAREFA||n->tipo==NO_CLASSE||n->tipo==NO_CONTRATO))
            saida.insert(n->nome);
    }
    static void coletarLocaisRec(NoAST* no,std::set<std::string>& saida) {
        if(!no)return;
        if(no->tipo==NO_DECLARACAO||no->tipo==NO_CONSTANTE||no->tipo==NO_FUNCAO||no->tipo==NO_TAREFA)
            saida.insert(no->nome);
        if(no->tipo==NO_FUNCAO||no->tipo==NO_TAREFA)return;
        for(const auto& f:no->filhos)if(f)coletarLocaisRec(f.get(),saida);
        for(const auto& kv:no->propriedades)if(kv.second)coletarLocaisRec(kv.second.get(),saida);
    }
    static bool contemYield(const NoAST* no,bool raiz=true) {
        if(!no)return false;
        if(no->tipo==NO_YIELD)return true;
        if(!raiz&&(no->tipo==NO_FUNCAO||no->tipo==NO_TAREFA))return false;
        for(const auto& f:no->filhos)if(f&&contemYield(f.get(),false))return true;
        for(const auto& kv:no->propriedades)if(kv.second&&contemYield(kv.second.get(),false))return true;
        return false;
    }
    std::filesystem::path resolverModulo(const std::string& solicitado,const std::string& diretorioImportador) const {
        std::filesystem::path pedido(solicitado);
        if(pedido.extension()!=".br")pedido += ".br";
        std::filesystem::path base=diretorioImportador.empty()?std::filesystem::path("."):std::filesystem::path(diretorioImportador);
        std::vector<std::filesystem::path> candidatos;
        auto adicionar=[&](const std::filesystem::path& p){candidatos.push_back(p.lexically_normal());};
        const std::string nomePacote=pedido.stem().string();
        if(pedido.is_absolute())adicionar(pedido);
        else {
            for(auto atual=base;!atual.empty();) {
                adicionar(atual/pedido);adicionar(atual/"lib"/pedido);
                if(!pedido.has_parent_path()&&!nomePacote.empty()) {
                    adicionar(atual/nomePacote/(nomePacote+".br"));
                    adicionar(atual/"lib"/nomePacote/(nomePacote+".br"));
                }
                auto pai=atual.parent_path();if(pai==atual)break;atual=pai;
            }
            auto raiz=std::filesystem::path(diretorioRaiz);
            adicionar(raiz/pedido);adicionar(raiz/"lib"/pedido);
            adicionar(pedido);adicionar(std::filesystem::path("lib")/pedido);
            if(!pedido.has_parent_path()&&!nomePacote.empty())
                adicionar(raiz/"lib"/nomePacote/(nomePacote+".br"));
        }        for(const auto& c:candidatos) {
            std::error_code ec;
            if(std::filesystem::is_regular_file(c,ec)) {
                auto absoluto=std::filesystem::weakly_canonical(c,ec);
                return ec?std::filesystem::absolute(c):absoluto;
            }
        }
        throw std::runtime_error("BRC1: módulo '"+solicitado+"' não encontrado a partir de '"+base.string()+"'");
    }
    uint32_t descobrirModulo(const std::string& solicitado,const std::string& diretorioImportador) {
        auto path=resolverModulo(solicitado,diretorioImportador);
        const std::string chave=path.generic_string();
        auto existente=indiceModulos.find(chave);
        if(existente!=indiceModulos.end())return existente->second;
        if(modulos.size()>=100000)throw std::runtime_error("BRC1: limite de módulos excedido");
        const uint32_t id=static_cast<uint32_t>(modulos.size());
        ModuloBC novo;novo.caminho=chave;novo.prefixo="__br_mod_"+std::to_string(id)+"_";
        novo.initFunction="__br_mod_init_"+std::to_string(id);
        modulos.push_back(std::move(novo));indiceModulos[chave]=id;
        std::string fonte=ServicoArquivo::ler(chave);
        if(fonte.empty())throw std::runtime_error("BRC1: módulo vazio: "+chave);
        LexerBR lexer(fonte);auto tokens=lexer.tokenizar();ParserBR parser(tokens);auto arvore=parser.parse();
        if(parser.temErros())throw std::runtime_error("BRC1: módulo '"+chave+"' contém erros de sintaxe");
        modulos[id].ast=std::shared_ptr<NoAST>(arvore.release());
        coletarGlobais(modulos[id].ast.get(),modulos[id].globais);
        const std::string dir=path.parent_path().generic_string();
        std::map<std::string,uint32_t> imports,aliases;
        std::map<std::string,std::string> simbolos;
        coletarImportsRec(modulos[id].ast.get(),dir,imports,aliases,simbolos);
        modulos[id].imports=std::move(imports);
        modulos[id].aliases=std::move(aliases);
        modulos[id].simbolos=std::move(simbolos);
        return id;
    }
    void coletarImportsRec(NoAST* no,const std::string& diretorio,
                           std::map<std::string,uint32_t>& imports,
                           std::map<std::string,uint32_t>& aliases,
                           std::map<std::string,std::string>& simbolos) {
        if(!no)return;
        if(no->tipo==NO_IMPORTAR) {
            if(no->valTexto.empty())falha(no,"importação sem caminho");
            uint32_t id=descobrirModulo(no->valTexto,diretorio);
            imports[no->valTexto]=id;
            if(no->operador=="seletivo") {
                for(const auto& item:no->filhos)if(item) {
                    const std::string origem=item->nome;
                    const std::string destino=item->valTexto.empty()?origem:item->valTexto;
                    const auto& modulo=modulos.at(id);
                    if(!modulo.globais.count(origem))
                        falha(item.get(),"símbolo '"+origem+"' não exportado pelo módulo '"+no->valTexto+"'");
                    auto inserido=simbolos.emplace(destino,modulo.prefixo+origem);
                    if(!inserido.second&&inserido.first->second!=modulo.prefixo+origem)
                        falha(item.get(),"símbolo importado duplicado: "+destino);
                }
            } else {
                std::string alias=no->nome;
                if(alias.empty()) {
                    std::filesystem::path apelido(no->valTexto);
                    if(apelido.extension()==".br")apelido.replace_extension();
                    alias=apelido.filename().string();
                }
                auto it=aliases.emplace(alias,id);
                if(!it.second&&it.first->second!=id)
                    falha(no,"alias de módulo duplicado: "+alias);
            }
        }
        for(const auto& filho:no->filhos)if(filho)coletarImportsRec(filho.get(),diretorio,imports,aliases,simbolos);
        for(const auto& item:no->propriedades)if(item.second)coletarImportsRec(item.second.get(),diretorio,imports,aliases,simbolos);
    }
    void prepararImportsRaiz(NoAST* ast,const std::string& diretorioFonte) {
        importsAtuais.clear();aliasesAtuais.clear();simbolosAtuais.clear();
        globaisAtuais.clear();locaisAtuais.clear();prefixoAtual.clear();
        coletarGlobais(ast,globaisAtuais);
        coletarImportsRec(ast,diretorioFonte,importsAtuais,aliasesAtuais,simbolosAtuais);
    }
    void compilarModulos() {
        for(size_t indice=0;indice<modulos.size();++indice) {
            auto& modulo=modulos[indice];
            prefixoAtual=modulo.prefixo;globaisAtuais=modulo.globais;
            aliasesAtuais=modulo.aliases;importsAtuais=modulo.imports;simbolosAtuais=modulo.simbolos;locaisAtuais.clear();
            // Pré-registra os símbolos chamáveis antes de compilar corpos.
            // Assim, chamadas antecipadas não são confundidas com variáveis.
            for(const auto& n:modulo.ast->filhos)if(n &&
                (n->tipo==NO_FUNCAO||n->tipo==NO_TAREFA||n->tipo==NO_CLASSE))
                nomes.insert(nomeGlobal(n->nome));
            for(const auto& n:modulo.ast->filhos)if(n) {
                if(n->tipo==NO_FUNCAO)func(n.get(),nomeGlobal(n->nome));
                else if(n->tipo==NO_TAREFA)func(n.get(),nomeGlobal(n->nome),true);
                else if(n->tipo==NO_CLASSE)classe(n.get());
            }
            FuncaoBC inicializador;inicializador.nome=modulo.initFunction;
            auto* anterior=out;bool emFuncaoAnterior=emFuncao;auto locaisAntigos=locaisAtuais;
            locaisAtuais.clear();out=&inicializador.codigo;emFuncao=false;
            for(const auto& n:modulo.ast->filhos)if(n&&n->tipo!=NO_FUNCAO&&n->tipo!=NO_TAREFA)stmt(n.get());
            opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarNulo())));op(BC_RETURN);
            out=anterior;emFuncao=emFuncaoAnterior;locaisAtuais=std::move(locaisAntigos);
            if(!nomes.insert(inicializador.nome).second)throw std::runtime_error("BRC1: inicializador duplicado");
            funcoes.push_back(std::move(inicializador));
        }
        prefixoAtual.clear();globaisAtuais.clear();locaisAtuais.clear();importsAtuais.clear();aliasesAtuais.clear();simbolosAtuais.clear();
    }
public:
    void compilar(NoAST* ast,const std::string& caminhoFonte="."){
        constantes.clear();funcoes.clear();nomes.clear();funcoesCompiladas.clear();classes.clear();modulos.clear();indiceModulos.clear();principal.clear();lacos.clear();desenrolamentos.clear();
        out=&principal;emFuncao=false;temp=0;diretorioRaiz=caminhoFonte;
        if(!ast||ast->tipo!=NO_PROGRAMA)throw std::runtime_error("AST inválida para BRC1");
        // A validação semântica completa do projeto é executada pelo CLI
        // antes desta etapa, com os contratos e tipos importados já resolvidos.
        prepararImportsRaiz(ast,diretorioRaiz);
        auto importsRaiz=importsAtuais;auto aliasesRaiz=aliasesAtuais;auto simbolosRaiz=simbolosAtuais;
        auto globaisRaiz=globaisAtuais;
        compilarModulos();
        prefixoAtual.clear();globaisAtuais=std::move(globaisRaiz);locaisAtuais.clear();
        importsAtuais=std::move(importsRaiz);aliasesAtuais=std::move(aliasesRaiz);simbolosAtuais=std::move(simbolosRaiz);
        // Todas as funções, tarefas e classes globais são símbolos conhecidos,
        // mesmo quando são declaradas depois de quem as chama.
        for(const auto& n:ast->filhos)if(n &&
            (n->tipo==NO_FUNCAO||n->tipo==NO_TAREFA||n->tipo==NO_CLASSE))
            nomes.insert(n->nome);
        for(const auto& n:ast->filhos)if(n) {
            if(n->tipo==NO_FUNCAO)func(n.get(),n->nome);
            else if(n->tipo==NO_TAREFA)func(n.get(),n->nome,true);
            else if(n->tipo==NO_CLASSE)classe(n.get());
        }
        out=&principal;emFuncao=false;
        for(const auto& n:ast->filhos)if(n&&n->tipo!=NO_FUNCAO&&n->tipo!=NO_TAREFA)stmt(n.get());
        op(BC_HALT);
    }
    void salvar(const std::string& path)const{
        std::vector<uint8_t> p;bc32(p,static_cast<uint32_t>(constantes.size()));
        for(const auto& v:constantes){
            if(v.tipo==VAL_INTEIRO){bc8(p,0);bc64(p,static_cast<uint64_t>(v.inteiro));}
            else if(v.tipo==VAL_DECIMAL){bc8(p,1);uint64_t bits=0;std::memcpy(&bits,&v.decimal,8);bc64(p,bits);}
            else if(v.tipo==VAL_TEXTO){bc8(p,2);bcstr(p,v.texto);}
            else if(v.tipo==VAL_BOOLEANO){bc8(p,3);bc8(p,v.booleano?1:0);}
            else if(v.tipo==VAL_NULO)bc8(p,4);
            else throw std::runtime_error("Constante não serializável no BRC1");
        }
        bc32(p,static_cast<uint32_t>(funcoes.size()));
        for(const auto& f:funcoes){bcstr(p,f.nome);bc32(p,static_cast<uint32_t>(f.params.size()));for(const auto& x:f.params)bcstr(p,x);bc32(p,static_cast<uint32_t>(f.codigo.size()));p.insert(p.end(),f.codigo.begin(),f.codigo.end());bc8(p,f.tarefa?1:0);bc8(p,f.geradora?1:0);}
        bc32(p,static_cast<uint32_t>(classes.size()));
        for(const auto& item:classes) {
            const auto& c=item.second;
            bcstr(p,c.nome);bcstr(p,c.classeMae);
            bc32(p,static_cast<uint32_t>(c.campos.size()));
            for(const auto& campo:c.campos)bcstr(p,campo);
            bc32(p,static_cast<uint32_t>(c.metodos.size()));
            for(const auto& metodo:c.metodos){bcstr(p,metodo.first);bcstr(p,metodo.second);}
        }
        bc32(p,static_cast<uint32_t>(modulos.size()));
        for(const auto& m:modulos) {
            bcstr(p,m.caminho);bcstr(p,m.initFunction);
            bc32(p,static_cast<uint32_t>(m.globais.size()));
            for(const auto& nome:m.globais){bcstr(p,nome);bcstr(p,m.prefixo+nome);}
        }
        bc32(p,static_cast<uint32_t>(principal.size()));p.insert(p.end(),principal.begin(),principal.end());
        std::vector<uint8_t>b={'B','R','C','1'};bc16(b,1);bc16(b,8);bc32(b,static_cast<uint32_t>(p.size()));bc32(b,bcHash(p));b.insert(b.end(),p.begin(),p.end());
        std::ofstream f(path,std::ios::binary|std::ios::trunc);if(!f)throw std::runtime_error("Não foi possível criar "+path);
        f.write(reinterpret_cast<const char*>(b.data()),static_cast<std::streamsize>(b.size()));if(!f)throw std::runtime_error("Falha ao gravar "+path);
    }
    size_t constantesCount()const{return constantes.size();}size_t funcoesCount()const{return funcoes.size();}size_t classesCount()const{return classes.size();}size_t modulosCount()const{return modulos.size();}size_t bytesCount()const{return principal.size();}
};
void CompiladorBRC1::func(const NoAST*n,const std::string& nomeCodigo,bool tarefa){
    if(!n||nomeCodigo.empty())falha(n,"função sem nome");
    if(!funcoesCompiladas.insert(nomeCodigo).second)falha(n,"função duplicada "+nomeCodigo);
    nomes.insert(nomeCodigo);
    FuncaoBC f;f.nome=nomeCodigo;f.tarefa=tarefa;f.geradora=contemYield(n);
    for(const auto&p:n->filhos){if(!p||p->tipo!=NO_IDENTIFICADOR)falha(n,"parâmetro inválido");f.params.push_back(p->nome);}
    auto* antigo=out;bool antiga=emFuncao;auto locaisAntigos=locaisAtuais;locaisAtuais.clear();
    std::vector<ContextoLacoBRC1> lacosAntigos;lacos.swap(lacosAntigos);
    std::vector<AcaoDesenrolamentoBRC1> desenrolamentosAntigos;desenrolamentos.swap(desenrolamentosAntigos);
    for(const auto& p:f.params)locaisAtuais.insert(p);
    for(const auto& kv:n->propriedades)if(kv.second)coletarLocaisRec(kv.second.get(),locaisAtuais);
    out=&f.codigo;emFuncao=true;
    std::vector<std::pair<size_t,const NoAST*>> corpo;
    for(const auto&kv:n->propriedades)if(kv.second){try{corpo.push_back({std::stoul(kv.first),kv.second.get()});}catch(...){falha(n,"ordem inválida no corpo");}}
    std::sort(corpo.begin(),corpo.end(),[](const auto&a,const auto&b){return a.first<b.first;});
    for(const auto&x:corpo)stmt(x.second);
    opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarNulo())));op(BC_RETURN);
    out=antigo;emFuncao=antiga;locaisAtuais=std::move(locaisAntigos);
    lacos.swap(lacosAntigos);desenrolamentos.swap(desenrolamentosAntigos);
    funcoes.push_back(std::move(f));
}
void CompiladorBRC1::classe(const NoAST*n) {
    if(!n||n->nome.empty())falha(n,"classe sem nome");
    if(classes.count(n->nome))falha(n,"classe duplicada "+n->nome);
    ClasseBC c;c.nome=nomeGlobal(n->nome);c.classeMae=n->valTexto.empty()?std::string():nomeGlobal(n->valTexto);
    for(const auto& filho:n->filhos) {
        if(!filho)continue;
        if(filho->tipo==NO_IDENTIFICADOR)c.campos.push_back(filho->nome);
        else if(filho->tipo==NO_FUNCAO||filho->tipo==NO_TAREFA) {
            const std::string codigo="__br_metodo_"+c.nome+"_"+filho->nome;
            if(c.metodos.count(filho->nome))falha(filho.get(),"método duplicado "+filho->nome);
            c.metodos[filho->nome]=codigo;
            func(filho.get(),codigo,filho->tipo==NO_TAREFA);
        } else falha(filho.get(),"declaração de classe não suportada no BRC1 v1.1");
    }
    classes.emplace(c.nome,std::move(c));
}
void CompiladorBRC1::expr(const NoAST*n){
    if(!n)falha(n,"expressão ausente");
    switch(n->tipo){
        case NO_NUMERO_INT:opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarInteiro(n->valInteiro))));return;
        case NO_NUMERO_DEC:opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarDecimal(n->valDecimal))));return;
        case NO_TEXTO_LITERAL:opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarTexto(n->valTexto))));return;
        case NO_TEXTO_INTERPOLADO:
            opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarTexto(""))));
            for(const auto& parte:n->filhos) {
                if(!parte)falha(n,"parte ausente na interpolação de texto");
                expr(parte.get());op(BC_ADD);
            }
            return;
        case NO_BOOLEANO:opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarBooleano(n->valBooleano))));return;
        case NO_NULO:opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarNulo())));return;
        case NO_IDENTIFICADOR:opArg(BC_LOAD,static_cast<uint32_t>(texto(nomeGlobal(n->nome))));return;
        case NO_OPERACAO_BINARIA:{
            if(n->filhos.size()!=2)falha(n,"operação binária incompleta");
            if(n->operador=="e") {
                expr(n->filhos[0].get());
                const size_t falso=salto(BC_JUMP_FALSE);
                expr(n->filhos[1].get());op(BC_NOT);op(BC_NOT);
                const size_t fim=salto(BC_JUMP);
                corrigir(falso);
                opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarBooleano(false))));
                corrigir(fim);
                return;
            }
            if(n->operador=="ou") {
                expr(n->filhos[0].get());
                const size_t avaliarDireita=salto(BC_JUMP_FALSE);
                opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarBooleano(true))));
                const size_t fim=salto(BC_JUMP);
                corrigir(avaliarDireita);
                expr(n->filhos[1].get());op(BC_NOT);op(BC_NOT);
                corrigir(fim);
                return;
            }
            expr(n->filhos[0].get());expr(n->filhos[1].get());
            if(n->operador=="contém"){op(BC_CONTAINS);return;}
            static const std::map<std::string,uint8_t> m={{"+",BC_ADD},{"-",BC_SUB},{"*",BC_MUL},{"/",BC_DIV},{"==",BC_EQ},{"!=",BC_NE},{">",BC_GT},{"<",BC_LT},{">=",BC_GE},{"<=",BC_LE}};
            auto i=m.find(n->operador);if(i==m.end())falha(n,"operador não suportado: "+n->operador);op(i->second);return;}
        case NO_OPERACAO_UNARIA:if(n->filhos.empty())falha(n,"operação unária incompleta");expr(n->filhos[0].get());if(n->operador=="-")op(BC_NEG);else if(n->operador=="nao")op(BC_NOT);else falha(n,"operador unário não suportado");return;
        case NO_LISTA_LITERAL:
            for(const auto& item:n->filhos)expr(item.get());
            op(BC_LIST);arg(static_cast<uint32_t>(n->filhos.size()));return;
        case NO_LISTA_COMPREHENSION: {
            if(n->filhos.size()<2)falha(n,"comprehension incompleta");
            const std::string sufixo=std::to_string(temp++);
            const std::string colecao="$br_comp_lista_"+sufixo;
            const std::string resultado="$br_comp_resultado_"+sufixo;
            const std::string indice="$br_comp_indice_"+sufixo;
            op(BC_SCOPE_IN);
            expr(n->filhos[1].get());opArg(BC_STORE,static_cast<uint32_t>(texto(colecao)));
            op(BC_LIST_NEW);opArg(BC_STORE,static_cast<uint32_t>(texto(resultado)));
            opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarInteiro(0))));
            opArg(BC_STORE,static_cast<uint32_t>(texto(indice)));
            opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarNulo())));
            opArg(BC_DEFINE,static_cast<uint32_t>(texto(n->nome)));
            const size_t inicio=out->size();
            opArg(BC_LOAD,static_cast<uint32_t>(texto(indice)));
            opArg(BC_LOAD,static_cast<uint32_t>(texto(colecao)));
            op(BC_PROPERTY);arg(static_cast<uint32_t>(texto("tamanho")));op(BC_LT);
            const size_t fim=salto(BC_JUMP_FALSE);
            opArg(BC_LOAD,static_cast<uint32_t>(texto(colecao)));
            opArg(BC_LOAD,static_cast<uint32_t>(texto(indice)));op(BC_INDEX);
            opArg(BC_STORE,static_cast<uint32_t>(texto(n->nome)));
            size_t pularAdicao=0;
            if(n->filhos.size()>=3&&n->filhos[2]&&!n->filhos[2]->filhos.empty()) {
                expr(n->filhos[2]->filhos[0].get());
                pularAdicao=salto(BC_JUMP_FALSE);
            }
            opArg(BC_LOAD,static_cast<uint32_t>(texto(resultado)));
            expr(n->filhos[0].get());op(BC_LIST_APPEND);
            opArg(BC_STORE,static_cast<uint32_t>(texto(resultado)));
            if(pularAdicao)corrigir(pularAdicao);
            opArg(BC_LOAD,static_cast<uint32_t>(texto(indice)));
            opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarInteiro(1))));
            op(BC_ADD);opArg(BC_STORE,static_cast<uint32_t>(texto(indice)));
            op(BC_JUMP);arg(static_cast<uint32_t>(inicio));
            corrigir(fim);
            opArg(BC_LOAD,static_cast<uint32_t>(texto(resultado)));
            op(BC_SCOPE_OUT);return;
        }
        case NO_REGISTRO_LITERAL:
            for(const auto& item:n->filhos) {
                if(!item||item->filhos.empty())falha(n,"campo de registro inválido");
                expr(item->filhos[0].get());
            }
            op(BC_RECORD);arg(static_cast<uint32_t>(n->filhos.size()));
            for(const auto& item:n->filhos)arg(static_cast<uint32_t>(texto(item->nome)));
            return;
        case NO_ACESSO_PROPRIEDADE:
            if(n->filhos.empty())falha(n,"acesso de propriedade sem receptor");
            if(n->filhos[0]->tipo==NO_IDENTIFICADOR) {
                auto alias=aliasesAtuais.find(n->filhos[0]->nome);
                if(alias!=aliasesAtuais.end()) {
                    const auto& modulo=modulos.at(alias->second);
                    if(!modulo.globais.count(n->valTexto))falha(n,"símbolo '"+n->valTexto+"' não exportado pelo módulo");
                    opArg(BC_LOAD,static_cast<uint32_t>(texto(modulo.prefixo+n->valTexto)));return;
                }
            }
            expr(n->filhos[0].get());op(BC_PROPERTY);arg(static_cast<uint32_t>(texto(n->valTexto)));return;
        case NO_ACESSO_INDICE:
            if(n->filhos.size()!=2)falha(n,"acesso por índice incompleto");
            expr(n->filhos[0].get());expr(n->filhos[1].get());op(BC_INDEX);return;
        case NO_ACESSO_FATIA:
            if(n->filhos.size()!=4)falha(n,"fatia incompleta");
            expr(n->filhos[0].get());expr(n->filhos[1].get());
            expr(n->filhos[2].get());expr(n->filhos[3].get());op(BC_SLICE_STEP);return;
        case NO_AGUARDE:
            if(n->filhos.empty())falha(n,"aguarde sem tarefa");
            expr(n->filhos[0].get());op(BC_AWAIT);return;
        case NO_CHAMADA_METODO:
            if(n->filhos.empty())falha(n,"chamada de método sem receptor");
            expr(n->filhos[0].get());for(size_t i=1;i<n->filhos.size();++i)expr(n->filhos[i].get());
            if(n->filhos[0]->tipo==NO_IDENTIFICADOR) {
                op(BC_METHOD_ROOT);arg(static_cast<uint32_t>(texto(n->nome)));
                arg(static_cast<uint32_t>(n->filhos.size()-1));
                arg(static_cast<uint32_t>(texto(nomeGlobal(n->filhos[0]->nome))));
            } else {
                op(BC_METHOD);arg(static_cast<uint32_t>(texto(n->nome)));
                arg(static_cast<uint32_t>(n->filhos.size()-1));
            }
            return;
        case NO_CHAMADA_FUNCAO:{
            if(n->nome=="__parenteses__"){
                if(n->filhos.empty())falha(n,"chamada sem destino");
                const NoAST* destino=n->filhos[0].get();
                if(destino->tipo==NO_IDENTIFICADOR) {
                    const std::string codigoDestino=nomeGlobal(destino->nome);
                    const bool variavelChamavel=locaisAtuais.count(destino->nome) ||
                        (globaisAtuais.count(destino->nome) && !nomes.count(codigoDestino) && !classes.count(codigoDestino));
                    if(variavelChamavel) {
                        expr(destino);
                        for(size_t i=1;i<n->filhos.size();++i)expr(n->filhos[i].get());
                        op(BC_CALL_VALUE);arg(static_cast<uint32_t>(n->filhos.size()-1));return;
                    }
                    for(size_t i=1;i<n->filhos.size();++i)expr(n->filhos[i].get());
                    op(BC_CALL);arg(static_cast<uint32_t>(texto(codigoDestino)));arg(static_cast<uint32_t>(n->filhos.size()-1));return;
                }
                if(destino->tipo==NO_ACESSO_PROPRIEDADE&&!destino->filhos.empty()) {
                    if(destino->filhos[0]->tipo==NO_IDENTIFICADOR) {
                        auto alias=aliasesAtuais.find(destino->filhos[0]->nome);
                        if(alias!=aliasesAtuais.end()) {
                            const auto& modulo=modulos.at(alias->second);
                            if(!modulo.globais.count(destino->valTexto))falha(n,"símbolo '"+destino->valTexto+"' não exportado pelo módulo");
                            for(size_t i=1;i<n->filhos.size();++i)expr(n->filhos[i].get());
                            op(BC_CALL);arg(static_cast<uint32_t>(texto(modulo.prefixo+destino->valTexto)));arg(static_cast<uint32_t>(n->filhos.size()-1));return;
                        }
                    }
                    expr(destino->filhos[0].get());
                    for(size_t i=1;i<n->filhos.size();++i)expr(n->filhos[i].get());
                    if(destino->filhos[0]->tipo==NO_IDENTIFICADOR) {
                        op(BC_METHOD_ROOT);arg(static_cast<uint32_t>(texto(destino->valTexto)));
                        arg(static_cast<uint32_t>(n->filhos.size()-1));
                        arg(static_cast<uint32_t>(texto(nomeGlobal(destino->filhos[0]->nome))));
                    } else {
                        op(BC_METHOD);arg(static_cast<uint32_t>(texto(destino->valTexto)));
                        arg(static_cast<uint32_t>(n->filhos.size()-1));
                    }
                    return;
                }
                expr(destino);
                for(size_t i=1;i<n->filhos.size();++i)expr(n->filhos[i].get());
                op(BC_CALL_VALUE);arg(static_cast<uint32_t>(n->filhos.size()-1));return;
            }
            for(const auto&a:n->filhos)expr(a.get());
            op(BC_CALL);arg(static_cast<uint32_t>(texto(n->nome)));arg(static_cast<uint32_t>(n->filhos.size()));return;}
        default:falha(n,"expressão ainda não suportada pelo BRC1 v1.1");
    }
}
void CompiladorBRC1::stmt(const NoAST*n){
    if(!n) return;
    linha(n);
    switch(n->tipo){
        case NO_PROGRAMA:for(const auto&x:n->filhos)if(x)stmt(x.get());return;
        case NO_BLOCO:
            op(BC_SCOPE_IN);
            desenrolamentos.push_back({AcaoDesenrolamentoBRC1::Tipo::Escopo,{}});
            for(const auto&x:n->filhos)if(x)stmt(x.get());
            desenrolamentos.pop_back();op(BC_SCOPE_OUT);return;
        case NO_PARE:case NO_PROSSIGA: {
            if(lacos.empty())falha(n,n->tipo==NO_PARE?"'interrompa' só pode ser usado dentro de um laço":"'prossiga' só pode ser usado dentro de um laço");
            desenrolarRegioesLaco();
            const size_t destino=salto(BC_JUMP);
            if(n->tipo==NO_PARE)lacos.back().saltosInterrompa.push_back(destino);
            else lacos.back().saltosProssiga.push_back(destino);
            return;
        }
        case NO_DECLARACAO:case NO_CONSTANTE:
            if(n->filhos.empty())falha(n,"declaração sem valor");
            expr(n->filhos[0].get());opArg(BC_DEFINE,static_cast<uint32_t>(texto(nomeGlobal(n->nome))));return;
        case NO_ATRIBUICAO:
            if(n->nome=="__propriedade__"||n->nome=="__indice__"||n->nome=="__fatia__") {
                if(n->filhos.size()!=2||!n->filhos[0]||n->filhos[0]->filhos.empty())
                    falha(n,"atribuição inválida");
                if(n->nome=="__indice__"&&n->filhos[0]->tipo!=NO_ACESSO_INDICE)
                    falha(n,"alvo de índice inválido");
                if(n->nome=="__propriedade__"&&n->filhos[0]->tipo!=NO_ACESSO_PROPRIEDADE)
                    falha(n,"alvo de propriedade inválido");
                if(n->nome=="__fatia__"&&n->filhos[0]->tipo!=NO_ACESSO_FATIA)
                    falha(n,"alvo de fatia inválido");
                const NoAST* receptor=n->filhos[0]->filhos[0].get();
                if(n->nome=="__fatia__") {
                    const NoAST* fatia=n->filhos[0].get();
                    if(fatia->filhos.size()!=4||receptor->tipo!=NO_IDENTIFICADOR)
                        falha(n,"atribuição por fatia exige variável de lista ou texto");
                    expr(receptor);
                    expr(fatia->filhos[1].get());expr(fatia->filhos[2].get());
                    expr(fatia->filhos[3].get());expr(n->filhos[1].get());
                    op(BC_SET_SLICE_ROOT);
                    arg(static_cast<uint32_t>(texto(nomeGlobal(receptor->nome))));return;
                }
                if(n->nome=="__indice__") {
                    if(n->filhos[0]->tipo!=NO_ACESSO_INDICE||n->filhos[0]->filhos.size()!=2)
                        falha(n,"atribuição por índice inválida");
                    const NoAST* indice=n->filhos[0].get();
                    if(indice->filhos[0]->tipo!=NO_IDENTIFICADOR)
                        falha(n,"atribuição por índice exige variável de lista");
                    expr(indice->filhos[0].get());expr(indice->filhos[1].get());expr(n->filhos[1].get());
                    op(BC_SET_INDEX_ROOT);
                    arg(static_cast<uint32_t>(texto(nomeGlobal(indice->filhos[0]->nome))));return;
                }
                if(receptor->tipo==NO_IDENTIFICADOR) {
                    expr(receptor);expr(n->filhos[1].get());
                    op(BC_SET_PROPERTY_ROOT);
                    arg(static_cast<uint32_t>(texto(n->filhos[0]->valTexto)));
                    arg(static_cast<uint32_t>(texto(nomeGlobal(receptor->nome))));return;
                }
                expr(receptor);expr(n->filhos[1].get());
                op(BC_SET_PROPERTY);arg(static_cast<uint32_t>(texto(n->filhos[0]->valTexto)));return;
            }
            if(n->filhos.empty())falha(n,"atribuição sem valor");
            expr(n->filhos[0].get());opArg(BC_STORE,static_cast<uint32_t>(texto(nomeGlobal(n->nome))));return;
        case NO_LANCE:
            if(n->filhos.empty())opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarTexto("Erro lançado"))));
            else expr(n->filhos[0].get());
            op(BC_THROW);return;
        case NO_MOSTRE:if(n->filhos.empty())falha(n,"mostre sem expressão");expr(n->filhos[0].get());op(BC_PRINT);return;
        case NO_EXPRESSAO_STMT:if(!n->filhos.empty()){expr(n->filhos[0].get());op(BC_POP);}return;
        case NO_DEVOLVA:if(!emFuncao)falha(n,"devolva fora de função");if(n->filhos.empty())opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarNulo())));else expr(n->filhos[0].get());op(BC_RETURN);return;
        case NO_CONTRATO:return;
        case NO_CLASSE:opArg(BC_CLASS,static_cast<uint32_t>(texto(nomeGlobal(n->nome))));return;
        case NO_IMPORTAR: {
            auto it=importsAtuais.find(n->valTexto);
            if(it==importsAtuais.end())falha(n,"importação fora do escopo de módulo ou caminho não resolvido");
            opArg(BC_IMPORT,it->second);return;
        }
        case NO_FUNCAO:case NO_TAREFA: {
            const std::string codigo="__br_closure_"+std::to_string(temp++)+"_"+n->nome;
            func(n,codigo,n->tipo==NO_TAREFA);
            opArg(BC_MAKE_CLOSURE,static_cast<uint32_t>(texto(codigo)));
            opArg(BC_DEFINE,static_cast<uint32_t>(texto(nomeGlobal(n->nome))));
            return;
        }
        case NO_EXECUTE_PARALELO: {
            if(n->filhos.empty()||!n->filhos[0])falha(n,"bloco paralelo ausente");
            const auto& instrucoes=n->filhos[0]->filhos;
            if(instrucoes.size()>1024)falha(n,"limite de 1024 instruções paralelas excedido");
            std::vector<std::string> nomesParalelos;
            nomesParalelos.reserve(instrucoes.size());
            for(const auto& instrucao:instrucoes) {
                if(!instrucao)continue;
                const std::string nome="__br_paralelo_"+std::to_string(temp++);
                if(!nomes.insert(nome).second)falha(n,"nome interno de execução paralela duplicado");
                FuncaoBC unidade;unidade.nome=nome;
                auto* saidaAnterior=out;const bool funcaoAnterior=emFuncao;
                std::vector<ContextoLacoBRC1> lacosAnteriores;lacos.swap(lacosAnteriores);
                std::vector<AcaoDesenrolamentoBRC1> desenrolamentosAnteriores;desenrolamentos.swap(desenrolamentosAnteriores);
                out=&unidade.codigo;emFuncao=false;
                stmt(instrucao.get());
                op(BC_HALT);
                out=saidaAnterior;emFuncao=funcaoAnterior;
                lacos.swap(lacosAnteriores);desenrolamentos.swap(desenrolamentosAnteriores);
                funcoes.push_back(std::move(unidade));
                nomesParalelos.push_back(nome);
            }
            op(BC_PARALLEL);arg(static_cast<uint32_t>(nomesParalelos.size()));
            for(const auto& nome:nomesParalelos)
                arg(static_cast<uint32_t>(texto(nome)));
            op(BC_POP);
            return;
        }
        case NO_YIELD:
            if(!emFuncao)falha(n,"yield fora de função");
            if(n->filhos.empty())opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarNulo())));
            else expr(n->filhos[0].get());
            op(BC_YIELD);return;
        case NO_SE:{
            if(n->filhos.size()<2) falha(n,"se incompleto");
            expr(n->filhos[0].get());
            size_t noSenao=salto(BC_JUMP_FALSE);
            stmt(n->filhos[1].get());
            if(n->filhos.size()>2&&n->filhos[2]){
                size_t fim=salto(BC_JUMP);
                corrigir(noSenao);
                stmt(n->filhos[2].get());
                corrigir(fim);
            } else {
                corrigir(noSenao);
            }
            return;
        }
        case NO_ENQUANTO:{
            if(n->filhos.size()<2)falha(n,"enquanto incompleto");
            const size_t inicio=out->size();expr(n->filhos[0].get());const size_t fim=salto(BC_JUMP_FALSE);
            entrarLaco();stmt(n->filhos[1].get());op(BC_JUMP);arg(static_cast<uint32_t>(inicio));
            corrigir(fim);const size_t saida=out->size();resolverLaco(inicio,saida);return;}
        case NO_PARA_CADA: {
            if(n->filhos.size()<2)falha(n,"para cada incompleto");
            const std::string sufixo=std::to_string(temp++);
            const std::string colecao="$br_para_colecao_"+sufixo,indice="$br_para_indice_"+sufixo;
            op(BC_SCOPE_IN);
            expr(n->filhos[0].get());opArg(BC_STORE,static_cast<uint32_t>(texto(colecao)));
            opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarInteiro(0))));
            opArg(BC_STORE,static_cast<uint32_t>(texto(indice)));
            opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarNulo())));
            opArg(BC_DEFINE,static_cast<uint32_t>(texto(n->nome)));
            const size_t inicio=out->size();
            opArg(BC_LOAD,static_cast<uint32_t>(texto(colecao)));
            opArg(BC_LOAD,static_cast<uint32_t>(texto(indice)));
            op(BC_ITER_NEXT);
            const size_t fim=salto(BC_JUMP_FALSE);
            opArg(BC_STORE,static_cast<uint32_t>(texto(n->nome)));
            entrarLaco();stmt(n->filhos[1].get());
            const size_t destinoProssiga=out->size();
            opArg(BC_LOAD,static_cast<uint32_t>(texto(indice)));
            opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarInteiro(1))));
            op(BC_ADD);opArg(BC_STORE,static_cast<uint32_t>(texto(indice)));
            op(BC_JUMP);arg(static_cast<uint32_t>(inicio));corrigir(fim);
            op(BC_POP);
            const size_t saida=out->size();resolverLaco(destinoProssiga,saida);
            op(BC_SCOPE_OUT);return;
        }
        case NO_CONTE: {
            if(n->filhos.size()<3)falha(n,"conte incompleto");
            const std::string sufixo=std::to_string(temp++);
            const std::string atual="$br_conte_atual_"+sufixo,fimValor="$br_conte_fim_"+sufixo;
            op(BC_SCOPE_IN);
            expr(n->filhos[0].get());opArg(BC_STORE,static_cast<uint32_t>(texto(atual)));
            expr(n->filhos[1].get());opArg(BC_STORE,static_cast<uint32_t>(texto(fimValor)));
            opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarNulo())));
            opArg(BC_DEFINE,static_cast<uint32_t>(texto(n->nome)));
            const size_t inicio=out->size();
            opArg(BC_LOAD,static_cast<uint32_t>(texto(atual)));
            opArg(BC_LOAD,static_cast<uint32_t>(texto(fimValor)));op(BC_LE);
            const size_t fim=salto(BC_JUMP_FALSE);
            opArg(BC_LOAD,static_cast<uint32_t>(texto(atual)));
            opArg(BC_STORE,static_cast<uint32_t>(texto(n->nome)));
            entrarLaco();stmt(n->filhos[2].get());
            const size_t destinoProssiga=out->size();
            opArg(BC_LOAD,static_cast<uint32_t>(texto(atual)));
            opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarInteiro(1))));
            op(BC_ADD);opArg(BC_STORE,static_cast<uint32_t>(texto(atual)));
            op(BC_JUMP);arg(static_cast<uint32_t>(inicio));corrigir(fim);
            const size_t saida=out->size();resolverLaco(destinoProssiga,saida);
            op(BC_SCOPE_OUT);return;
        }
        case NO_REPITA:{
            if(n->filhos.size()<2) falha(n,"repita incompleto");
            op(BC_SCOPE_IN);
            std::string v="$br_repeat_"+std::to_string(temp++);
            expr(n->filhos[0].get());
            opArg(BC_STORE,static_cast<uint32_t>(texto(v)));
            size_t inicio=out->size();
            opArg(BC_LOAD,static_cast<uint32_t>(texto(v)));
            opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarInteiro(0))));
            op(BC_GT);
            size_t fim=salto(BC_JUMP_FALSE);
            entrarLaco();
            stmt(n->filhos[1].get());
            const size_t destinoProssiga=out->size();
            opArg(BC_LOAD,static_cast<uint32_t>(texto(v)));
            opArg(BC_CONST,static_cast<uint32_t>(constante(Valor::criarInteiro(1))));
            op(BC_SUB);
            opArg(BC_STORE,static_cast<uint32_t>(texto(v)));
            op(BC_JUMP);
            arg(static_cast<uint32_t>(inicio));
            corrigir(fim);
            const size_t saida=out->size();
            resolverLaco(destinoProssiga,saida);
            op(BC_SCOPE_OUT);
            return;
        }
        case NO_TENTE_CAPTURE: {
            if(n->filhos.empty())falha(n,"tente sem bloco");
            if(n->filhos.size()<2||!n->filhos[1])falha(n,"tente no BRC1 exige um bloco capture");
            op(BC_TRY_BEGIN);const size_t handler=out->size();arg(0);
            arg(static_cast<uint32_t>(texto(n->nome.empty()?"erro":n->nome)));
            desenrolamentos.push_back({AcaoDesenrolamentoBRC1::Tipo::Captura,{}});
            stmt(n->filhos[0].get());desenrolamentos.pop_back();op(BC_TRY_END);
            const size_t fim=salto(BC_JUMP);
            corrigir(handler);stmt(n->filhos[1].get());corrigir(fim);return;
        }
        case NO_CONTEXT_MANAGER: {
            if(n->filhos.size()<2)falha(n,"contexto incompleto");
            const std::string recurso="$br_contexto_"+std::to_string(temp++);
            const std::string erro="$br_contexto_erro_"+std::to_string(temp++);
            op(BC_SCOPE_IN);
            expr(n->filhos[0].get());opArg(BC_STORE,static_cast<uint32_t>(texto(recurso)));
            op(BC_CONTEXT_ENTER);
            arg(static_cast<uint32_t>(texto(recurso)));
            arg(static_cast<uint32_t>(texto(n->nome)));
            op(BC_TRY_BEGIN);const size_t handler=out->size();arg(0);
            arg(static_cast<uint32_t>(texto(erro)));
            desenrolamentos.push_back({AcaoDesenrolamentoBRC1::Tipo::Contexto,recurso});
            stmt(n->filhos[1].get());desenrolamentos.pop_back();op(BC_TRY_END);
            op(BC_CONTEXT_EXIT);arg(static_cast<uint32_t>(texto(recurso)));
            op(BC_SCOPE_OUT);
            const size_t fim=salto(BC_JUMP);
            corrigir(handler);
            op(BC_CONTEXT_EXIT);arg(static_cast<uint32_t>(texto(recurso)));
            op(BC_SCOPE_OUT);op(BC_RETHROW);corrigir(fim);return;
        }
        case NO_ESPERE:
            if(n->filhos.empty())falha(n,"espere sem condição");
            expr(n->filhos[0].get());
            if(n->filhos.size()>1){expr(n->filhos[1].get());op(BC_EQ);}
            op(BC_ASSERT);return;
        default:falha(n,"instrução ainda não suportada pelo BRC1 v1");
    }
}

class VMBRC1 {
    std::vector<Valor> constantes;std::map<std::string,FuncaoBC> funcoes;std::map<std::string,ClasseBC> classes;
    std::vector<ModuloRuntimeBC> modulos;std::vector<uint8_t> estadoModulos;
    std::vector<uint8_t> principal;int depth=0;
    static uint32_t read32(const std::vector<uint8_t>&c,size_t&ip){if(ip+4>c.size())throw std::runtime_error("Bytecode truncado");uint32_t v=(uint32_t(c[ip])<<24)|(uint32_t(c[ip+1])<<16)|(uint32_t(c[ip+2])<<8)|c[ip+3];ip+=4;return v;}
    const Valor& cst(uint32_t i)const{if(i>=constantes.size())throw std::runtime_error("Índice de constante inválido");return constantes[i];}
    static Valor pop(std::vector<Valor>&s){if(s.empty())throw std::runtime_error("Pilha BRC1 vazia");Valor v=std::move(s.back());s.pop_back();return v;}
    static void validar(const std::vector<uint8_t>&c,size_t nc,size_t nmods=static_cast<size_t>(-1)){
        std::set<size_t> limites;std::vector<uint32_t> saltos;size_t ip=0;
        while(ip<c.size()){limites.insert(ip);uint8_t o=c[ip++];auto a=[&](){return read32(c,ip);};
            switch(o){
                case BC_LINE:(void)a();break;
                case BC_CONST:case BC_LOAD:case BC_STORE:case BC_PROPERTY:case BC_SET_PROPERTY:case BC_CLASS:{if(a()>=nc)throw std::runtime_error("BRC1: constante referenciada não existe");break;}
                case BC_SET_PROPERTY_ROOT:{uint32_t prop=a(),root=a();if(prop>=nc||root>=nc)throw std::runtime_error("BRC1: constante de atribuição inválida");break;}
                case BC_CONTEXT_ENTER:{uint32_t recurso=a(),variavel=a();if(recurso>=nc||variavel>=nc)throw std::runtime_error("BRC1: metadado de contexto inválido");break;}
                case BC_CONTEXT_EXIT:{if(a()>=nc)throw std::runtime_error("BRC1: receptor de contexto inválido");break;}
                case BC_DEFINE:{if(a()>=nc)throw std::runtime_error("BRC1: variável declarada inválida");break;}
                case BC_SET_INDEX_ROOT:case BC_SET_SLICE_ROOT:{if(a()>=nc)throw std::runtime_error("BRC1: variável de lista inválida");break;}
                case BC_CALL:case BC_METHOD:{uint32_t i=a();(void)a();if(i>=nc)throw std::runtime_error("BRC1: nome de função/método inválido");break;}
                case BC_MAKE_CLOSURE:{if(a()>=nc)throw std::runtime_error("BRC1: nome de closure inválido");break;}
                case BC_CALL_VALUE:{uint32_t count=a();if(count>MAX_PILHA)throw std::runtime_error("BRC1: argumentos de closure excedem o limite");break;}
                case BC_METHOD_ROOT:{uint32_t metodo=a();(void)a();uint32_t raiz=a();if(metodo>=nc||raiz>=nc)throw std::runtime_error("BRC1: metadados de método mutável inválidos");break;}
                case BC_PARALLEL:{uint32_t total=a();if(total>1024)throw std::runtime_error("BRC1: instruções paralelas demais");for(uint32_t i=0;i<total;++i)if(a()>=nc)throw std::runtime_error("BRC1: função paralela inválida");break;}
                case BC_JUMP:case BC_JUMP_FALSE:saltos.push_back(a());break;
                case BC_TRY_BEGIN:{saltos.push_back(a());if(a()>=nc)throw std::runtime_error("BRC1: variável de captura inválida");break;}
                case BC_IMPORT:{uint32_t id=a();if(nmods!=static_cast<size_t>(-1)&&id>=nmods)throw std::runtime_error("BRC1: índice de módulo inválido");break;}
                case BC_LIST:case BC_RECORD:{uint32_t total=a();if(total>100000)throw std::runtime_error("BRC1: coleção grande demais");if(o==BC_RECORD)for(uint32_t i=0;i<total;++i)if(a()>=nc)throw std::runtime_error("BRC1: chave de registro inválida");break;}
                case BC_INDEX:case BC_POP:case BC_ADD:case BC_SUB:case BC_MUL:case BC_DIV:case BC_EQ:case BC_NE:case BC_GT:case BC_LT:case BC_GE:case BC_LE:case BC_NEG:case BC_NOT:case BC_PRINT:case BC_RETURN:case BC_ASSERT:case BC_HALT:case BC_SCOPE_IN:case BC_SCOPE_OUT:
                case BC_LIST_NEW:case BC_LIST_APPEND:case BC_AWAIT:case BC_YIELD:case BC_TRY_END:case BC_RETHROW:case BC_THROW:case BC_ITER_NEXT:case BC_CONTAINS:case BC_SLICE:case BC_SLICE_STEP:break;
                default:throw std::runtime_error("BRC1: opcode inválido "+std::to_string(o));
            }}
        limites.insert(c.size());for(uint32_t d:saltos)if(d>c.size()||!limites.count(d))throw std::runtime_error("BRC1: destino de salto inválido");
    }
    Valor executarFuncaoBC(const FuncaoBC& funcao,std::map<std::string,Valor>& globals,
                           std::map<std::string,Valor> local,
                           const EscoposCompartilhadosBRC1& ambientesCapturados = {}) {
        struct ContextoExecucaoBC {
            VMBRC1 trabalhador;
            std::vector<uint8_t> codigo;
            std::map<std::string,Valor> globais;
            std::map<std::string,Valor> locais;
            EscoposCompartilhadosBRC1 ambientes;
        };

        if(funcao.geradora) {
            auto contexto = std::make_shared<ContextoExecucaoBC>();
            contexto->trabalhador = *this;
            contexto->codigo = funcao.codigo;
            contexto->globais = globals;
            contexto->locais = std::move(local);
            contexto->ambientes = ambientesCapturados;

            auto gerador = std::make_shared<GeradorBR>();
            gerador->rastrearCapturas = [contexto](const CallbackValorRastreadoBR& callback) {
                for (const auto& item : contexto->globais) callback(item.second);
                for (const auto& item : contexto->locais) callback(item.second);
                for (const auto& ambiente : contexto->ambientes)
                    if (ambiente) for (const auto& item : *ambiente) callback(item.second);
            };
            gerador->produtor = [contexto](GeradorBR* estado) mutable {
                GuardaTrabalhadorBR guardaTrabalhador;
                auto vm = contexto->trabalhador;
                auto globaisGerador = contexto->globais;
                auto locaisGerador = contexto->locais;
                (void)vm.executar(contexto->codigo, globaisGerador, &locaisGerador,
                    true, estado, contexto->ambientes);
            };
            return Valor::criarGerador(std::move(gerador));
        }
        if(funcao.tarefa) {
            auto contexto = std::make_shared<ContextoExecucaoBC>();
            contexto->trabalhador = *this;
            contexto->codigo = funcao.codigo;
            contexto->globais = globals;
            contexto->locais = std::move(local);
            contexto->ambientes = ambientesCapturados;

            auto tarefa = std::make_shared<TarefaBR>();
            tarefa->rastrearCapturas = [contexto](const CallbackValorRastreadoBR& callback) {
                for (const auto& item : contexto->globais) callback(item.second);
                for (const auto& item : contexto->locais) callback(item.second);
                for (const auto& ambiente : contexto->ambientes)
                    if (ambiente) for (const auto& item : *ambiente) callback(item.second);
            };
            tarefa->futuro = std::async(std::launch::async, [contexto]() mutable {
                GuardaTrabalhadorBR guardaTrabalhador;
                return contexto->trabalhador.executar(contexto->codigo, contexto->globais,
                    &contexto->locais, true, nullptr, contexto->ambientes);
            }).share();
            return Valor::criarTarefa(tarefa);
        }
        return executar(funcao.codigo,globals,&local,true,nullptr,ambientesCapturados);
    }
    Valor chamarMetodo(Valor&obj,const std::string&nome,const std::vector<Valor>&args,std::map<std::string,Valor>&globals) {
        if(obj.tipo==VAL_INTEIRO) {
            std::vector<Valor> chamada;
            if((nome=="obter"||nome=="postar"||nome=="put"||nome=="deletar"||nome=="remover"||nome=="patch")&&args.size()==2) {
                const std::string verbo=nome=="obter"?"GET":(nome=="postar"?"POST":(nome=="put"?"PUT":((nome=="deletar"||nome=="remover")?"DELETE":"PATCH")));
                chamada={obj,Valor::criarTexto(verbo),args[0],args[1]};
                return chamar("servidor_rota",chamada,globals);
            }
            if(nome=="rota"&&args.size()==3) {
                chamada={obj,args[0],args[1],args[2]};
                return chamar("servidor_rota",chamada,globals);
            }
            if(nome=="middleware"&&args.size()==1) {
                chamada={obj,args[0]};
                return chamar("servidor_middleware",chamada,globals);
            }
            if(nome=="websocket"&&args.size()==2) {
                chamada={obj,args[0],args[1]};
                return chamar("servidor_websocket",chamada,globals);
            }
            if((nome=="inicie"||nome=="iniciar")&&args.empty())
                return chamar("servidor_iniciar",std::vector<Valor>{obj},globals);
            if((nome=="pare"||nome=="parar")&&args.empty())
                return chamar("servidor_parar",std::vector<Valor>{obj},globals);
            if((nome=="rodando"||nome=="esta_rodando")&&args.empty())
                return chamar("servidor_rodando",std::vector<Valor>{obj},globals);
            if(nome=="porta"&&args.empty())
                return chamar("servidor_porta",std::vector<Valor>{obj},globals);
        }
        if(obj.tipo==VAL_INSTANCIA&&obj.classe) {
            auto m=obj.classe->metodos.find(nome);
            if(m==obj.classe->metodos.end()||!m->second)throw ErroRuntime("Método '"+nome+"' não encontrado");
            auto f=funcoes.find(m->second->nome);if(f==funcoes.end())throw ErroRuntime("Código do método ausente no BRC1");
            if(args.size()!=f->second.params.size())throw ErroRuntime("Quantidade incorreta de argumentos para "+nome);
            std::map<std::string,Valor> local;local["isto"]=obj;
            for(size_t i=0;i<args.size();++i)local[f->second.params[i]]=args[i];
            return executarFuncaoBC(f->second,globals,std::move(local));
        }
        if(obj.tipo==VAL_LISTA) {
            if((nome=="tamanho"||nome=="comprimento")&&args.empty())return Valor::criarInteiro(static_cast<int64_t>(obj.lista.size()));
            if((nome=="adicionar"||nome=="adicione")&&args.size()==1){obj.lista.push_back(args[0]);return obj;}
            if(nome=="definir"&&args.size()==2){int i=static_cast<int>(args[0].paraNumero());if(i<0||i>=static_cast<int>(obj.lista.size()))throw ErroRuntime("Índice fora da lista");obj.lista.definir(static_cast<size_t>(i), args[1]);return args[1];}
            if(nome=="inserir"&&args.size()==2){int i=static_cast<int>(args[0].paraNumero());if(i<0||i>static_cast<int>(obj.lista.size()))throw ErroRuntime("Índice fora da lista");obj.lista.insert(obj.lista.begin()+i,args[1]);return obj;}
            if(nome=="remover"&&args.size()==1){int i=static_cast<int>(args[0].paraNumero());if(i<0||i>=static_cast<int>(obj.lista.size()))throw ErroRuntime("Índice fora da lista");Valor removido=obj.lista[static_cast<size_t>(i)];obj.lista.erase(obj.lista.begin()+i);return removido;}
            if(nome=="limpar"&&args.empty()){obj.lista.clear();return Valor::criarNulo();}
            if(nome=="contem"&&args.size()==1)return Valor::criarBooleano(std::any_of(obj.lista.begin(),obj.lista.end(),[&](const Valor& item){return item.paraTexto()==args[0].paraTexto();}));
            if(nome=="obter"&&args.size()==1){int i=static_cast<int>(args[0].paraNumero());if(i<0||i>=static_cast<int>(obj.lista.size()))throw ErroRuntime("Índice fora da lista");return obj.lista[static_cast<size_t>(i)];}
            if(nome=="primeiro"&&args.empty())return obj.lista.empty()?Valor::criarNulo():obj.lista.front();
            if(nome=="ultimo"&&args.empty())return obj.lista.empty()?Valor::criarNulo():obj.lista.back();
        }
        if(obj.tipo==VAL_TUPLA) {
            if((nome=="tamanho"||nome=="comprimento")&&args.empty())
                return Valor::criarInteiro(static_cast<int64_t>(obj.lista.size()));
            if(nome=="obter"&&args.size()==1) {
                const int64_t i=static_cast<int64_t>(args[0].paraNumero());
                if(i<0||static_cast<size_t>(i)>=obj.lista.size())throw ErroRuntime("Índice fora da tupla");
                return obj.lista[static_cast<size_t>(i)];
            }
            if(nome=="primeiro"&&args.empty())return obj.lista.empty()?Valor::criarNulo():obj.lista.front();
            if(nome=="ultimo"&&args.empty())return obj.lista.empty()?Valor::criarNulo():obj.lista.back();
            if(nome=="para_lista"&&args.empty()) {
                Valor lista=Valor::criarLista();for(const auto& item:obj.lista)lista.lista.push_back(item);return lista;
            }
            if(nome=="definir"||nome=="adicionar"||nome=="inserir"||nome=="remover"||nome=="limpar")
                throw ErroRuntime("Tuplas são imutáveis");
        }
        if(obj.tipo==VAL_CONJUNTO) {
            if((nome=="tamanho"||nome=="comprimento")&&args.empty())
                return Valor::criarInteiro(static_cast<int64_t>(obj.lista.size()));
            if(nome=="vazio"&&args.empty())return Valor::criarBooleano(obj.lista.empty());
            if(nome=="contem"&&args.size()==1)return Valor::criarBooleano(valorContemBR(obj,args[0]));
            if((nome=="adicionar"||nome=="adicione")&&args.size()==1){inserirElementoConjuntoBR(obj,args[0]);return obj;}
            if(nome=="remover"&&args.size()==1) {
                for(size_t i=0;i<obj.lista.size();++i)if(mesmoElementoConjuntoBR(obj.lista[i],args[0])) {
                    obj.lista.erase(obj.lista.begin()+static_cast<std::ptrdiff_t>(i));return Valor::criarBooleano(true);
                }
                return Valor::criarBooleano(false);
            }
            if(nome=="limpar"&&args.empty()){obj.lista.clear();return obj;}
            if((nome=="uniao"||nome=="intersecao"||nome=="diferenca")&&args.size()==1) {
                if(args[0].tipo!=VAL_CONJUNTO)throw ErroRuntime("Operação entre conjuntos exige outro conjunto");
                Valor resultado=Valor::criarConjunto();
                for(const auto& item:obj.lista) {
                    const bool existe=valorContemBR(args[0],item);
                    if(nome=="uniao"||(nome=="intersecao"&&existe)||(nome=="diferenca"&&!existe))
                        inserirElementoConjuntoBR(resultado,item);
                }
                if(nome=="uniao")for(const auto& item:args[0].lista)inserirElementoConjuntoBR(resultado,item);
                return resultado;
            }
            if(nome=="para_lista"&&args.empty()) {
                Valor lista=Valor::criarLista();for(const auto& item:obj.lista)lista.lista.push_back(item);return lista;
            }
            if(nome=="para_tupla"&&args.empty())
                return criarTuplaDeValoresBR(std::vector<Valor>(obj.lista.begin(),obj.lista.end()));
        }
        if(obj.tipo==VAL_MAPA) {
            if((nome=="tamanho"||nome=="comprimento")&&args.empty())
                return Valor::criarInteiro(static_cast<int64_t>(obj.lista.size()/2));
            if(nome=="vazio"&&args.empty())return Valor::criarBooleano(obj.lista.empty());
            if((nome=="obter"||nome=="get")&&args.size()==1)return obterMapaBR(obj,args[0]);
            if(nome=="definir"&&args.size()==2){definirMapaBR(obj,args[0],args[1]);return args[1];}
            if((nome=="contem"||nome=="contem_chave")&&args.size()==1)
                return Valor::criarBooleano(localizarChaveMapaBR(obj,args[0])!=static_cast<size_t>(-1));
            if(nome=="remover"&&args.size()==1)return Valor::criarBooleano(removerMapaBR(obj,args[0]));
            if(nome=="limpar"&&args.empty()){obj.lista.clear();return obj;}
            if(nome=="chaves"&&args.empty()) {
                Valor lista=Valor::criarLista();
                for(size_t i=0;i+1<obj.lista.size();i+=2)lista.lista.push_back(obj.lista[i]);
                return lista;
            }
            if(nome=="valores"&&args.empty()) {
                Valor lista=Valor::criarLista();
                for(size_t i=1;i+1<obj.lista.size();i+=2)lista.lista.push_back(obj.lista[i]);
                return lista;
            }
            if(nome=="entradas"&&args.empty()) {
                Valor lista=Valor::criarLista();
                for(size_t i=0;i+1<obj.lista.size();i+=2)
                    lista.lista.push_back(criarTuplaDeValoresBR({obj.lista[i],obj.lista[i+1]}));
                return lista;
            }
            if(nome=="para_registro"&&args.empty()) {
                Valor registro=Valor::criarRegistro();
                for(size_t i=0;i+1<obj.lista.size();i+=2) {
                    if(obj.lista[i].tipo!=VAL_TEXTO)throw ErroRuntime("para_registro exige chaves textuais");
                    registro.registro.definir(obj.lista[i].texto,obj.lista[i+1]);
                }
                return registro;
            }
        }
        if(obj.tipo==VAL_REGISTRO) {
            if((nome=="tamanho"||nome=="comprimento")&&args.empty())return Valor::criarInteiro(static_cast<int64_t>(obj.registro.size()));
            if(nome=="obter"&&args.size()==1){auto i=obj.registro.find(args[0].paraTexto());return i==obj.registro.end()?Valor::criarNulo():i->second;}
        }
        if(obj.tipo==VAL_TEXTO) {
            if((nome=="pontos_quebra_linha"||nome=="pontos_quebra_obrigatorios")&&args.empty()) {
                Valor resultado=Valor::criarLista();
                const auto oportunidades=unicode18::lineBreakOpportunities(obj.texto);
                for(const auto& oportunidade:oportunidades)
                    if(nome=="pontos_quebra_linha"||oportunidade.mandatory)
                        resultado.lista.push_back(Valor::criarInteiro(static_cast<int64_t>(oportunidade.byteOffset)));
                return resultado;
            }
            if(nome=="frases"&&args.empty()) {
                Valor resultado=Valor::criarLista();
                for(const auto& frase:unicode18::sentences(obj.texto))
                    resultado.lista.push_back(Valor::criarTexto(frase));
                return resultado;
            }
            if(nome=="palavras"&&args.empty()) {
                Valor resultado=Valor::criarLista();
                for(const auto& palavra:unicode18::words(obj.texto))
                    resultado.lista.push_back(Valor::criarTexto(palavra));
                return resultado;
            }
            if((nome=="tamanho"||nome=="comprimento")&&args.empty())return Valor::criarInteiro(quantidadeGrafemasUTF8BR(obj.texto,0));
            if(nome=="normalizar"&&args.size()==1) {
                try { return Valor::criarTexto(unicode18::normalizeUtf8(obj.texto,args[0].paraTexto())); }
                catch(const std::exception& e) { throw ErroRuntime(e.what()); }
            }
            if(nome=="contem"&&args.size()==1)return Valor::criarBooleano(obj.texto.find(args[0].paraTexto())!=std::string::npos);
        }
        throw ErroRuntime("Método '"+nome+"' não disponível para esse objeto");
    }
    Valor instanciar(const std::shared_ptr<ClasseBR>&cls,const std::vector<Valor>&args,std::map<std::string,Valor>&globals) {
        if(!cls)throw ErroRuntime("Classe BRC1 inválida");
        Valor obj=Valor::criarInstancia(cls);std::string ctor;
        if(cls->metodos.count("construtor"))ctor="construtor";
        else if(cls->metodos.count("inicializar"))ctor="inicializar";
        else if(cls->metodos.count("__init__"))ctor="__init__";
        if(!ctor.empty())chamarMetodo(obj,ctor,args,globals);
        else if(!args.empty())throw ErroRuntime("Classe '"+cls->nome+"' não possui construtor");
        return obj;
    }
    Valor chamar(const std::string&name,const std::vector<Valor>&args,std::map<std::string,Valor>&globals){
        if(name=="coletar_lixo"&&args.empty())
            return Valor::criarInteiro(static_cast<int64_t>(GerenciadorMemoriaBR::coletarClosuresBRC1()));
        auto f=funcoes.find(name);
        if(f!=funcoes.end()){
            if(args.size()!=f->second.params.size())throw ErroRuntime("Quantidade incorreta de argumentos para "+name);
            if(++depth>MAX_CALL_DEPTH){--depth;throw ErroRuntime("Limite de recursão excedido");}
            struct G{int&x;~G(){--x;}}g{depth};
            const bool inicializadorModulo=std::any_of(modulos.begin(),modulos.end(),
                [&](const ModuloRuntimeBC& modulo){return modulo.initFunction==name;});
            if(inicializadorModulo)
                return executar(f->second.codigo,globals,nullptr,true);
            std::map<std::string,Valor>local;
            for(size_t i=0;i<args.size();++i)local[f->second.params[i]]=args[i];
            return executarFuncaoBC(f->second,globals,std::move(local));
        }
        auto x=globals.find(name);
        if(x!=globals.end()&&x->second.tipo==VAL_CLASSE&&x->second.classe)return instanciar(x->second.classe,args,globals);
        Valor resultadoSQLite;
        if(chamarBuiltinSQLite(name,args,resultadoSQLite)) return resultadoSQLite;

        // ==== GUI nativa (mesmo contrato da VM interpretada) ====
        if(name=="gui_criar_janela" && args.size()==3)
            return Valor::criarBooleano(obterServicoGUIBR().criarJanela(
                args[0].paraTexto(),static_cast<int>(args[1].paraNumero()),
                static_cast<int>(args[2].paraNumero())));
        if(name=="gui_adicionar_botao" && (args.size()==4 || args.size()==5)) {
            std::function<void()> acao;
            if(args.size()==5) {
                if(args[4].tipo!=VAL_TEXTO)
                    throw ErroRuntime("O evento do botão deve ser informado pelo nome da função");
                const std::string nomeEvento=args[4].texto;
                if(!funcoes.count(nomeEvento))
                    throw ErroRuntime("Função de evento '"+nomeEvento+"' não foi compilada no BRC1");
                if(!funcoes.at(nomeEvento).params.empty())
                    throw ErroRuntime("A função de evento do botão não pode exigir parâmetros");
                VMBRC1 modelo=*this;
                const auto ambienteClique=globals;
                acao=[modelo,ambienteClique,nomeEvento]() mutable {
                    GuardaTrabalhadorBR guardaTrabalhador;
                    VMBRC1 trabalhador=modelo;
                    auto ambienteEvento=ambienteClique;
                    (void)trabalhador.chamar(nomeEvento,{},ambienteEvento);
                };
            }
            return Valor::criarBooleano(obterServicoGUIBR().adicionarBotao(
                args[0].paraTexto(),args[1].paraTexto(),
                static_cast<int>(args[2].paraNumero()),
                static_cast<int>(args[3].paraNumero()),std::move(acao)));
        }
        if(name=="gui_adicionar_campo" && (args.size()==4 || args.size()==5))
            return Valor::criarBooleano(obterServicoGUIBR().adicionarCampo(
                args[0].paraTexto(),args[1].paraTexto(),
                static_cast<int>(args[2].paraNumero()),
                static_cast<int>(args[3].paraNumero()),
                args.size()==5?static_cast<int>(args[4].paraNumero()):200));
        if(name=="gui_adicionar_rotulo" && args.size()==4)
            return Valor::criarBooleano(obterServicoGUIBR().adicionarRotulo(
                args[0].paraTexto(),args[1].paraTexto(),
                static_cast<int>(args[2].paraNumero()),
                static_cast<int>(args[3].paraNumero())));
        if(name=="gui_obter_valor_campo" && args.size()==1)
            return Valor::criarTexto(obterServicoGUIBR().obterValorCampo(args[0].paraTexto()));
        if(name=="gui_definir_valor_campo" && args.size()==2)
            return Valor::criarBooleano(obterServicoGUIBR().definirValorCampo(
                args[0].paraTexto(),args[1].paraTexto()));
        if(name=="gui_acionar_botao" && args.size()==1)
            return Valor::criarBooleano(obterServicoGUIBR().acionarBotao(args[0].paraTexto()));
        if(name=="gui_esta_visivel" && args.empty())
            return Valor::criarBooleano(obterServicoGUIBR().estaVisivel());
        if(name=="gui_mostrar" && args.empty()) {
            obterServicoGUIBR().mostrar();
            return Valor::criarNulo();
        }
        if(name=="gui_fechar" && args.empty()) {
            obterServicoGUIBR().fechar();
            return Valor::criarBooleano(true);
        }

        if(name=="acesse" && args.size()==1) {
            RespostaHTTP resposta=ServicoRede::http_get(args[0].paraTexto());
            return resposta.falhou?Valor::criarTexto("[Erro] "+resposta.erro):Valor::criarTexto(resposta.conteudo);
        }
        if(name=="http_get" && args.size()==1) {
            RespostaHTTP resposta=ServicoRede::http_get(args[0].paraTexto());
            return resposta.falhou?Valor::criarTexto("[Erro] "+resposta.erro):Valor::criarTexto(resposta.conteudo);
        }
        if(name=="servico_http" && (args.size()==1 || args.size()==2)) {
            const int porta=static_cast<int>(args[0].paraNumero());
            const std::string endereco=args.size()==2?args[1].paraTexto():"127.0.0.1";
            return Valor::criarInteiro(ServicoRede::criar_servidor(porta,endereco));
        }
        if(name=="servidor_rota" && args.size()==4) {
            if(args[0].tipo!=VAL_INTEIRO||args[1].tipo!=VAL_TEXTO||
               args[2].tipo!=VAL_TEXTO||args[3].tipo!=VAL_TEXTO)
                throw ErroRuntime("servidor_rota no BRC1 exige id, método, caminho e nome de função");
            const std::string nomeHandler=args[3].texto;
            if(funcoes.find(nomeHandler)==funcoes.end())
                throw ErroRuntime("Manipulador HTTP '"+nomeHandler+"' não foi compilado no BRC1");
            const int id=static_cast<int>(args[0].paraNumero());
            const std::string metodoHTTP=args[1].texto,caminhoHTTP=args[2].texto;
            const VMBRC1 modelo=*this;
            const auto ambienteHTTP=globals;
            const bool adicionada=ServicoRede::adicionar_rota(id,metodoHTTP,caminhoHTTP,
                [modelo,ambienteHTTP,nomeHandler](const RequisicaoHTTP& requisicao) {
                    VMBRC1 trabalhador=modelo;
                    auto ambienteRequisicao=ambienteHTTP;
                    const Valor argumento=requisicaoHTTPParaValor(requisicao);
                    const Valor retorno=trabalhador.chamar(nomeHandler,{argumento},ambienteRequisicao);
                    return valorParaRespostaHTTP(retorno);
                });
            return Valor::criarBooleano(adicionada);
        }
        if(name=="servidor_middleware"&&args.size()==2) {
            if(args[0].tipo!=VAL_INTEIRO||args[1].tipo!=VAL_TEXTO)
                throw ErroRuntime("servidor_middleware no BRC1 exige id e nome da função");
            const std::string nomeMiddleware=args[1].texto;
            if(funcoes.find(nomeMiddleware)==funcoes.end())
                throw ErroRuntime("Middleware '"+nomeMiddleware+"' não foi compilado no BRC1");
            const int id=static_cast<int>(args[0].paraNumero());
            VMBRC1 modelo=*this;
            const auto ambienteHTTP=globals;
            const bool adicionada=ServicoRede::adicionar_middleware(id,
                [modelo,ambienteHTTP,nomeMiddleware](
                    const RequisicaoHTTP& requisicao, RespostaServidor& resposta) {
                    try {
                        VMBRC1 trabalhador=modelo;
                        auto ambienteRequisicao=ambienteHTTP;
                        const Valor argumento=requisicaoHTTPParaValor(requisicao);
                        const Valor retorno=trabalhador.chamar(nomeMiddleware,{argumento},ambienteRequisicao);
                        return valorParaDecisaoMiddlewareHTTP(retorno,resposta);
                    } catch (const std::exception& erro) {
                        resposta=RespostaServidor::erroInterno();
                        resposta.conteudo="Falha no middleware BRC1: "+std::string(erro.what());
                        return false;
                    } catch (...) {
                        resposta=RespostaServidor::erroInterno();
                        resposta.conteudo="Falha desconhecida no middleware BRC1";
                        return false;
                    }
                });
            return Valor::criarBooleano(adicionada);
        }
        if(name=="servidor_websocket"&&args.size()==3) {
            if(args[0].tipo!=VAL_INTEIRO||args[1].tipo!=VAL_TEXTO||args[2].tipo!=VAL_TEXTO)
                throw ErroRuntime("servidor_websocket no BRC1 exige id, caminho e nome de função");
            const std::string nomeHandler=args[2].texto;
            if(funcoes.find(nomeHandler)==funcoes.end())
                throw ErroRuntime("Manipulador WebSocket '"+nomeHandler+"' não foi compilado no BRC1");
            const int id=static_cast<int>(args[0].paraNumero());
            const std::string caminho=args[1].texto;
            VMBRC1 modelo=*this;
            const auto ambiente=globals;
            const bool adicionada=ServicoRede::adicionar_websocket(id,caminho,
                [modelo,ambiente,nomeHandler](const RequisicaoHTTP& requisicao,const std::string& mensagem) {
                    VMBRC1 trabalhador=modelo;
                    auto ambienteMensagem=ambiente;
                    const Valor reqValor=requisicaoHTTPParaValor(requisicao);
                    const Valor retorno=trabalhador.chamar(
                        nomeHandler,{reqValor,Valor::criarTexto(mensagem)},ambienteMensagem);
                    return retorno.paraTexto();
                });
            return Valor::criarBooleano(adicionada);
        }
        if(name=="servidor_iniciar"&&args.size()==1)
            return Valor::criarBooleano(ServicoRede::iniciar_servidor(static_cast<int>(args[0].paraNumero())));
        if(name=="servidor_parar"&&args.size()==1)
            return Valor::criarBooleano(ServicoRede::parar_servidor(static_cast<int>(args[0].paraNumero())));
        if(name=="servidor_rodando"&&args.size()==1)
            return Valor::criarBooleano(ServicoRede::servidor_rodando(static_cast<int>(args[0].paraNumero())));
        if(name=="servidor_porta"&&args.size()==1)
            return Valor::criarInteiro(ServicoRede::porta_servidor(static_cast<int>(args[0].paraNumero())));
        if(name=="servidor_parar_todos")
            return Valor::criarBooleano((ServicoRede::parar_todos_servidores(),true));
        if(name=="websocket_conectar"&&args.size()==1)
            return Valor::criarInteiro(ServicoRede::websocket_conectar(args[0].paraTexto()));
        if(name=="websocket_enviar"&&args.size()==2)
            return Valor::criarBooleano(ServicoRede::websocket_enviar(static_cast<int>(args[0].paraNumero()),args[1].paraTexto()));
        if(name=="websocket_receber"&&args.size()==1)
            return Valor::criarTexto(ServicoRede::websocket_receber(static_cast<int>(args[0].paraNumero())));
        if(name=="websocket_ping"&&(args.size()==1||args.size()==2))
            return Valor::criarBooleano(ServicoRede::websocket_ping(static_cast<int>(args[0].paraNumero()),args.size()==2?args[1].paraTexto():""));
        if(name=="websocket_fechar"&&args.size()==1)
            return Valor::criarBooleano(ServicoRede::websocket_fechar(static_cast<int>(args[0].paraNumero())));

        auto sequenciaBRC1 = [&](const Valor& valor, const std::string& nome) -> std::vector<Valor> {
            if(valor.tipo==VAL_LISTA||valor.tipo==VAL_TUPLA||valor.tipo==VAL_CONJUNTO)
                return std::vector<Valor>(valor.lista.begin(),valor.lista.end());
            if(valor.tipo==VAL_MAPA) {
                std::vector<Valor> chaves;
                for(size_t i=0;i+1<valor.lista.size();i+=2)chaves.push_back(valor.lista[i]);
                return chaves;
            }
            throw ErroRuntime("'"+nome+"' exige uma lista, tupla, conjunto ou mapa");
        };
        if(name=="tupla"||name=="criar_tupla"||name=="para_tupla") {
            std::vector<Valor> valores;
            if(args.size()==1&&(name=="para_tupla"||args[0].tipo==VAL_LISTA||args[0].tipo==VAL_TUPLA||args[0].tipo==VAL_CONJUNTO))
                valores=sequenciaBRC1(args[0],name);
            else valores=args;
            return criarTuplaDeValoresBR(valores);
        }
        if(name=="conjunto"||name=="criar_conjunto"||name=="para_conjunto") {
            std::vector<Valor> valores;
            if(args.size()==1&&(name=="para_conjunto"||args[0].tipo==VAL_LISTA||args[0].tipo==VAL_TUPLA||args[0].tipo==VAL_CONJUNTO))
                valores=sequenciaBRC1(args[0],name);
            else valores=args;
            return criarConjuntoDeValoresBR(valores);
        }
        if(name=="mapa"||name=="criar_mapa") {
            if(args.size()%2!=0)throw ErroRuntime("'mapa' exige pares de chave e valor");
            if(args.size()>200000)throw ErroRuntime("Mapa excede o limite de entradas");
            Valor mapa=Valor::criarMapa();
            for(size_t i=0;i<args.size();i+=2)definirMapaBR(mapa,args[i],args[i+1]);
            return mapa;
        }
        if(name=="para_mapa"&&args.size()==1) {
            if(args[0].tipo==VAL_MAPA)return args[0];
            if(args[0].tipo==VAL_REGISTRO) {
                Valor mapa=Valor::criarMapa();
                for(const auto& item:args[0].registro)
                    definirMapaBR(mapa,Valor::criarTexto(item.first),item.second);
                return mapa;
            }
            throw ErroRuntime("'para_mapa' exige um registro ou mapa");
        }
        if(name=="para_lista"&&args.size()==1) {
            if(args[0].tipo==VAL_LISTA)return args[0];
            if(args[0].tipo==VAL_TUPLA||args[0].tipo==VAL_CONJUNTO) {
                Valor lista=Valor::criarLista();
                for(const auto& item:args[0].lista)lista.lista.push_back(item);
                return lista;
            }
            if(args[0].tipo==VAL_MAPA) {
                Valor lista=Valor::criarLista();
                for(size_t i=0;i+1<args[0].lista.size();i+=2)lista.lista.push_back(args[0].lista[i]);
                return lista;
            }
            throw ErroRuntime("'para_lista' exige uma lista, tupla, conjunto ou mapa");
        }
        if(name=="para_inteiro"&&args.size()==1)return Valor::criarInteiro(static_cast<int64_t>(args[0].paraNumero()));
        if(name=="para_decimal"&&args.size()==1)return Valor::criarDecimal(args[0].paraNumero());
        if(name=="tipo_de"&&args.size()==1){static const std::map<TipoValor,std::string>m={{VAL_INTEIRO,"inteiro"},{VAL_DECIMAL,"decimal"},{VAL_TEXTO,"texto"},{VAL_BOOLEANO,"booleano"},{VAL_NULO,"nulo"},{VAL_LISTA,"lista"},{VAL_TUPLA,"tupla"},{VAL_CONJUNTO,"conjunto"},{VAL_MAPA,"mapa"},{VAL_REGISTRO,"registro"},{VAL_FUNCAO,"funcao"},{VAL_CLASSE,"classe"},{VAL_MODULO,"modulo"},{VAL_INSTANCIA,"instancia"},{VAL_TAREFA,"tarefa"},{VAL_GERADOR,"gerador"},{VAL_CLOSURE_BC,"funcao"}};auto i=m.find(args[0].tipo);return Valor::criarTexto(i==m.end()?"desconhecido":i->second);}
        if(name=="texto_contem"&&args.size()==2)return Valor::criarBooleano(args[0].paraTexto().find(args[1].paraTexto())!=std::string::npos);
        if(name=="texto_substituir"&&args.size()==3){
            std::string texto=args[0].paraTexto(),antigo=args[1].paraTexto(),novo=args[2].paraTexto();
            if(!antigo.empty()){size_t pos=0;while((pos=texto.find(antigo,pos))!=std::string::npos){texto.replace(pos,antigo.size(),novo);pos+=novo.size();}}
            return Valor::criarTexto(texto);
        }
        if(name=="tamanho_lista"&&args.size()==1&&
           (args[0].tipo==VAL_LISTA||args[0].tipo==VAL_TUPLA||args[0].tipo==VAL_CONJUNTO))
            return Valor::criarInteiro(static_cast<int64_t>(args[0].lista.size()));
        throw ErroRuntime("Função '"+name+"' não encontrada no BRC1");
    }
    Valor executar(const std::vector<uint8_t>&code,std::map<std::string,Valor>&globals,
                    std::map<std::string,Valor>*locals,bool inFunction,
                    GeradorBR* geradorAtual=nullptr,
                    const EscoposCompartilhadosBRC1& ambientesCapturados = {}){
        std::vector<Valor>s;EscoposCompartilhadosBRC1 scopes=ambientesCapturados;
        if(locals)scopes.push_back(std::make_shared<std::map<std::string,Valor>>(*locals));
        size_t ip=0;int line=0;
        auto push=[&](Valor v){if(s.size()>=MAX_PILHA)throw ErroRuntime("Pilha BRC1 excedida",line);s.push_back(std::move(v));};
        auto get=[&](const std::string&n)->Valor{
            for(auto i=scopes.rbegin();i!=scopes.rend();++i) {
                auto x=(*i)->find(n);
                if(x!=(*i)->end())return x->second;
            }
            auto g=globals.find(n);
            if(g!=globals.end())return g->second;
            // Funções globais são resolvidas como valores sob demanda. Assim
            // handlers registrados por nome continuam visíveis na tabela de
            // código, sem impedir que uma função seja atribuída a uma variável.
            auto fn=funcoes.find(n);
            if(fn!=funcoes.end()) {
                auto closure=std::make_shared<ClosureBRC1>();
                closure->nomeCodigo=n;
                return Valor::criarClosureBC(std::move(closure));
            }
            throw ErroRuntime("Variável '"+n+"' não definida no BRC1",line);
        };
        auto chamarValor=[&](const Valor& destino,const std::vector<Valor>& args)->Valor {
            if(destino.tipo==VAL_CLOSURE_BC&&destino.closureBC) {
                auto f=funcoes.find(destino.closureBC->nomeCodigo);
                if(f==funcoes.end())throw ErroRuntime("Código de closure não encontrado",line);
                if(args.size()!=f->second.params.size())throw ErroRuntime("Quantidade incorreta de argumentos para "+destino.closureBC->nomeCodigo,line);
                if(++depth>MAX_CALL_DEPTH){--depth;throw ErroRuntime("Limite de recursão excedido",line);}
                struct GuardaDepthClosureBC { int& valor; ~GuardaDepthClosureBC(){--valor;} } guarda{depth};
                std::map<std::string,Valor> local;
                for(size_t i=0;i<args.size();++i)local[f->second.params[i]]=args[i];
                return executarFuncaoBC(f->second,globals,std::move(local),destino.closureBC->ambientes);
            }
            if(destino.tipo==VAL_CLASSE&&destino.classe)return instanciar(destino.classe,args,globals);
            throw ErroRuntime("O valor informado não é uma closure ou classe chamável",line);
        };
        struct HandlerBC {uint32_t destino;std::string variavel;size_t pilha;size_t escopos;};
        std::vector<HandlerBC> handlers;
        std::string ultimaCaptura;
        while(ip<code.size()){
          try {
            uint8_t o=code[ip++];switch(o){
            case BC_LINE:line=static_cast<int>(read32(code,ip));break;
            case BC_CONST:push(cst(read32(code,ip)));break;
            case BC_LOAD:{const Valor&n=cst(read32(code,ip));if(n.tipo!=VAL_TEXTO)throw ErroRuntime("Nome de variável inválido",line);push(get(n.texto));break;}
            case BC_STORE:{
                const Valor&n=cst(read32(code,ip));
                if(n.tipo!=VAL_TEXTO)throw ErroRuntime("Nome de atribuição inválido",line);
                Valor v=pop(s);bool atualizado=false;
                for(auto it=scopes.rbegin();it!=scopes.rend();++it) {
                    auto existente=(*it)->find(n.texto);
                    if(existente!=(*it)->end()){existente->second=v;atualizado=true;break;}
                }
                if(!atualizado) {
                    auto global=globals.find(n.texto);
                    if(global!=globals.end())global->second=v;
                    else if(scopes.empty())globals[n.texto]=v;
                    else (*scopes.back())[n.texto]=v;
                }
                break;
            }
            case BC_DEFINE:{
                const Valor&n=cst(read32(code,ip));
                if(n.tipo!=VAL_TEXTO)throw ErroRuntime("Nome de declaração inválido",line);
                Valor v=pop(s);
                if(scopes.empty())globals[n.texto]=v;
                else (*scopes.back())[n.texto]=v;
                break;
            }
            case BC_POP:(void)pop(s);break;
            case BC_LIST_NEW:push(Valor::criarLista());break;
            case BC_LIST_APPEND: {
                Valor item=pop(s),lista=pop(s);
                if(lista.tipo!=VAL_LISTA)throw ErroRuntime("A operação adicionar exige uma lista",line);
                lista.lista.push_back(item);push(lista);break;
            }
            case BC_ADD:case BC_SUB:case BC_MUL:case BC_DIV:case BC_EQ:case BC_NE:case BC_GT:case BC_LT:case BC_GE:case BC_LE:case BC_CONTAINS:{
                Valor b=pop(s),a=pop(s);
                if(o==BC_ADD){if(a.tipo==VAL_TEXTO||b.tipo==VAL_TEXTO)push(Valor::criarTexto(a.paraTexto()+b.paraTexto()));else if(a.tipo==VAL_INTEIRO&&b.tipo==VAL_INTEIRO)push(Valor::criarInteiro(a.inteiro+b.inteiro));else push(Valor::criarDecimal(a.paraNumero()+b.paraNumero()));}
                else if(o==BC_SUB){if(a.tipo==VAL_INTEIRO&&b.tipo==VAL_INTEIRO)push(Valor::criarInteiro(a.inteiro-b.inteiro));else push(Valor::criarDecimal(a.paraNumero()-b.paraNumero()));}
                else if(o==BC_MUL){if(a.tipo==VAL_INTEIRO&&b.tipo==VAL_INTEIRO)push(Valor::criarInteiro(a.inteiro*b.inteiro));else push(Valor::criarDecimal(a.paraNumero()*b.paraNumero()));}
                else if(o==BC_DIV){if(b.paraNumero()==0)throw ErroRuntime("Divisão por zero",line);push(Valor::criarDecimal(a.paraNumero()/b.paraNumero()));}
                else if(o==BC_EQ)push(Valor::criarBooleano(a.paraTexto()==b.paraTexto()));
                else if(o==BC_NE)push(Valor::criarBooleano(a.paraTexto()!=b.paraTexto()));
                else if(o==BC_GT)push(Valor::criarBooleano(a.paraNumero()>b.paraNumero()));
                else if(o==BC_LT)push(Valor::criarBooleano(a.paraNumero()<b.paraNumero()));
                else if(o==BC_GE)push(Valor::criarBooleano(a.paraNumero()>=b.paraNumero()));
                else if(o==BC_CONTAINS)push(Valor::criarBooleano(valorContemBR(a,b)));
                else push(Valor::criarBooleano(a.paraNumero()<=b.paraNumero()));
                break;
            }
            case BC_NEG:{Valor v=pop(s);push(v.tipo==VAL_INTEIRO?Valor::criarInteiro(-v.inteiro):Valor::criarDecimal(-v.paraNumero()));break;}
            case BC_NOT:push(Valor::criarBooleano(!pop(s).paraBooleano()));break;
            case BC_PRINT:std::cout<<pop(s).paraTexto()<<std::endl;break;
            case BC_JUMP:ip=read32(code,ip);break;
            case BC_JUMP_FALSE:{uint32_t d=read32(code,ip);if(!pop(s).paraBooleano())ip=d;break;}
            case BC_CALL:{const Valor&n=cst(read32(code,ip));uint32_t count=read32(code,ip);if(n.tipo!=VAL_TEXTO||count>s.size())throw ErroRuntime("Chamada inválida no BRC1",line);std::vector<Valor>a(count);for(size_t i=count;i>0;--i)a[i-1]=pop(s);Valor destino;bool encontrou=false;for(auto i=scopes.rbegin();i!=scopes.rend();++i){auto x=(*i)->find(n.texto);if(x!=(*i)->end()&&(x->second.tipo==VAL_CLOSURE_BC||x->second.tipo==VAL_CLASSE)){destino=x->second;encontrou=true;break;}}if(!encontrou){auto g=globals.find(n.texto);if(g!=globals.end()&&(g->second.tipo==VAL_CLOSURE_BC||g->second.tipo==VAL_CLASSE)){destino=g->second;encontrou=true;}}push(encontrou?chamarValor(destino,a):chamar(n.texto,a,globals));break;}
            case BC_MAKE_CLOSURE: {
                const Valor& nome=cst(read32(code,ip));
                if(nome.tipo!=VAL_TEXTO||!funcoes.count(nome.texto))throw ErroRuntime("Código de closure ausente no BRC1",line);
                auto closure=std::make_shared<ClosureBRC1>();
                closure->nomeCodigo=nome.texto;
                closure->ambientes=scopes;
                GerenciadorMemoriaBR::registrar(closure);
                push(Valor::criarClosureBC(std::move(closure)));
                break;
            }
            case BC_CALL_VALUE: {
                const uint32_t count=read32(code,ip);
                if(count+1>s.size())throw ErroRuntime("Chamada indireta inválida no BRC1",line);
                std::vector<Valor> args(count);
                for(size_t i=count;i>0;--i)args[i-1]=pop(s);
                Valor destino=pop(s);
                push(chamarValor(destino,args));
                break;
            }
            case BC_PARALLEL: {
                uint32_t total=read32(code,ip);
                if(total>1024)throw ErroRuntime("Muitas instruções em paralelo",line);
                std::vector<std::string> nomesParalelos(total);
                for(uint32_t i=0;i<total;++i) {
                    const Valor& nome=cst(read32(code,ip));
                    if(nome.tipo!=VAL_TEXTO)throw ErroRuntime("Nome de função paralela inválido",line);
                    nomesParalelos[i]=nome.texto;
                    if(!funcoes.count(nome.texto))throw ErroRuntime("Código de instrução paralela ausente",line);
                }
                std::map<std::string,Valor> ambiente;
                for(const auto& escopo:scopes)
                    for(const auto& item:*escopo)ambiente[item.first]=item.second;
                auto copiaGlobais=globals;
                std::vector<std::future<Valor>> futuros;
                futuros.reserve(total);
                for(const auto& nome:nomesParalelos) {
                    const auto codigoParalelo=funcoes.at(nome).codigo;
                    VMBRC1 trabalhador=*this;
                    futuros.push_back(std::async(std::launch::async,
                        [trabalhador=std::move(trabalhador),codigoParalelo,
                         ambiente,copiaGlobais]() mutable {
                            GuardaTrabalhadorBR guardaTrabalhador;
                            auto globaisThread=copiaGlobais;
                            auto locaisThread=ambiente;
                            return trabalhador.executar(codigoParalelo,globaisThread,
                                                         &locaisThread,true);
                        }));
                }
                Valor resultados=Valor::criarLista();
                for(auto& futuro:futuros)resultados.lista.push_back(futuro.get());
                push(resultados);
                break;
            }
            case BC_THROW:
                throw ErroRuntime(pop(s).paraTexto(),line);
            case BC_AWAIT: {
                Valor aguardado=pop(s);
                if(aguardado.tipo==VAL_TAREFA&&aguardado.tarefa) {
                    if(!aguardado.tarefa->futuro.valid())throw ErroRuntime("Tarefa inválida ou já consumida",line);
                    push(aguardado.tarefa->futuro.get());
                } else push(aguardado);
                break;
            }
            case BC_YIELD:
                if(!geradorAtual)throw ErroRuntime("yield fora de generator no BRC1",line);
                geradorAtual->publicar(pop(s));break;
            case BC_ITER_NEXT: {
                Valor indice=pop(s),colecao=pop(s),item=Valor::criarNulo();
                bool disponivel=false;
                if(colecao.tipo==VAL_LISTA||colecao.tipo==VAL_TUPLA||colecao.tipo==VAL_CONJUNTO) {
                    const int64_t i=static_cast<int64_t>(indice.paraNumero());
                    if(i>=0&&static_cast<size_t>(i)<colecao.lista.size()) {
                        item=colecao.lista[static_cast<size_t>(i)];
                        disponivel=true;
                    }
                } else if(colecao.tipo==VAL_MAPA) {
                    const int64_t i=static_cast<int64_t>(indice.paraNumero());
                    if(i>=0&&static_cast<uint64_t>(i)<colecao.lista.size()/2) {
                        item=colecao.lista[static_cast<size_t>(i)*2];
                        disponivel=true;
                    }
                } else if(colecao.tipo==VAL_TEXTO) {
                    const int64_t i=static_cast<int64_t>(indice.paraNumero());
                    const auto limites=limitesGrafemasUTF8BR(colecao.texto,line);
                    if(i>=0&&static_cast<size_t>(i)+1<limites.size()) {
                        const size_t a=limites[static_cast<size_t>(i)];
                        const size_t b=limites[static_cast<size_t>(i)+1];
                        item=Valor::criarTexto(colecao.texto.substr(a,b-a));
                        disponivel=true;
                    }
                } else if(colecao.tipo==VAL_GERADOR&&colecao.gerador) {
                    disponivel=colecao.gerador->proximo(item);
                } else {
                    throw ErroRuntime("'para cada' exige uma lista, texto ou gerador",line);
                }
                push(item);
                push(Valor::criarBooleano(disponivel));
                break;
            }
            case BC_TRY_BEGIN: {
                uint32_t destino=read32(code,ip),nome=read32(code,ip);
                const Valor& variavel=cst(nome);
                if(variavel.tipo!=VAL_TEXTO)throw ErroRuntime("Nome de captura inválido",line);
                handlers.push_back({destino,variavel.texto,s.size(),scopes.size()});break;
            }
            case BC_TRY_END:
                if(handlers.empty())throw ErroRuntime("Pilha de captura BRC1 inválida",line);
                handlers.pop_back();break;
            case BC_RETHROW:
                if(ultimaCaptura.empty())throw ErroRuntime("Não há erro capturado para relançar",line);
                throw ErroRuntime(ultimaCaptura,line);
            case BC_CONTEXT_ENTER: {
                const Valor& nomeRecurso=cst(read32(code,ip));
                const Valor& nomeVariavel=cst(read32(code,ip));
                if(nomeRecurso.tipo!=VAL_TEXTO||nomeVariavel.tipo!=VAL_TEXTO)throw ErroRuntime("Metadados de contexto inválidos",line);
                Valor recurso=get(nomeRecurso.texto),valorContexto=recurso;
                if(recurso.tipo==VAL_INSTANCIA&&recurso.classe&&recurso.classe->metodos.count("entrar"))
                    valorContexto=chamarMetodo(recurso,"entrar",{},globals);
                if(valorContexto.tipo==VAL_NULO)valorContexto=recurso;
                if(scopes.empty())globals[nomeVariavel.texto]=valorContexto;
                else (*scopes.back())[nomeVariavel.texto]=valorContexto;
                break;
            }
            case BC_CONTEXT_EXIT: {
                const Valor& nomeRecurso=cst(read32(code,ip));
                if(nomeRecurso.tipo!=VAL_TEXTO)throw ErroRuntime("Recurso de contexto inválido",line);
                Valor recurso=get(nomeRecurso.texto);
                if(recurso.tipo==VAL_INSTANCIA&&recurso.classe&&recurso.classe->metodos.count("sair"))
                    (void)chamarMetodo(recurso,"sair",{},globals);
                break;
            }
            case BC_IMPORT: {
                uint32_t id=read32(code,ip);
                if(id>=modulos.size())throw ErroRuntime("Índice de módulo inválido no BRC1",line);
                if(estadoModulos[id]==2)break;
                if(estadoModulos[id]==1)throw ErroRuntime("Importação circular detectada no módulo '"+modulos[id].caminho+"'",line);
                estadoModulos[id]=1;
                try {
                    auto inicializador=funcoes.find(modulos[id].initFunction);
                    if(inicializador==funcoes.end())throw ErroRuntime("Inicializador do módulo ausente: "+modulos[id].caminho,line);
                    (void)chamar(modulos[id].initFunction,std::vector<Valor>{},globals);
                    estadoModulos[id]=2;
                } catch(...) {
                    estadoModulos[id]=0;
                    throw;
                }
                break;
            }
            case BC_RETURN:if(!inFunction)throw ErroRuntime("'devolva' fora de função no BRC1",line);return s.empty()?Valor::criarNulo():pop(s);
            case BC_ASSERT:if(!pop(s).paraBooleano())throw ErroRuntime("A condição de 'espere' falhou",line);break;
            case BC_LIST: {
                uint32_t n=read32(code,ip);if(n>s.size())throw ErroRuntime("Lista inválida no bytecode",line);
                Valor v=Valor::criarLista();v.lista.resize(n);for(size_t i=n;i>0;--i)v.lista.definir(i-1, pop(s));push(v);break;
            }
            case BC_RECORD: {
                uint32_t n=read32(code,ip);if(n>s.size()||n>100000)throw ErroRuntime("Registro inválido no bytecode",line);
                std::vector<std::string> keys(n);
                for(uint32_t i=0;i<n;++i){const Valor&k=cst(read32(code,ip));if(k.tipo!=VAL_TEXTO)throw ErroRuntime("Chave de registro inválida",line);keys[i]=k.texto;}
                Valor v=Valor::criarRegistro();for(size_t i=n;i>0;--i)v.registro[keys[i-1]]=pop(s);push(v);break;
            }
            case BC_PROPERTY: {
                const Valor&name=cst(read32(code,ip));Valor obj=pop(s);if(name.tipo!=VAL_TEXTO)throw ErroRuntime("Propriedade inválida",line);
                if(obj.tipo==VAL_REGISTRO){auto i=obj.registro.find(name.texto);push(i==obj.registro.end()?Valor::criarNulo():i->second);}
                else if(obj.tipo==VAL_INSTANCIA&&obj.camposInstancia){auto i=obj.camposInstancia->find(name.texto);push(i==obj.camposInstancia->end()?Valor::criarNulo():i->second);}
                else if((obj.tipo==VAL_LISTA||obj.tipo==VAL_TUPLA||obj.tipo==VAL_CONJUNTO)&&(name.texto=="tamanho"||name.texto=="comprimento"))push(Valor::criarInteiro(static_cast<int64_t>(obj.lista.size())));
                else if(obj.tipo==VAL_MAPA&&(name.texto=="tamanho"||name.texto=="comprimento"))push(Valor::criarInteiro(static_cast<int64_t>(obj.lista.size()/2)));
                else if((obj.tipo==VAL_TUPLA||obj.tipo==VAL_CONJUNTO||obj.tipo==VAL_MAPA)&&name.texto=="vazio")push(Valor::criarBooleano(obj.lista.empty()));
                else if(obj.tipo==VAL_TEXTO&&(name.texto=="tamanho"||name.texto=="comprimento"))push(Valor::criarInteiro(quantidadeGrafemasUTF8BR(obj.texto,line)));
                else if(obj.tipo==VAL_TEXTO&&name.texto=="pontos_codigo")push(Valor::criarInteiro(quantidadePontosCodigoUTF8BR(obj.texto,line)));
                else if(obj.tipo==VAL_TEXTO&&name.texto=="bytes")push(Valor::criarInteiro(static_cast<int64_t>(obj.texto.size())));
                else if(obj.tipo==VAL_TEXTO&&name.texto=="vazio")push(Valor::criarBooleano(obj.texto.empty()));
                else throw ErroRuntime("Propriedade '"+name.texto+"' não encontrada",line);
                break;
            }
            case BC_SET_PROPERTY: {
                const Valor&name=cst(read32(code,ip));Valor value=pop(s),obj=pop(s);
                if(name.tipo!=VAL_TEXTO)throw ErroRuntime("Propriedade inválida",line);
                if(obj.tipo==VAL_INSTANCIA&&obj.camposInstancia)(*obj.camposInstancia)[name.texto]=value;
                else throw ErroRuntime("Atribuição de propriedade requer uma instância",line);
                break;
            }
            case BC_SET_PROPERTY_ROOT: {
                const Valor&name=cst(read32(code,ip));const Valor&root=cst(read32(code,ip));
                Valor value=pop(s),obj=pop(s);
                if(name.tipo!=VAL_TEXTO||root.tipo!=VAL_TEXTO)throw ErroRuntime("Atribuição de propriedade inválida",line);
                if(obj.tipo==VAL_INSTANCIA&&obj.camposInstancia)(*obj.camposInstancia)[name.texto]=value;
                else if(obj.tipo==VAL_REGISTRO)obj.registro.definir(name.texto, value);
                else throw ErroRuntime("Atribuição de propriedade exige registro ou instância",line);
                bool atualizado=false;
                for(auto it=scopes.rbegin();it!=scopes.rend();++it) {
                    auto local=(*it)->find(root.texto);
                    if(local!=(*it)->end()){local->second=std::move(obj);atualizado=true;break;}
                }
                if(!atualizado)globals[root.texto]=std::move(obj);
                break;
            }
            case BC_SET_INDEX_ROOT: {
                const Valor&root=cst(read32(code,ip));
                if(root.tipo!=VAL_TEXTO)throw ErroRuntime("Variável de lista inválida",line);
                Valor value=pop(s),index=pop(s),obj=pop(s);
                if(obj.tipo==VAL_MAPA) {
                    definirMapaBR(obj,index,value);
                } else {
                    if(obj.tipo!=VAL_LISTA)throw ErroRuntime("Atribuição por índice exige lista ou mapa",line);
                    int i=static_cast<int>(index.paraNumero());
                    if(i<0||i>=static_cast<int>(obj.lista.size()))throw ErroRuntime("Índice fora da lista",line);
                    obj.lista.definir(static_cast<size_t>(i), value);
                }
                bool atualizado=false;
                for(auto it=scopes.rbegin();it!=scopes.rend();++it) {
                    auto local=(*it)->find(root.texto);
                    if(local!=(*it)->end()){local->second=std::move(obj);atualizado=true;break;}
                }
                if(!atualizado) {
                    auto global=globals.find(root.texto);
                    if(global!=globals.end())global->second=std::move(obj);
                    else if(scopes.empty())globals[root.texto]=std::move(obj);
                    else (*scopes.back())[root.texto]=std::move(obj);
                }
                break;
            }
            case BC_INDEX: {
                Valor index=pop(s),obj=pop(s);int i=static_cast<int>(index.paraNumero());
                if(obj.tipo==VAL_MAPA)push(obterMapaBR(obj,index));
                else if(obj.tipo==VAL_LISTA||obj.tipo==VAL_TUPLA){if(i<0||i>=static_cast<int>(obj.lista.size()))throw ErroRuntime(obj.tipo==VAL_TUPLA?"Índice fora da tupla":"Índice fora da lista",line);push(obj.lista[static_cast<size_t>(i)]);}
                else if(obj.tipo==VAL_TEXTO){push(acessarIndiceTextoUTF8BR(obj,index,line));}
                else throw ErroRuntime("Valor não indexável",line);
                break;
            }
            case BC_SLICE: {
                Valor fim=pop(s),inicio=pop(s),obj=pop(s);
                push(fatiarValorBR(obj,inicio,fim,Valor::criarNulo(),line));break;
            }
            case BC_SLICE_STEP: {
                Valor passo=pop(s),fim=pop(s),inicio=pop(s),obj=pop(s);
                push(fatiarValorBR(obj,inicio,fim,passo,line));break;
            }
            case BC_SET_SLICE_ROOT: {
                const Valor& root=cst(read32(code,ip));
                if(root.tipo!=VAL_TEXTO)throw ErroRuntime("Variável de lista inválida",line);
                Valor value=pop(s),passo=pop(s),fim=pop(s),inicio=pop(s),obj=pop(s);
                Valor atualizado=atribuirFatiaBR(obj,inicio,fim,passo,value,line);
                bool salvo=false;
                for(auto it=scopes.rbegin();it!=scopes.rend();++it) {
                    auto local=(*it)->find(root.texto);
                    if(local!=(*it)->end()){local->second=std::move(atualizado);salvo=true;break;}
                }
                if(!salvo) {
                    auto global=globals.find(root.texto);
                    if(global!=globals.end())global->second=std::move(atualizado);
                    else if(scopes.empty())globals[root.texto]=std::move(atualizado);
                    else (*scopes.back())[root.texto]=std::move(atualizado);
                }
                break;
            }
            case BC_METHOD: {
                const Valor&name=cst(read32(code,ip));uint32_t n=read32(code,ip);
                if(name.tipo!=VAL_TEXTO||n+1>s.size())throw ErroRuntime("Chamada de método inválida",line);
                std::vector<Valor>args(n);for(size_t i=n;i>0;--i)args[i-1]=pop(s);Valor obj=pop(s);
                push(chamarMetodo(obj,name.texto,args,globals));break;
            }
            case BC_METHOD_ROOT: {
                const Valor&name=cst(read32(code,ip));uint32_t n=read32(code,ip);
                const Valor&root=cst(read32(code,ip));
                if(name.tipo!=VAL_TEXTO||root.tipo!=VAL_TEXTO||n+1>s.size())
                    throw ErroRuntime("Chamada de método mutável inválida",line);
                std::vector<Valor>args(n);
                for(size_t i=n;i>0;--i)args[i-1]=pop(s);
                Valor obj=pop(s);
                Valor resultado=chamarMetodo(obj,name.texto,args,globals);
                bool atualizado=false;
                for(auto it=scopes.rbegin();it!=scopes.rend();++it) {
                    auto local=(*it)->find(root.texto);
                    if(local!=(*it)->end()){local->second=std::move(obj);atualizado=true;break;}
                }
                if(!atualizado) {
                    auto global=globals.find(root.texto);
                    if(global!=globals.end())global->second=std::move(obj);
                    else if(scopes.empty())globals[root.texto]=std::move(obj);
                    else (*scopes.back())[root.texto]=std::move(obj);
                }
                push(std::move(resultado));break;
            }
            case BC_CLASS: {
                const Valor&name=cst(read32(code,ip));if(name.tipo!=VAL_TEXTO)throw ErroRuntime("Nome de classe inválido",line);
                auto meta=classes.find(name.texto);if(meta==classes.end())throw ErroRuntime("Metadados da classe ausentes",line);
                auto cls=std::make_shared<ClasseBR>(meta->second.nome);
                if(!meta->second.classeMae.empty()){
                    auto pai=globals.find(meta->second.classeMae);
                    if(pai==globals.end()||pai->second.tipo!=VAL_CLASSE||!pai->second.classe)throw ErroRuntime("Classe base '"+meta->second.classeMae+"' deve vir antes da derivada",line);
                    cls->campos=pai->second.classe->campos;cls->metodos=pai->second.classe->metodos;
                }
                for(const auto&campo:meta->second.campos)if(std::find(cls->campos.begin(),cls->campos.end(),campo)==cls->campos.end())cls->campos.push_back(campo);
                for(const auto&m:meta->second.metodos){
                    auto f=funcoes.find(m.second);if(f==funcoes.end())throw ErroRuntime("Código de método ausente",line);
                    auto fn=std::make_shared<FuncaoBR>(m.second);for(const auto&p:f->second.params)fn->parametros.push_back(p);
                    cls->metodos[m.first]=fn;
                }
                globals[meta->second.nome]=Valor::criarClasse(cls);break;
            }
            case BC_SCOPE_IN:scopes.push_back(std::make_shared<std::map<std::string,Valor>>());break;
            case BC_SCOPE_OUT:if(scopes.empty())throw ErroRuntime("Escopo BRC1 inválido",line);scopes.pop_back();break;
            case BC_HALT:return s.empty()?Valor::criarNulo():std::move(s.back());
            default:throw ErroRuntime("Opcode não implementado",line);
            }
          } catch(const ErroRuntime& erro) {
              if(handlers.empty())throw;
              HandlerBC handler=handlers.back();handlers.pop_back();
              if(s.size()>handler.pilha)s.resize(handler.pilha);
              if(scopes.size()>handler.escopos)scopes.resize(handler.escopos);
              ultimaCaptura=erro.mensagem;
              Valor mensagem=Valor::criarTexto(erro.mensagem);
              if(scopes.empty())globals[handler.variavel]=mensagem;
              else (*scopes.back())[handler.variavel]=mensagem;
              ip=handler.destino;
          } catch(const std::exception& erro) {
              if(handlers.empty())throw;
              HandlerBC handler=handlers.back();handlers.pop_back();
              if(s.size()>handler.pilha)s.resize(handler.pilha);
              if(scopes.size()>handler.escopos)scopes.resize(handler.escopos);
              ultimaCaptura=erro.what();
              Valor mensagem=Valor::criarTexto(ultimaCaptura);
              if(scopes.empty())globals[handler.variavel]=mensagem;
              else (*scopes.back())[handler.variavel]=mensagem;
              ip=handler.destino;
          }
        }
        return s.empty()?Valor::criarNulo():s.back();
    }
public:
    void carregar(const std::string&path){
        std::ifstream f(path,std::ios::binary);if(!f)throw std::runtime_error("Não foi possível abrir "+path);
        std::vector<uint8_t>b((std::istreambuf_iterator<char>(f)),std::istreambuf_iterator<char>());
        if(b.size()<16||b.size()>64u*1024u*1024u)throw std::runtime_error("BRC1: tamanho de arquivo inválido");
        if(b[0]!='B'||b[1]!='R'||b[2]!='C'||b[3]!='1')throw std::runtime_error("Assinatura BRC1 ausente");
        std::vector<uint8_t>hb(b.begin()+4,b.begin()+16);BCReader h(hb);uint16_t major=h.u16(),minor=h.u16();if(major!=1||minor>8)throw std::runtime_error("Versão BRC1 não suportada");
        uint32_t size=h.u32(),hash=h.u32();if(size!=b.size()-16)throw std::runtime_error("Tamanho BRC1 inconsistente");
        std::vector<uint8_t>p(b.begin()+16,b.end());if(bcHash(p)!=hash)throw std::runtime_error("Checksum BRC1 inválido");
        BCReader r(p);uint32_t nc=r.u32();if(nc>1000000)throw std::runtime_error("Tabela de constantes BRC1 muito grande");
        constantes.clear();for(uint32_t i=0;i<nc;++i){uint8_t t=r.u8();Valor v;
            if(t==0)v=Valor::criarInteiro(static_cast<int64_t>(r.u64()));
            else if(t==1){uint64_t bits=r.u64();double d=0;std::memcpy(&d,&bits,8);v=Valor::criarDecimal(d);}
            else if(t==2)v=Valor::criarTexto(r.str());else if(t==3){uint8_t x=r.u8();if(x>1)throw std::runtime_error("Booleano BRC1 inválido");v=Valor::criarBooleano(x!=0);}
            else if(t==4) v=Valor::criarNulo();
            else throw std::runtime_error("Tipo de constante BRC1 desconhecido");
            constantes.push_back(v);
        }
        uint32_t nf=r.u32();if(nf>100000)throw std::runtime_error("Muitas funções BRC1");funcoes.clear();
        for(uint32_t i=0;i<nf;++i){FuncaoBC x;x.nome=r.str();uint32_t np=r.u32();if(np>10000)throw std::runtime_error("Muitos parâmetros BRC1");for(uint32_t j=0;j<np;++j)x.params.push_back(r.str());uint32_t n=r.u32();if(n>16u*1024u*1024u)throw std::runtime_error("Função BRC1 grande demais");x.codigo=r.bytes(n);if(minor>=3){uint8_t tarefa=r.u8(),geradora=r.u8();if(tarefa>1||geradora>1)throw std::runtime_error("Flags de função BRC1 inválidas");x.tarefa=tarefa!=0;x.geradora=geradora!=0;}validar(x.codigo,constantes.size());if(funcoes.count(x.nome))throw std::runtime_error("Função duplicada no BRC1");funcoes.emplace(x.nome,std::move(x));}
        if(minor>=1) {
            uint32_t nc=r.u32();if(nc>100000)throw std::runtime_error("Muitas classes BRC1");classes.clear();
            for(uint32_t i=0;i<nc;++i) {
                ClasseBC c;c.nome=r.str();c.classeMae=r.str();
                uint32_t nf=r.u32();if(nf>100000)throw std::runtime_error("Campos demais em classe BRC1");
                for(uint32_t j=0;j<nf;++j)c.campos.push_back(r.str());
                uint32_t nm=r.u32();if(nm>100000)throw std::runtime_error("Métodos demais em classe BRC1");
                for(uint32_t j=0;j<nm;++j){std::string mn=r.str(),code=r.str();if(!c.metodos.emplace(mn,code).second)throw std::runtime_error("Método duplicado em classe BRC1");}
                if(!classes.emplace(c.nome,std::move(c)).second)throw std::runtime_error("Classe duplicada em BRC1");
            }
            for(const auto& c:classes)for(const auto&m:c.second.metodos)if(!funcoes.count(m.second))throw std::runtime_error("Bytecode do método "+m.first+" não encontrado");
        } else classes.clear();
        modulos.clear();estadoModulos.clear();
        if(minor>=2) {
            uint32_t totalModulos=r.u32();if(totalModulos>100000)throw std::runtime_error("Muitos módulos BRC1");
            for(uint32_t i=0;i<totalModulos;++i) {
                ModuloRuntimeBC m;m.caminho=r.str();m.initFunction=r.str();
                uint32_t totalExportacoes=r.u32();if(totalExportacoes>100000)throw std::runtime_error("Muitas exportações no módulo BRC1");
                for(uint32_t j=0;j<totalExportacoes;++j) {
                    std::string nome=r.str(),destino=r.str();
                    if(!m.exportacoes.emplace(nome,destino).second)throw std::runtime_error("Exportação duplicada no módulo BRC1");
                }
                if(!funcoes.count(m.initFunction))throw std::runtime_error("Inicializador do módulo não existe: "+m.caminho);
                for(const auto& item:m.exportacoes)if(item.second.empty())throw std::runtime_error("Destino de exportação vazio no módulo BRC1");
                modulos.push_back(std::move(m));
            }
        }
        uint32_t n=r.u32();if(n>16u*1024u*1024u)throw std::runtime_error("Código principal BRC1 grande demais");principal=r.bytes(n);if(r.left()!=0)throw std::runtime_error("Bytes excedentes no BRC1");
        for(const auto& f:funcoes)validar(f.second.codigo,constantes.size(),modulos.size());
        validar(principal,constantes.size(),modulos.size());
        estadoModulos.assign(modulos.size(),0);
    }
    void executar(){GuardaExecucaoPrincipalBR execucaoPrincipal;std::map<std::string,Valor>g;estadoModulos.assign(modulos.size(),0);executar(principal,g,nullptr,false);g.clear();(void)GerenciadorMemoriaBR::coletarClosuresBRC1();}
};

// ===================== HTTP SERVER =====================
class ServidorHTTP {
private:
    int porta;
    int socketServidor;
    bool rodando;
    std::map<std::string, std::function<std::string(const std::string&)>> rotas;
    
public:
    ServidorHTTP(int p) : porta(p), socketServidor(-1), rodando(false) {}
    
    void obter(const std::string& caminho, std::function<std::string(const std::string&)> handler) {
        rotas[caminho] = handler;
    }
    
    void postar(const std::string& caminho, std::function<std::string(const std::string&)> handler) {
        rotas[caminho] = handler;
    }
    
    void iniciar() {
        #ifdef _WIN32
            WSADATA wsaData;
            WSAStartup(MAKEWORD(2, 2), &wsaData);
        #endif
        
        socketServidor = socket(AF_INET, SOCK_STREAM, 0);
        if (socketServidor < 0) {
            std::cerr << "Erro ao criar socket" << std::endl;
            return;
        }
        
        sockaddr_in endereco;
        endereco.sin_family = AF_INET;
        endereco.sin_addr.s_addr = INADDR_ANY;
        endereco.sin_port = htons(porta);
        
        if (bind(socketServidor, (struct sockaddr*)&endereco, sizeof(endereco)) < 0) {
            std::cerr << "Erro ao fazer bind na porta " << porta << std::endl;
            return;
        }
        
        listen(socketServidor, 5);
        rodando = true;
        std::cout << "Servidor HTTP rodando em http://localhost:" << porta << std::endl;
        
        while (rodando) {
            sockaddr_in clienteEndereco;
            socklen_t clienteTamanho = sizeof(clienteEndereco);
            int socketCliente = accept(socketServidor, (struct sockaddr*)&clienteEndereco, &clienteTamanho);
            
            if (socketCliente < 0) continue;
            
            std::string requisicao = lerRequisicao(socketCliente);
            std::string resposta = processarRequisicao(requisicao);
            enviarResposta(socketCliente, resposta);
            
            #ifdef _WIN32
                closesocket(socketCliente);
            #else
                close(socketCliente);
            #endif
        }
    }
    
    void parar() {
        rodando = false;
        if (socketServidor >= 0) {
            #ifdef _WIN32
                closesocket(socketServidor);
            #else
                close(socketServidor);
            #endif
        }
    }
    
private:
    std::string lerRequisicao(int socket) {
        char buffer[4096] = {0};
        #ifdef _WIN32
            recv(socket, buffer, sizeof(buffer) - 1, 0);
        #else
            read(socket, buffer, sizeof(buffer) - 1);
        #endif
        return std::string(buffer);
    }
    
    void enviarResposta(int socket, const std::string& resposta) {
        #ifdef _WIN32
            send(socket, resposta.c_str(), resposta.size(), 0);
        #else
            write(socket, resposta.c_str(), resposta.size());
        #endif
    }
    
    std::string processarRequisicao(const std::string& req) {
        std::stringstream ss(req);
        std::string metodo, caminho, protocolo;
        ss >> metodo >> caminho >> protocolo;
        
        std::string corpo;
        std::string linha;
        bool temCorpo = false;
        while (std::getline(ss, linha)) {
            if (linha == "\r" || linha.empty()) {
                temCorpo = true;
                continue;
            }
            if (temCorpo) {
                corpo += linha + "\n";
            }
        }
        
        std::string resposta;
        auto it = rotas.find(caminho);
        if (it != rotas.end()) {
            std::string corpoResposta = it->second(corpo);
            resposta = "HTTP/1.1 200 OK\r\n";
            resposta += "Content-Type: text/html; charset=utf-8\r\n";
            resposta += "Content-Length: " + std::to_string(corpoResposta.size()) + "\r\n";
            resposta += "Connection: close\r\n\r\n";
            resposta += corpoResposta;
        } else {
            resposta = "HTTP/1.1 404 Not Found\r\n";
            resposta += "Content-Type: text/html; charset=utf-8\r\n\r\n";
            resposta += "<h1>404 - Página não encontrada</h1>";
        }
        
        return resposta;
    }
};

void executarREPL() {
    std::cout << "Runtime BR Nativo v" << VERSAO_BR << " - Modo Interativo" << std::endl;
    std::cout << "Digite código BR (CTRL+C para sair)" << std::endl;
    VMBR vm;
    std::string linha, codigo;
    while (true) {
        std::cout << (codigo.empty() ? "> " : "... ");
        if (!std::getline(std::cin, linha)) break;
        if (linha == "sair" || linha == "exit" || linha == "quit") break;
        if (linha.empty() || linha == "fim") {
            if (codigo.empty()) continue;
            try {
                LexerBR lexer(codigo); auto tokens = lexer.tokenizar();
                ParserBR parser(tokens); auto ast = parser.parse();
                if (parser.temErros()) {
                    for (auto& e : parser.getErros()) std::cerr << e << std::endl;
                } else {
                    const auto errosSemanticos = verificarSemanticaBR(ast.get());
                    if (!errosSemanticos.empty()) {
                        for (const auto& e : errosSemanticos) std::cerr << e << std::endl;
                    } else {
                        Valor resultado = vm.executar(ast.get());
                        if (resultado.tipo != VAL_NULO && resultado.tipo != VAL_FUNCAO && resultado.tipo != VAL_CLASSE)
                            std::cout << "=> " << resultado.paraTexto() << std::endl;
                    }
                }
            } catch (const std::exception& e) { std::cerr << "Erro: " << e.what() << std::endl; }
            codigo.clear();
        } else { if (!codigo.empty()) codigo += "\n"; codigo += linha; }
    }
}

class VerificadorProjetoModulosBR {
    struct Unidade {
        std::string chave;
        std::filesystem::path caminho;
        std::unique_ptr<NoAST> dono;
        const NoAST* ast = nullptr;
        std::set<std::string> globais;
        std::map<std::string, size_t> assinaturas;
        MetadadosModuloSemanticosBR metadados;
        int estado = 0; // 0=nao visitado, 1=em analise, 2=concluido
    };

    std::map<std::string, std::unique_ptr<Unidade>> unidades;
    std::vector<std::string> pilha;
    std::vector<std::string> erros;
    std::set<std::string> ciclosRelatados;
    std::filesystem::path diretorioRaiz;

    static std::filesystem::path normalizar(const std::filesystem::path& caminho) {
        std::error_code ec;
        auto absoluto = std::filesystem::absolute(caminho, ec);
        if (ec) absoluto = caminho;
        auto canonico = std::filesystem::weakly_canonical(absoluto, ec);
        return (ec ? absoluto : canonico).lexically_normal();
    }

    static std::string contexto(const std::filesystem::path& arquivo, const NoAST* no) {
        std::string resultado = "Erro de dependência [" + arquivo.string();
        if (no) resultado += ":" + std::to_string(no->linha) + ":" + std::to_string(no->coluna);
        return resultado + "]: ";
    }

    static void coletarImportacoes(const NoAST* no, std::vector<const NoAST*>& saida) {
        if (!no) return;
        if (no->tipo == NO_IMPORTAR) {
            saida.push_back(no);
            return;
        }
        for (const auto& filho : no->filhos)
            if (filho) coletarImportacoes(filho.get(), saida);
        for (const auto& item : no->propriedades)
            if (item.second) coletarImportacoes(item.second.get(), saida);
    }

    static void coletarExportacoes(Unidade& unidade) {
        if (!unidade.ast) return;
        for (const auto& no : unidade.ast->filhos) {
            if (!no) continue;
            if (no->tipo == NO_DECLARACAO || no->tipo == NO_CONSTANTE ||
                no->tipo == NO_FUNCAO || no->tipo == NO_TAREFA ||
                no->tipo == NO_CLASSE || no->tipo == NO_CONTRATO) {
                if (!no->nome.empty()) {
                    unidade.globais.insert(no->nome);
                    unidade.metadados.exportacoes.insert(no->nome);
                }
                if (no->tipo == NO_FUNCAO || no->tipo == NO_TAREFA) {
                    unidade.assinaturas[no->nome] = no->filhos.size();
                    unidade.metadados.funcoes[no->nome] = no->filhos.size();
                    unidade.metadados.contratosFuncoes[no->nome] = contratoDeFuncaoBR(no.get());
                } else if (no->tipo == NO_CLASSE || no->tipo == NO_CONTRATO) {
                    MetadadosClasseSemanticosBR classe;
                    classe.classeMae = no->valTexto;
                    classe.ehContrato = no->tipo == NO_CONTRATO;
                    size_t inicioContrato = 0;
                    while (inicioContrato < no->operador.size()) {
                        const size_t fimContrato = no->operador.find(',', inicioContrato);
                        classe.contratosImplementados.push_back(no->operador.substr(
                            inicioContrato, fimContrato == std::string::npos
                                ? std::string::npos : fimContrato - inicioContrato));
                        if (fimContrato == std::string::npos) break;
                        inicioContrato = fimContrato + 1;
                    }
                    for (const auto& membro : no->filhos) {
                        if (!membro || (membro->tipo != NO_FUNCAO && membro->tipo != NO_TAREFA))
                            continue;
                        classe.metodos[membro->nome] = membro->filhos.size();
                        classe.contratosMetodos[membro->nome] = contratoDeFuncaoBR(membro.get());
                        if (membro->nome == "construtor") {
                            std::map<std::string, std::string> tiposParametros;
                            for (const auto& parametro : membro->filhos)
                                if (parametro && parametro->tipo == NO_IDENTIFICADOR && !parametro->operador.empty())
                                    tiposParametros[parametro->nome] = parametro->operador;
                            std::set<std::string> ambiguas;
                            for (const auto& instrucao : membro->propriedades)
                                if (instrucao.second) coletarPropriedadesConstrutorBR(
                                    instrucao.second.get(), tiposParametros, classe.propriedades, ambiguas);
                        }
                    }
                    unidade.metadados.classes[no->nome] = std::move(classe);
                }
            }
        }
        for (const auto& no : unidade.ast->filhos) {
            if (!no || (no->tipo != NO_FUNCAO && no->tipo != NO_TAREFA)) continue;
            const std::string retorno = inferirRetornoConstrutorBR(
                no.get(), unidade.metadados.classes);
            if (!retorno.empty())
                unidade.metadados.retornosFuncoes[no->nome] = retorno;
        }
    }

    std::filesystem::path resolverModulo(
        const std::string& solicitado, const std::filesystem::path& diretorioImportador) const {
        std::filesystem::path pedido(solicitado);
        if (pedido.extension() != ".br") pedido += ".br";
        const std::string nomePacote = pedido.stem().string();
        std::vector<std::filesystem::path> candidatos;
        auto adicionar = [&](const std::filesystem::path& p) {
            candidatos.push_back(p.lexically_normal());
        };

        if (pedido.is_absolute()) {
            adicionar(pedido);
        } else {
            auto atual = diretorioImportador.empty()
                ? std::filesystem::path(".") : diretorioImportador;
            while (!atual.empty()) {
                adicionar(atual / pedido);
                adicionar(atual / "lib" / pedido);
                if (!pedido.has_parent_path() && !nomePacote.empty()) {
                    adicionar(atual / nomePacote / (nomePacote + ".br"));
                    adicionar(atual / "lib" / nomePacote / (nomePacote + ".br"));
                }
                auto pai = atual.parent_path();
                if (pai == atual) break;
                atual = pai;
            }
            adicionar(diretorioRaiz / pedido);
            adicionar(diretorioRaiz / "lib" / pedido);
            adicionar(pedido);
            adicionar(std::filesystem::path("lib") / pedido);
            if (!pedido.has_parent_path() && !nomePacote.empty())
                adicionar(diretorioRaiz / "lib" / nomePacote / (nomePacote + ".br"));
        }

        for (const auto& candidato : candidatos) {
            std::error_code ec;
            if (std::filesystem::is_regular_file(candidato, ec))
                return normalizar(candidato);
        }
        return {};
    }

    Unidade* carregarModulo(const std::filesystem::path& caminho, const NoAST* importacao) {
        const auto canonico = normalizar(caminho);
        const std::string chave = canonico.generic_string();
        auto existente = unidades.find(chave);
        if (existente != unidades.end()) return existente->second.get();

        auto unidade = std::make_unique<Unidade>();
        unidade->chave = chave;
        unidade->caminho = canonico;
        Unidade* ponteiro = unidade.get();
        unidades.emplace(chave, std::move(unidade));

        const std::string fonte = ServicoArquivo::ler(chave);
        if (fonte.empty()) {
            erros.push_back(contexto(canonico, importacao) +
                "módulo vazio ou impossível de ler: '" + chave + "'");
            return ponteiro;
        }

        try {
            LexerBR lexer(fonte);
            auto tokens = lexer.tokenizar();
            ParserBR parser(tokens);
            ponteiro->dono = parser.parse();
            if (parser.temErros()) {
                for (const auto& erro : parser.getErros())
                    erros.push_back("Erro de sintaxe no módulo '" + chave + "': " + erro);
                ponteiro->dono.reset();
                return ponteiro;
            }
            ponteiro->ast = ponteiro->dono.get();
            coletarExportacoes(*ponteiro);
        } catch (const std::exception& erro) {
            erros.push_back("Erro ao analisar módulo '" + chave + "': " + erro.what());
            ponteiro->dono.reset();
            ponteiro->ast = nullptr;
        }
        return ponteiro;
    }

    void relatarCiclo(const Unidade& origem, const Unidade& destino, const NoAST* importacao) {
        const std::string chaveCiclo = origem.chave + "->" + destino.chave;
        if (!ciclosRelatados.insert(chaveCiclo).second) return;

        std::ostringstream caminho;
        auto inicio = std::find(pilha.begin(), pilha.end(), destino.chave);
        if (inicio == pilha.end()) inicio = pilha.begin();
        bool primeiro = true;
        for (auto it = inicio; it != pilha.end(); ++it) {
            if (!primeiro) caminho << " -> ";
            caminho << *it;
            primeiro = false;
        }
        if (!primeiro) caminho << " -> ";
        caminho << destino.chave;
        erros.push_back(contexto(origem.caminho, importacao) +
            "dependência circular detectada: " + caminho.str());
    }

    void visitar(Unidade& unidade) {
        if (!unidade.ast || unidade.estado == 2) return;
        if (unidade.estado == 1) return;

        unidade.estado = 1;
        pilha.push_back(unidade.chave);
        std::map<std::string, std::string> aliasesModulo;
        std::map<std::string, std::string> simbolosImportados;
        std::map<std::string, size_t> assinaturasImportadas;
        std::map<std::string, ContratoFuncaoSemanticoBR> contratosImportados;
        std::map<std::string, MetadadosModuloSemanticosBR> modulosImportados;
        std::map<std::string, MetadadosClasseSemanticosBR> classesImportadas;
        std::map<std::string, std::string> retornosImportados;
        std::vector<const NoAST*> importacoes;
        coletarImportacoes(unidade.ast, importacoes);

        for (const NoAST* importacao : importacoes) {
            if (!importacao || importacao->valTexto.empty()) {
                erros.push_back(contexto(unidade.caminho, importacao) +
                    "importação sem caminho de módulo");
                continue;
            }

            const auto caminhoModulo = resolverModulo(
                importacao->valTexto, unidade.caminho.parent_path());
            if (caminhoModulo.empty()) {
                erros.push_back(contexto(unidade.caminho, importacao) +
                    "módulo '" + importacao->valTexto + "' não encontrado");
                continue;
            }

            Unidade* modulo = carregarModulo(caminhoModulo, importacao);
            if (!modulo || !modulo->ast) continue;
            if (modulo->estado == 1) relatarCiclo(unidade, *modulo, importacao);
            else visitar(*modulo);

            if (importacao->operador == "seletivo") {
                for (const auto& item : importacao->filhos) {
                    if (!item) continue;
                    const std::string origem = item->nome;
                    const std::string destino = item->valTexto.empty() ? origem : item->valTexto;
                    if (!modulo->globais.count(origem)) {
                        erros.push_back(contexto(unidade.caminho, item.get()) +
                            "símbolo '" + origem + "' não exportado pelo módulo '" +
                            importacao->valTexto + "'");
                        continue;
                    }

                    const std::string identidade = modulo->chave + "::" + origem;
                    auto inserido = simbolosImportados.emplace(destino, identidade);
                    if (!inserido.second && inserido.first->second != identidade) {
                        erros.push_back(contexto(unidade.caminho, item.get()) +
                            "símbolo importado duplicado: '" + destino + "'");
                        continue;
                    }
                    auto assinatura = modulo->assinaturas.find(origem);
                    if (assinatura != modulo->assinaturas.end())
                        assinaturasImportadas[destino] = assinatura->second;
                    auto contrato = modulo->metadados.contratosFuncoes.find(origem);
                    if (contrato != modulo->metadados.contratosFuncoes.end())
                        contratosImportados[destino] = contrato->second;
                    auto classeImportada = modulo->metadados.classes.find(origem);
                    if (classeImportada != modulo->metadados.classes.end())
                        classesImportadas[destino] = classeImportada->second;

                    auto retornoImportado = modulo->metadados.retornosFuncoes.find(origem);
                    if (retornoImportado != modulo->metadados.retornosFuncoes.end()) {
                        const std::string tipoCanonico =
                            "@" + modulo->chave + "::" + retornoImportado->second;
                        retornosImportados[destino] = tipoCanonico;
                        auto classeRetornada =
                            modulo->metadados.classes.find(retornoImportado->second);
                        if (classeRetornada != modulo->metadados.classes.end())
                            classesImportadas[tipoCanonico] = classeRetornada->second;
                    }
                }
            } else {
                std::string alias = importacao->nome;
                if (alias.empty()) {
                    std::filesystem::path apelido(importacao->valTexto);
                    if (apelido.extension() == ".br") apelido.replace_extension();
                    alias = apelido.filename().string();
                }
                if (!alias.empty()) {
                    auto inserido = aliasesModulo.emplace(alias, modulo->chave);
                    if (!inserido.second && inserido.first->second != modulo->chave) {
                        erros.push_back(contexto(unidade.caminho, importacao) +
                            "alias de módulo duplicado: '" + alias + "'");
                    } else {
                        modulosImportados[alias] = modulo->metadados;
                    }
                }
            }
        }

        const auto errosSemanticos = verificarSemanticaBR(
            unidade.ast, assinaturasImportadas, modulosImportados,
            classesImportadas, retornosImportados, contratosImportados);
        for (const auto& erro : errosSemanticos)
            erros.push_back("Módulo '" + unidade.chave + "': " + erro);

        pilha.pop_back();
        unidade.estado = 2;
    }

public:
    std::vector<std::string> analisar(const NoAST* raiz, const std::string& caminhoRaiz) {
        erros.clear();
        pilha.clear();
        unidades.clear();
        ciclosRelatados.clear();

        const auto caminho = normalizar(std::filesystem::path(caminhoRaiz));
        diretorioRaiz = caminho.parent_path();
        auto unidadeRaiz = std::make_unique<Unidade>();
        unidadeRaiz->chave = caminho.generic_string();
        unidadeRaiz->caminho = caminho;
        unidadeRaiz->ast = raiz;
        coletarExportacoes(*unidadeRaiz);
        Unidade* inicio = unidadeRaiz.get();
        unidades.emplace(inicio->chave, std::move(unidadeRaiz));
        visitar(*inicio);
        return erros;
    }
};

static std::vector<std::string> verificarProjetoModulosBR(
    const NoAST* raiz, const std::string& caminhoRaiz) {
    VerificadorProjetoModulosBR verificador;
    return verificador.analisar(raiz, caminhoRaiz);
}

int main(int argc, char* argv[]) {
    try {
        if (argc < 2) {
            std::cout << "Runtime BR Nativo v" << VERSAO_BR << std::endl;
            std::cout << "\nUso: br <arquivo.br> [argumentos...]" << std::endl;
            std::cout << "  br --check arquivo.br  Validar sem executar" << std::endl;
            std::cout << "  br -i                  Modo interativo (REPL)" << std::endl;
            std::cout << "  br compilar a.br -o a.brc  Compila para BRC1" << std::endl;
            std::cout << "  br arquivo.brc       Executa bytecode" << std::endl;
            std::cout << "  br -c \"código\"      Executar código de uma linha" << std::endl;
            std::cout << "  br --help            Exibir ajuda" << std::endl;
            std::cout << "  br --version         Exibir versão" << std::endl;
            return 1;
        }
        
        std::string comando = argv[1];
        if (comando == "--help" || comando == "-h") {
            std::cout << "Runtime BR Nativo v" << VERSAO_BR << std::endl;
            std::cout << "\nComandos:" << std::endl;
            std::cout << "  br arquivo.br        Executa um programa BR" << std::endl;
            std::cout << "  br arquivo.brc       Executa bytecode BRC1" << std::endl;
            std::cout << "  br compilar a.br -o a.brc  Compila BRC1" << std::endl;
            std::cout << "  br --check a.br      Valida sintaxe e semântica sem executar" << std::endl;
            std::cout << "  br -i                Modo interativo (REPL)" << std::endl;
            std::cout << "  br -c \"código\"      Executa código de uma linha" << std::endl;
            std::cout << "  br --help            Exibe ajuda" << std::endl;
            std::cout << "  br --version         Exibe versão" << std::endl;
            std::cout << "  br --stats           Exibe o estado das otimizações (em desenvolvimento)" << std::endl;
            return 0;
        }
        if (comando == "--version" || comando == "-v") { 
            std::cout << "BR " << VERSAO_BR << " (Runtime Nativo C++)" << std::endl;
            return 0; 
        }
        if (comando == "--stats") {
            std::cout << "Runtime BR: execução C++ nativa ativa." << std::endl;
            std::cout << "Coleta de ciclos: ativa em pontos seguros. JIT e especialização: desativados." << std::endl;
            return 0;
        }
        if (comando == "--check") {
            if (argc < 3) {
                std::cerr << "Uso: br --check <arquivo.br>" << std::endl;
                return 2;
            }
            const std::string caminhoCheck = argv[2];
            if (!ServicoArquivo::existe(caminhoCheck)) {
                std::cerr << "Arquivo não encontrado: " << caminhoCheck << std::endl;
                return 1;
            }
            const std::string fonteCheck = ServicoArquivo::ler(caminhoCheck);
            if (fonteCheck.empty()) {
                std::cerr << "Arquivo vazio." << std::endl;
                return 1;
            }
            LexerBR lexerCheck(fonteCheck);
            auto tokensCheck = lexerCheck.tokenizar();
            ParserBR parserCheck(tokensCheck);
            auto astCheck = parserCheck.parse();
            if (parserCheck.temErros()) {
                for (const auto& erro : parserCheck.getErros()) std::cerr << erro << std::endl;
                return 1;
            }
            const auto errosProjeto = verificarProjetoModulosBR(astCheck.get(), caminhoCheck);
            if (!errosProjeto.empty()) {
                for (const auto& erro : errosProjeto) std::cerr << erro << std::endl;
                return 1;
            }
            std::cout << "Sem erros sintáticos, semânticos ou de dependências: " << caminhoCheck << std::endl;
            return 0;
        }
        if (comando == "compilar") {
            if (argc < 3) { std::cerr << "Uso: br compilar <arquivo.br> [-o saida.brc]" << std::endl; return 2; }
            std::string origem=argv[2],destino;
            if(argc>=5&&std::string(argv[3])=="-o")destino=argv[4];
            else {size_t p=origem.find_last_of('.');destino=(p==std::string::npos?origem:origem.substr(0,p))+".brc";}
            if(!ServicoArquivo::existe(origem)){std::cerr<<"Arquivo não encontrado: "<<origem<<std::endl;return 1;}
            std::string fonte=ServicoArquivo::ler(origem);if(fonte.empty()){std::cerr<<"Arquivo vazio."<<std::endl;return 1;}
            LexerBR lexer(fonte);auto tokens=lexer.tokenizar();ParserBR parser(tokens);auto ast=parser.parse();
            if(parser.temErros()){for(const auto&e:parser.getErros())std::cerr<<e<<std::endl;return 1;}
            std::filesystem::path fontePath(origem);
            std::string diretorioFonte=fontePath.parent_path().empty()?std::string("."):fontePath.parent_path().generic_string();
            const auto errosProjeto = verificarProjetoModulosBR(ast.get(), origem);
            if (!errosProjeto.empty()) {
                for (const auto& erro : errosProjeto) std::cerr << erro << std::endl;
                return 1;
            }
            CompiladorBRC1 c;c.compilar(ast.get(),diretorioFonte);c.salvar(destino);
            std::cout<<"BRC1 criado: "<<destino<<" | constantes "<<c.constantesCount()<<" | funções "<<c.funcoesCount()<<" | classes "<<c.classesCount()<<" | módulos "<<c.modulosCount()<<" | código "<<c.bytesCount()<<" bytes"<<std::endl;return 0;
        }
        if(comando=="--quiet"&&argc<3){std::cerr<<"Uso: br --quiet <arquivo.br|arquivo.brc>"<<std::endl;return 2;}
        if (comando == "-i") { executarREPL(); return 0; }
        if (comando == "-c" && argc > 2) {
            std::string codigo = argv[2];
            LexerBR lexer(codigo); auto tokens = lexer.tokenizar();
            ParserBR parser(tokens); auto ast = parser.parse();
            if (parser.temErros()) { for (auto& e : parser.getErros()) std::cerr << e << std::endl; return 1; }
            const auto errosSemanticos = verificarSemanticaBR(ast.get());
            if (!errosSemanticos.empty()) {
                for (const auto& e : errosSemanticos) std::cerr << e << std::endl;
                return 1;
            }
            VMBR vm; vm.executar(ast.get()); return 0;
        }
        
        const bool quieto=(comando=="--quiet");
        std::string caminho=quieto?argv[2]:comando;
        if(!ServicoArquivo::existe(caminho)){std::cerr<<"Erro: Arquivo '"<<caminho<<"' não encontrado."<<std::endl;return 1;}
        if(caminho.size()>=4&&caminho.substr(caminho.size()-4)==".brc"){
            VMBRC1 vm;vm.carregar(caminho);
            if(!quieto){std::cout<<"Executando bytecode "<<caminho<<"..."<<std::endl<<"----------------------------------------"<<std::endl;}
            vm.executar();
            if(!quieto){std::cout<<"----------------------------------------"<<std::endl<<"Execução BRC1 concluída com sucesso!"<<std::endl;}
            return 0;
        }
        std::string codigo=ServicoArquivo::ler(caminho);
        if(codigo.empty()){std::cerr<<"Erro: Arquivo vazio."<<std::endl;return 1;}
        if(!quieto)std::cout<<"Executando "<<caminho<<"..."<<std::endl<<"----------------------------------------"<<std::endl;
        LexerBR lexer(codigo); auto tokens = lexer.tokenizar();
        ParserBR parser(tokens); auto ast = parser.parse();
        if (parser.temErros()) { for (auto& e : parser.getErros()) std::cerr << e << std::endl; return 1; }
        const auto errosProjeto = verificarProjetoModulosBR(ast.get(), caminho);
        if (!errosProjeto.empty()) {
            for (const auto& erro : errosProjeto) std::cerr << erro << std::endl;
            return 1;
        }

        std::string diretorioBase = ".";
        const size_t separador = caminho.find_last_of("/\\");
        if (separador != std::string::npos)
            diretorioBase = caminho.substr(0, separador);
        VMBR vm(diretorioBase);
        vm.executar(ast.get());
        
        if(!quieto)std::cout<<"----------------------------------------"<<std::endl<<"Execução concluída com sucesso!"<<std::endl;
        
    } catch (const ErroRuntime& e) {
        std::cerr << "Erro [Linha " << e.linha << "]: " << e.mensagem << std::endl;
        return 1;
    } catch (const std::exception& e) {
        std::cerr << "Erro: " << e.what() << std::endl;
        return 1;
    }
    
    return 0;
}