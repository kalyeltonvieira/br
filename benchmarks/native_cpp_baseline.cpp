#include <iostream>
#include <map>
#include <string>
#include <variant>
#include <vector>

#if defined(__GNUC__)
__attribute__((noinline))
#endif
long long incrementar(long long valor) {
    return valor + 1;
}

using Item = std::map<std::string, std::variant<int, std::string>>;

int main() {
    volatile long long soma = 0;
    for (int i = 0; i < 300000; ++i) {
        soma = soma + 1;
    }

    volatile long long resultado = 0;
    for (int i = 0; i < 50000; ++i) {
        resultado = incrementar(resultado);
    }

    std::vector<Item> itens;
    itens.reserve(250);
    for (int i = 0; i < 250; ++i) {
        itens.emplace_back();
        itens.back().emplace("valor", 42);
        itens.back().emplace("etiqueta", std::string("br"));
    }

    std::cout << "arithmetic_checksum=" << soma << '\n';
    std::cout << "function_checksum=" << resultado << '\n';
    std::cout << "allocation_checksum=" << itens.size() << '\n';
    return 0;
}
