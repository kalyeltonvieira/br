// Serviço GUI Nativo para BR
#ifndef SERVICO_GUI_H
#define SERVICO_GUI_H

#include <string>
#include <vector>
#include <functional>
#include <memory>

#ifdef _WIN32
    #include <windows.h>
#endif

// Estrutura de um controle pertencente à janela BR.
struct ComponenteGUI {
    std::string tipo;  // "botao", "campo", "rotulo"
    std::string id;
    std::string texto;
    int x, y, largura, altura;
    int comandoId;
    std::function<void()> aoClicar;
#ifdef _WIN32
    HWND hwndControle;
#endif

    ComponenteGUI()
        : x(0), y(0), largura(100), altura(30), comandoId(0)
#ifdef _WIN32
        , hwndControle(nullptr)
#endif
    {}
};

// Serviço de GUI nativa. A implementação Win32 é usada no Windows;
// em plataformas sem backend gráfico, os métodos continuam disponíveis
// como stub de diagnóstico para permitir testes headless.
class ServicoGUI {
private:
    std::vector<std::shared_ptr<ComponenteGUI>> componentes;
    std::string tituloJanela;
    int larguraJanela, alturaJanela;
    bool janelaVisivel;
    int proximoComandoId;
    bool loopMensagensAtivo;

#ifdef _WIN32
    HWND hwndPrincipal;
    HINSTANCE hInstance;
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam);
    static ServicoGUI* instancia;
#endif

public:
    ServicoGUI();
    ~ServicoGUI();

    bool criarJanela(const std::string& titulo, int largura, int altura);
    bool adicionarBotao(const std::string& id, const std::string& texto,
                        int x, int y, std::function<void()> aoClicar = nullptr);
    bool adicionarCampo(const std::string& id, const std::string& texto,
                        int x, int y, int largura);
    bool adicionarRotulo(const std::string& id, const std::string& texto,
                         int x, int y);

    std::string obterValorCampo(const std::string& id);
    bool definirValorCampo(const std::string& id, const std::string& valor);
    bool acionarBotao(const std::string& id);

    void mostrar();
    void fechar();
    bool estaVisivel() const { return janelaVisivel; }
};

#endif // SERVICO_GUI_H
