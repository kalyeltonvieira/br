#include "../include/colecao_cow.hpp"

#include <cassert>
#include <iostream>
#include <string>

struct TesteValor {
    int numero = 0;
    bool contemClosure = false;
    bool cowCompartilhavel() const noexcept { return !contemClosure; }
};

int main() {
    using br::CowMap;
    using br::CowVector;

    CowVector<int> vazioA;
    CowVector<int> vazioB = vazioA;
    CowMap<std::string, int> vazioRegistroA;
    CowMap<std::string, int> vazioRegistroB = vazioRegistroA;
    assert(vazioA.identidadeArmazenamento() == nullptr);
    assert(vazioB.identidadeArmazenamento() == nullptr);
    assert(vazioRegistroA.identidadeArmazenamento() == nullptr);
    assert(vazioRegistroB.identidadeArmazenamento() == nullptr);

    CowVector<int> original{10, 20, 30};
    CowVector<int> copia = original;
    assert(original.identidadeArmazenamento() == copia.identidadeArmazenamento());
    assert(original.proprietariosArmazenamento() == 2);
    assert(copia[1] == 20); // leitura não separa o buffer
    assert(original.identidadeArmazenamento() == copia.identidadeArmazenamento());

    copia.push_back(40);
    assert(original.size() == 3 && copia.size() == 4);
    assert(original.identidadeArmazenamento() != copia.identidadeArmazenamento());
    copia.definir(0, 99);
    assert(original[0] == 10 && copia[0] == 99);

    CowVector<int> insercao = original;
    insercao.insert(insercao.begin() + 1, 15);
    assert(original.size() == 3 && insercao.size() == 4 && insercao[1] == 15);

    CowVector<int> remocao = original;
    remocao.erase(remocao.begin());
    assert(original.size() == 3 && remocao.size() == 2 && remocao[0] == 20);

    CowMap<std::string, int> registro;
    registro.definir("versao", 1);
    CowMap<std::string, int> registroCopia = registro;
    assert(registro.identidadeArmazenamento() == registroCopia.identidadeArmazenamento());
    assert(registroCopia.find("versao")->second == 1);
    registroCopia.definir("versao", 2);
    registroCopia.definir("nome", 7);
    assert(registro.at("versao") == 1 && registro.size() == 1);
    assert(registroCopia.at("versao") == 2 && registroCopia.at("nome") == 7);
    assert(registro.identidadeArmazenamento() != registroCopia.identidadeArmazenamento());

    // Nested COW: outer and inner buffers detach independently.
    CowVector<CowMap<std::string, int>> aninhado;
    CowMap<std::string, int> item;
    item.definir("valor", 5);
    aninhado.push_back(item);
    CowVector<CowMap<std::string, int>> aninhadoCopia = aninhado;
    aninhadoCopia.mutavel(0).definir("valor", 8);
    assert(aninhado[0].at("valor") == 5);
    assert(aninhadoCopia[0].at("valor") == 8);

    // A collection that contains a closure-like value is never shared.
    CowVector<TesteValor> comClosure;
    comClosure.push_back(TesteValor{42, true});
    CowVector<TesteValor> copiaComClosure = comClosure;
    assert(comClosure.identidadeArmazenamento() != copiaComClosure.identidadeArmazenamento());
    assert(!comClosure.podeCompartilhar() && !copiaComClosure.podeCompartilhar());
    copiaComClosure.definir(0, TesteValor{7, false});
    assert(comClosure[0].numero == 42 && copiaComClosure[0].numero == 7);

    std::cout << "COW_NATIVE_TESTS=PASS\n";
    return 0;
}
