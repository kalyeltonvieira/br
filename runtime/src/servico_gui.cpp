// Serviço GUI nativo para a linguagem BR.
#define UNICODE
#define _UNICODE
#include "servico_gui.h"

#include <algorithm>
#include <iostream>
#include <string>
#include <utility>

#ifdef _WIN32
#include <cstdint>

ServicoGUI* ServicoGUI::instancia = nullptr;

namespace {
std::wstring brUtf8ParaWide(const std::string& texto) {
    if (texto.empty()) return {};
    const int tamanho = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, texto.data(),
        static_cast<int>(texto.size()), nullptr, 0);
    if (tamanho <= 0) return std::wstring(texto.begin(), texto.end());

    std::wstring resultado(static_cast<size_t>(tamanho), L'\0');
    MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, texto.data(),
        static_cast<int>(texto.size()), resultado.data(), tamanho);
    return resultado;
}

std::string brWideParaUtf8(const std::wstring& texto) {
    if (texto.empty()) return {};
    const int tamanho = WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, texto.data(),
        static_cast<int>(texto.size()), nullptr, 0, nullptr, nullptr);
    if (tamanho <= 0) return std::string(texto.begin(), texto.end());

    std::string resultado(static_cast<size_t>(tamanho), '\0');
    WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, texto.data(),
        static_cast<int>(texto.size()), resultado.data(), tamanho, nullptr, nullptr);
    return resultado;
}
}

LRESULT CALLBACK ServicoGUI::WindowProc(
    HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    if (uMsg == WM_COMMAND && instancia && HIWORD(wParam) == BN_CLICKED) {
        const int comando = LOWORD(wParam);
        for (const auto& componente : instancia->componentes) {
            if (componente && componente->tipo == "botao" &&
                componente->comandoId == comando) {
                if (componente->aoClicar) {
                    try {
                        componente->aoClicar();
                    } catch (const std::exception& erro) {
                        std::cerr << "[GUI BR] Falha no evento do botão: "
                                  << erro.what() << std::endl;
                    } catch (...) {
                        std::cerr << "[GUI BR] Falha desconhecida no evento do botão"
                                  << std::endl;
                    }
                }
                return 0;
            }
        }
    }

    if (uMsg == WM_DESTROY) {
        if (instancia && instancia->hwndPrincipal == hwnd) {
            instancia->hwndPrincipal = nullptr;
            instancia->janelaVisivel = false;
            if (instancia->loopMensagensAtivo) PostQuitMessage(0);
        }
        return 0;
    }

    return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}
#endif

ServicoGUI::ServicoGUI()
    : larguraJanela(400),
      alturaJanela(300),
      janelaVisivel(false),
      proximoComandoId(1000),
      loopMensagensAtivo(false)
#ifdef _WIN32
      , hwndPrincipal(nullptr),
      hInstance(GetModuleHandleW(nullptr))
#endif
{
#ifdef _WIN32
    instancia = this;
#endif
}

ServicoGUI::~ServicoGUI() {
    fechar();
#ifdef _WIN32
    if (instancia == this) instancia = nullptr;
#endif
}

bool ServicoGUI::criarJanela(const std::string& titulo, int largura, int altura) {
    if (largura <= 0 || altura <= 0 || largura > 10000 || altura > 10000)
        return false;

#ifdef _WIN32
    if (hwndPrincipal) DestroyWindow(hwndPrincipal);
#endif
    componentes.clear();
    proximoComandoId = 1000;
    tituloJanela = titulo;
    larguraJanela = largura;
    alturaJanela = altura;

#ifdef _WIN32
    WNDCLASSW classe = {};
    classe.lpfnWndProc = WindowProc;
    classe.hInstance = hInstance;
    classe.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    classe.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    classe.lpszClassName = L"BRGUIWindow";

    if (!RegisterClassW(&classe) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        std::cerr << "[GUI BR] Não foi possível registrar a classe da janela"
                  << std::endl;
        return false;
    }

    const std::wstring tituloWide = brUtf8ParaWide(titulo);
    hwndPrincipal = CreateWindowExW(
        0, classe.lpszClassName, tituloWide.c_str(), WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, largura, altura,
        nullptr, nullptr, hInstance, nullptr);

    if (!hwndPrincipal) {
        std::cerr << "[GUI BR] Não foi possível criar a janela" << std::endl;
        janelaVisivel = false;
        return false;
    }
#else
    std::cout << "[GUI BR] Janela criada: " << titulo << " ("
              << largura << "x" << altura << ")" << std::endl;
    std::cout << "[GUI BR] Backend gráfico nativo disponível somente no Windows."
              << std::endl;
#endif

    janelaVisivel = true;
    return true;
}

bool ServicoGUI::adicionarBotao(
    const std::string& id, const std::string& texto,
    int x, int y, std::function<void()> aoClicar) {
    if (id.empty() || larguraJanela <= 0 || alturaJanela <= 0) return false;

    auto botao = std::make_shared<ComponenteGUI>();
    botao->tipo = "botao";
    botao->id = id;
    botao->texto = texto;
    botao->x = x;
    botao->y = y;
    botao->largura = 120;
    botao->altura = 32;
    botao->comandoId = proximoComandoId++;
    botao->aoClicar = std::move(aoClicar);

#ifdef _WIN32
    if (hwndPrincipal) {
        const std::wstring textoWide = brUtf8ParaWide(texto);
        botao->hwndControle = CreateWindowExW(
            0, L"BUTTON", textoWide.c_str(),
            WS_TABSTOP | WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            x, y, botao->largura, botao->altura,
            hwndPrincipal,
            reinterpret_cast<HMENU>(static_cast<intptr_t>(botao->comandoId)),
            hInstance, nullptr);
        if (!botao->hwndControle) return false;
    }
#else
    std::cout << "[GUI BR] Botão adicionado: " << id << " = \"" << texto
              << "\" em (" << x << "," << y << ")" << std::endl;
#endif

    componentes.push_back(std::move(botao));
    return true;
}

bool ServicoGUI::adicionarCampo(
    const std::string& id, const std::string& texto,
    int x, int y, int largura) {
    if (id.empty() || largura <= 0 || largura > 10000) return false;

    auto campo = std::make_shared<ComponenteGUI>();
    campo->tipo = "campo";
    campo->id = id;
    campo->texto = texto;
    campo->x = x;
    campo->y = y;
    campo->largura = largura;
    campo->altura = 28;

#ifdef _WIN32
    if (hwndPrincipal) {
        const std::wstring textoWide = brUtf8ParaWide(texto);
        campo->hwndControle = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"EDIT", textoWide.c_str(),
            WS_TABSTOP | WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            x, y, largura, campo->altura,
            hwndPrincipal, nullptr, hInstance, nullptr);
        if (!campo->hwndControle) return false;
    }
#else
    std::cout << "[GUI BR] Campo adicionado: " << id << " = \"" << texto
              << "\" em (" << x << "," << y << ")" << std::endl;
#endif

    componentes.push_back(std::move(campo));
    return true;
}

bool ServicoGUI::adicionarRotulo(
    const std::string& id, const std::string& texto, int x, int y) {
    if (id.empty()) return false;

    auto rotulo = std::make_shared<ComponenteGUI>();
    rotulo->tipo = "rotulo";
    rotulo->id = id;
    rotulo->texto = texto;
    rotulo->x = x;
    rotulo->y = y;
    rotulo->largura = 260;
    rotulo->altura = 24;

#ifdef _WIN32
    if (hwndPrincipal) {
        const std::wstring textoWide = brUtf8ParaWide(texto);
        rotulo->hwndControle = CreateWindowExW(
            0, L"STATIC", textoWide.c_str(), WS_CHILD | WS_VISIBLE,
            x, y, rotulo->largura, rotulo->altura,
            hwndPrincipal, nullptr, hInstance, nullptr);
        if (!rotulo->hwndControle) return false;
    }
#else
    std::cout << "[GUI BR] Rótulo adicionado: " << id << " = \"" << texto
              << "\" em (" << x << "," << y << ")" << std::endl;
#endif

    componentes.push_back(std::move(rotulo));
    return true;
}

std::string ServicoGUI::obterValorCampo(const std::string& id) {
    for (const auto& componente : componentes) {
        if (!componente || componente->id != id || componente->tipo != "campo")
            continue;
#ifdef _WIN32
        if (componente->hwndControle) {
            const int tamanho = GetWindowTextLengthW(componente->hwndControle);
            std::wstring valor(static_cast<size_t>(tamanho) + 1, L'\0');
            const int lido = GetWindowTextW(
                componente->hwndControle, valor.data(),
                static_cast<int>(valor.size()));
            valor.resize(static_cast<size_t>(std::max(0, lido)));
            componente->texto = brWideParaUtf8(valor);
        }
#endif
        return componente->texto;
    }
    return "";
}

bool ServicoGUI::definirValorCampo(const std::string& id, const std::string& valor) {
    for (const auto& componente : componentes) {
        if (!componente || componente->id != id || componente->tipo != "campo")
            continue;
        componente->texto = valor;
#ifdef _WIN32
        if (componente->hwndControle) {
            const std::wstring valorWide = brUtf8ParaWide(valor);
            return SetWindowTextW(componente->hwndControle, valorWide.c_str()) != 0;
        }
#endif
        return true;
    }
    return false;
}

bool ServicoGUI::acionarBotao(const std::string& id) {
    for (const auto& componente : componentes) {
        if (!componente || componente->id != id || componente->tipo != "botao")
            continue;
        std::cerr << "[GUI DEBUG trigger] id=" << id << " callback=" << static_cast<bool>(componente->aoClicar) << std::endl;
        if (!componente->aoClicar) return false;
        componente->aoClicar();
        return true;
    }
    return false;
}

void ServicoGUI::mostrar() {
#ifdef _WIN32
    if (!hwndPrincipal) return;
    ShowWindow(hwndPrincipal, SW_SHOW);
    UpdateWindow(hwndPrincipal);
    loopMensagensAtivo = true;

    MSG mensagem;
    int resultado = 0;
    while ((resultado = GetMessageW(&mensagem, nullptr, 0, 0)) > 0) {
        TranslateMessage(&mensagem);
        DispatchMessageW(&mensagem);
    }
    if (resultado == -1)
        std::cerr << "[GUI BR] Erro ao processar mensagens da janela" << std::endl;
    loopMensagensAtivo = false;
#else
    std::cout << "[GUI BR] Mostrando janela: " << tituloJanela << std::endl;
    std::cout << "[GUI BR] Componentes: " << componentes.size() << std::endl;
#endif
}

void ServicoGUI::fechar() {
#ifdef _WIN32
    if (hwndPrincipal) {
        HWND janela = hwndPrincipal;
        DestroyWindow(janela);
        // WM_DESTROY zera o handle e encerra o loop de mensagens quando ativo.
        if (hwndPrincipal == janela) hwndPrincipal = nullptr;
    }
#endif
    janelaVisivel = false;
}
