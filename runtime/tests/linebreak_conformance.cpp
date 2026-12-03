#include "../include/linebreak_18.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
int main(int argc,char** argv) {
    if(argc!=2){std::cerr<<"Uso: linebreak_conformance LineBreakTest.txt\n";return 2;}
    std::ifstream file(argv[1]);if(!file){std::cerr<<"Não foi possível abrir "<<argv[1]<<"\n";return 2;}
    std::string line;size_t lineNo=0,count=0;
    while(std::getline(file,line)) {
        ++lineNo;const auto comment=line.find('#');if(comment!=std::string::npos)line.resize(comment);
        std::istringstream in(line);std::string token,text;std::vector<size_t> expected;bool previousWasCodepoint=false;
        while(in>>token) {
            if(token=="×"||token=="÷"||token=="!") {
                if(previousWasCodepoint&&token!="×")expected.push_back(text.size());
                previousWasCodepoint=false;continue;
            }
            char* end=nullptr;const unsigned long cp=std::strtoul(token.c_str(),&end,16);
            if(!end||*end!='\0'||cp>0x10FFFF){std::cerr<<"Token inválido em "<<argv[1]<<":"<<lineNo<<"\n";return 1;}
            unicode18::appendUtf8(text,static_cast<uint32_t>(cp));previousWasCodepoint=true;
        }
        if(text.empty())continue;
        const auto actual=unicode18::lineBreakOffsets(text);
        if(actual!=expected) {
            std::cerr<<"Falha UAX #14 Line Break em "<<argv[1]<<":"<<lineNo<<" esperado:";
            for(auto x:expected)std::cerr<<" "<<x;
            std::cerr<<" recebido:";
            for(auto x:actual)std::cerr<<" "<<x;
            std::cerr<<"\n";return 1;
        }
        ++count;
    }
    std::cout<<"Unicode 18.0.0: "<<count<<" casos UAX #14 Line Break aprovados\n";return 0;
}
