#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct ValorAntigo {
    std::int64_t inteiro = 0;
    double decimal = 0.0;
    std::string texto;
    bool booleano = false;
    std::vector<ValorAntigo> lista;
    std::map<std::string, ValorAntigo> registro;
    std::shared_ptr<void> funcao, classe, modulo, instancia, tarefa, gerador, closure;
};

#if defined(__GNUC__)
__attribute__((noinline))
#endif
static std::int64_t consumir(const std::vector<ValorAntigo>& valores) {
    return valores.front().inteiro + static_cast<std::int64_t>(valores.size());
}

int main() {
    constexpr std::size_t quantidade = 4000;
    constexpr int repeticoes = 500;

    std::vector<ValorAntigo> base(quantidade);
    for (auto& valor : base) valor.inteiro = 7;

    volatile std::int64_t total = 0;
    for (int i = 0; i < repeticoes; ++i) {
        std::vector<ValorAntigo> copia = base; // simula a copia profunda antiga
        total = total + consumir(copia);
    }

    std::cout << "cow_copy_checksum=" << total << '\n';
    return total == 2003500 ? 0 : 1;
}
