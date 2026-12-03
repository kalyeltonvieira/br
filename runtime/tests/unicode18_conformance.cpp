#include "../include/unicode_18.hpp"
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

static std::string trim(std::string s) {
    const auto a=s.find_first_not_of(" \t\r\n");
    if(a==std::string::npos)return {};
    const auto b=s.find_last_not_of(" \t\r\n");
    return s.substr(a,b-a+1);
}
static std::vector<uint32_t> parseHexSequence(const std::string& text) {
    std::vector<uint32_t> out; std::istringstream in(text); std::string token;
    while(in>>token) {
        char* end=nullptr; const unsigned long cp=std::strtoul(token.c_str(),&end,16);
        if(!end||*end!='\0'||cp>0x10FFFF) throw std::runtime_error("Ponto de código inválido: "+token);
        out.push_back(static_cast<uint32_t>(cp));
    }
    return out;
}
static std::string encode(const std::string& hex) { return unicode18::encodeUtf8(parseHexSequence(hex)); }

static bool testGraphemeBreak(const std::string& path,size_t& count) {
    std::ifstream file(path);
    if(!file){std::cerr<<"Não foi possível abrir "<<path<<"\n";return false;}
    std::string line; size_t lineNo=0;
    while(std::getline(file,line)) {
        ++lineNo; const auto comment=line.find('#'); if(comment!=std::string::npos)line.resize(comment);
        std::istringstream in(line); std::string token,text; std::vector<size_t> expected;
        while(in>>token) {
            if(token=="÷") { if(expected.empty()||expected.back()!=text.size())expected.push_back(text.size()); }
            else if(token=="×") continue;
            else {
                char* end=nullptr; const unsigned long cp=std::strtoul(token.c_str(),&end,16);
                if(!end||*end!='\0'||cp>0x10FFFF){std::cerr<<"Token inválido "<<path<<":"<<lineNo<<"\n";return false;}
                unicode18::appendUtf8(text,static_cast<uint32_t>(cp));
            }
        }
        if(expected.empty()&&text.empty())continue;
        if(expected.empty()||expected.back()!=text.size())expected.push_back(text.size());
        const auto actual=unicode18::graphemeBoundaries(text);
        if(actual!=expected) {
            std::cerr<<"Falha UAX #29 em "<<path<<":"<<lineNo<<" esperado:";
            for(auto x:expected)std::cerr<<" "<<x;
            std::cerr<<" recebido:";for(auto x:actual)std::cerr<<" "<<x;
            std::cerr<<"\n";return false;
        }
        ++count;
    }
    return true;
}
static bool testNormalization(const std::string& path,size_t& count) {
    std::ifstream file(path);
    if(!file){std::cerr<<"Não foi possível abrir "<<path<<"\n";return false;}
    std::string line; size_t lineNo=0;
    while(std::getline(file,line)) {
        ++lineNo; const auto comment=line.find('#'); if(comment!=std::string::npos)line.resize(comment);
        const std::string clean=trim(line);
        if(clean.empty()||clean[0]=='@')continue;
        std::vector<std::string> columns; size_t start=0;
        for(;;) {
            const auto sep=line.find(';',start);
            if(sep==std::string::npos) { columns.push_back(trim(line.substr(start))); break; }
            columns.push_back(trim(line.substr(start,sep-start)));
            start=sep+1;
        }
        if(!columns.empty()&&columns.back().empty())columns.pop_back();
        if(columns.size()!=5){std::cerr<<"Quantidade de colunas inválida "<<path<<":"<<lineNo<<"\\n";return false;}
        try {
            const std::string c1=encode(columns[0]),c2=encode(columns[1]),c3=encode(columns[2]),
                              c4=encode(columns[3]),c5=encode(columns[4]);
            const auto nfc=[](const std::string& s){return unicode18::normalizeUtf8(s,"NFC");};
            const auto nfd=[](const std::string& s){return unicode18::normalizeUtf8(s,"NFD");};
            if(nfc(c1)!=c2||nfc(c2)!=c2||nfc(c3)!=c2||nfc(c4)!=c4||nfc(c5)!=c4||
               nfd(c1)!=c3||nfd(c2)!=c3||nfd(c3)!=c3||nfd(c4)!=c5||nfd(c5)!=c5) {
                std::cerr<<"Falha UAX #15 em "<<path<<":"<<lineNo<<"\n";return false;
            }
        } catch(const std::exception& e) {
            std::cerr<<"Erro UAX #15 em "<<path<<":"<<lineNo<<": "<<e.what()<<"\n";return false;
        }
        ++count;
    }
    return true;
}
int main(int argc,char** argv) {
    if(argc!=3){std::cerr<<"Uso: unicode18_conformance GraphemeBreakTest.txt NormalizationTest.txt\n";return 2;}
    size_t graphemes=0,normalization=0;
    if(!testGraphemeBreak(argv[1],graphemes))return 1;
    if(!testNormalization(argv[2],normalization))return 1;
    bool invalidRejected=false;
    try{(void)unicode18::graphemeBoundaries(std::string("\xC0\xAF",2));}
    catch(const std::invalid_argument&){invalidRejected=true;}
    if(!invalidRejected){std::cerr<<"UTF-8 inválido não foi rejeitado\n";return 1;}
    std::cout<<"Unicode 18.0.0: "<<graphemes<<" casos UAX #29 e "<<normalization<<" linhas UAX #15 aprovados\n";
    return 0;
}
