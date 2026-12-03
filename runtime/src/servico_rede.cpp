// Implementação do Serviço de Rede Nativo BR
#include "servico_rede.h"
#include <iostream>
#include <sstream>
#include <cstring>
#include <algorithm>
#include <regex>
#include <thread>
#include <chrono>
#include <atomic>
#include <unordered_map>
#include <memory>
#include <array>
#include <cstdint>
#include <random>
#include <set>
#include <cctype>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#if defined(_MSC_VER)
#pragma comment(lib, "ws2_32.lib")
#endif
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
#endif

// Cache DNS
std::map<std::string, std::vector<std::string>> ServicoRede::cache_dns;
std::mutex ServicoRede::cache_mutex;

namespace {
    bool inicializado_winsock = false;

#ifdef _WIN32
    bool iniciar_winsock() {
        if (!inicializado_winsock) {
            WSADATA wsa;
            if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
                return false;
            }
            inicializado_winsock = true;
        }
        return true;
    }
#endif

    void fechar_socket_plataforma(int fd) {
#ifdef _WIN32
        closesocket(fd);
#else
        close(fd);
#endif
    }

    void interromper_socket_plataforma(int fd) {
        if (fd < 0) return;
#ifdef _WIN32
        shutdown(fd, SD_BOTH);
#else
        shutdown(fd, SHUT_RDWR);
#endif
        fechar_socket_plataforma(fd);
    }
}


// ============ BASE WEBSOCKET RFC 6455 ============
namespace {
constexpr size_t LIMITE_MENSAGEM_WEBSOCKET = 64u * 1024u;
const std::string GUID_WEBSOCKET = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
uint32_t rotacionarEsquerda(uint32_t v,unsigned b){return(v<<b)|(v>>(32-b));}
std::string apararWebSocket(std::string s){size_t a=s.find_first_not_of(" \t\r\n");if(a==std::string::npos)return "";size_t z=s.find_last_not_of(" \t\r\n");return s.substr(a,z-a+1);}
std::array<unsigned char,20> sha1(const std::string& entrada){
 std::string d=entrada;uint64_t bits=static_cast<uint64_t>(d.size())*8u;d.push_back(static_cast<char>(0x80));while(d.size()%64!=56)d.push_back('\0');for(int i=7;i>=0;--i)d.push_back(static_cast<char>((bits>>(i*8))&255));
 uint32_t h0=0x67452301,h1=0xEFCDAB89,h2=0x98BADCFE,h3=0x10325476,h4=0xC3D2E1F0;
 for(size_t p=0;p<d.size();p+=64){uint32_t w[80]{};for(int i=0;i<16;++i){size_t q=p+static_cast<size_t>(i)*4;w[i]=(uint32_t(static_cast<unsigned char>(d[q]))<<24)|(uint32_t(static_cast<unsigned char>(d[q+1]))<<16)|(uint32_t(static_cast<unsigned char>(d[q+2]))<<8)|uint32_t(static_cast<unsigned char>(d[q+3]));}
 for(int i=16;i<80;++i)w[i]=rotacionarEsquerda(w[i-3]^w[i-8]^w[i-14]^w[i-16],1);
 uint32_t a=h0,b=h1,c=h2,e=h4,x=h3;for(int i=0;i<80;++i){uint32_t f=0,k=0;if(i<20){f=(b&c)|((~b)&x);k=0x5A827999;}else if(i<40){f=b^c^x;k=0x6ED9EBA1;}else if(i<60){f=(b&c)|(b&x)|(c&x);k=0x8F1BBCDC;}else{f=b^c^x;k=0xCA62C1D6;}uint32_t t=rotacionarEsquerda(a,5)+f+e+k+w[i];e=x;x=c;c=rotacionarEsquerda(b,30);b=a;a=t;}h0+=a;h1+=b;h2+=c;h3+=x;h4+=e;}
 std::array<unsigned char,20> out{};uint32_t v[5]={h0,h1,h2,h3,h4};for(size_t i=0;i<5;++i)for(size_t j=0;j<4;++j)out[i*4+j]=static_cast<unsigned char>((v[i]>>(24-j*8))&255);return out;
}
std::string base64Codificar(const unsigned char* p,size_t n){static const char t[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";std::string o;o.reserve(((n+2)/3)*4);for(size_t i=0;i<n;i+=3){uint32_t a=p[i],b=i+1<n?p[i+1]:0,c=i+2<n?p[i+2]:0,v=(a<<16)|(b<<8)|c;o+=t[(v>>18)&63];o+=t[(v>>12)&63];o+=i+1<n?t[(v>>6)&63]:'=';o+=i+2<n?t[v&63]:'=';}return o;}
bool base64Decodificar(const std::string& s,std::string& o){if(s.empty()||s.size()%4)return false;auto val=[](unsigned char c)->int{if(c>='A'&&c<='Z')return c-'A';if(c>='a'&&c<='z')return c-'a'+26;if(c>='0'&&c<='9')return c-'0'+52;if(c=='+')return 62;if(c=='/')return 63;return -1;};o.clear();for(size_t i=0;i<s.size();i+=4){bool p2=s[i+2]=='=',p3=s[i+3]=='=';if(s[i]=='='||s[i+1]=='='||(p2&&!p3)||((p2||p3)&&i+4!=s.size()))return false;int a=val(s[i]),b=val(s[i+1]),c=p2?0:val(s[i+2]),d=p3?0:val(s[i+3]);if(a<0||b<0||c<0||d<0)return false;uint32_t v=(uint32_t(a)<<18)|(uint32_t(b)<<12)|(uint32_t(c)<<6)|uint32_t(d);o.push_back(char((v>>16)&255));if(!p2)o.push_back(char((v>>8)&255));if(!p3)o.push_back(char(v&255));}return true;}
std::string valorCabecalho(const RequisicaoHTTP& r,const std::string& nome){std::string n=nome;std::transform(n.begin(),n.end(),n.begin(),[](unsigned char c){return char(std::tolower(c));});for(const auto& h:r.cabecalhos){std::string k=h.first;std::transform(k.begin(),k.end(),k.begin(),[](unsigned char c){return char(std::tolower(c));});if(k==n)return h.second;}return "";}
bool cabecalhoContemToken(const std::string& v,const std::string& t){std::stringstream ss(v);std::string p;while(std::getline(ss,p,',')){p=apararWebSocket(p);std::transform(p.begin(),p.end(),p.begin(),[](unsigned char c){return char(std::tolower(c));});if(p==t)return true;}return false;}
bool utf8Valido(const std::string& s){const auto*p=reinterpret_cast<const unsigned char*>(s.data());size_t i=0;while(i<s.size()){unsigned char c=p[i++];if(c<=0x7f)continue;if(c>=0xc2&&c<=0xdf){if(i>=s.size()||(p[i++]&0xc0)!=0x80)return false;}else if(c>=0xe0&&c<=0xef){if(i+1>=s.size())return false;unsigned char a=p[i++],b=p[i++];if((b&0xc0)!=0x80)return false;if(c==0xe0){if(a<0xa0||a>0xbf)return false;}else if(c==0xed){if(a<0x80||a>0x9f)return false;}else if((a&0xc0)!=0x80)return false;}else if(c>=0xf0&&c<=0xf4){if(i+2>=s.size())return false;unsigned char a=p[i++],b=p[i++],d=p[i++];if((b&0xc0)!=0x80||(d&0xc0)!=0x80)return false;if(c==0xf0){if(a<0x90||a>0xbf)return false;}else if(c==0xf4){if(a<0x80||a>0x8f)return false;}else if((a&0xc0)!=0x80)return false;}else return false;}return true;}
bool receberExatamente(int s,char* p,size_t n){size_t r=0;while(r<n){int k=recv(s,p+r,static_cast<int>(n-r),0);if(k<=0)return false;r+=static_cast<size_t>(k);}return true;}
struct QuadroWebSocket{bool final=false,mascarado=false;unsigned char opcode=0;std::string payload;};
bool lerQuadroWebSocket(int s,bool exigeMascara,QuadroWebSocket& q){unsigned char h[2]{};if(!receberExatamente(s,reinterpret_cast<char*>(h),2))return false;q.final=(h[0]&0x80)!=0;q.opcode=h[0]&15;q.mascarado=(h[1]&0x80)!=0;if((h[0]&0x70)||q.mascarado!=exigeMascara)return false;uint64_t n=h[1]&127;if(n==126){unsigned char x[2]{};if(!receberExatamente(s,reinterpret_cast<char*>(x),2))return false;n=(uint64_t(x[0])<<8)|x[1];if(n<126)return false;}else if(n==127){unsigned char x[8]{};if(!receberExatamente(s,reinterpret_cast<char*>(x),8)||(x[0]&0x80))return false;n=0;for(auto c:x)n=(n<<8)|c;if(n<=65535)return false;}if(n>LIMITE_MENSAGEM_WEBSOCKET)return false;if(q.opcode>=8&&(!q.final||n>125))return false;unsigned char mask[4]{};if(q.mascarado&&!receberExatamente(s,reinterpret_cast<char*>(mask),4))return false;q.payload.assign(static_cast<size_t>(n),'\0');if(n&&!receberExatamente(s,q.payload.data(),static_cast<size_t>(n)))return false;if(q.mascarado)for(size_t i=0;i<q.payload.size();++i)q.payload[i]=char(static_cast<unsigned char>(q.payload[i])^mask[i%4]);return true;}
std::string criarQuadroWebSocket(unsigned char op,const std::string& p,bool mascara){if(p.size()>LIMITE_MENSAGEM_WEBSOCKET)return "";std::string q;q.push_back(char(0x80|(op&15)));unsigned char m=mascara?0x80:0;if(p.size()<=125)q.push_back(char(m|p.size()));else if(p.size()<=65535){q.push_back(char(m|126));q.push_back(char((p.size()>>8)&255));q.push_back(char(p.size()&255));}else{q.push_back(char(m|127));uint64_t n=p.size();for(int i=7;i>=0;--i)q.push_back(char((n>>(i*8))&255));}if(mascara){std::array<unsigned char,4> k{};std::random_device rd;for(auto&b:k)b=static_cast<unsigned char>(rd());q.append(reinterpret_cast<const char*>(k.data()),k.size());for(size_t i=0;i<p.size();++i)q.push_back(char(static_cast<unsigned char>(p[i])^k[i%4]));}else q+=p;return q;}
bool enviarQuadroWebSocket(int s,unsigned char op,const std::string& p,bool mascara){std::string q=criarQuadroWebSocket(op,p,mascara);return !q.empty()&&ServicoRede::enviar_socket_publico(s,q);}
bool validarHandshakeWebSocket(const RequisicaoHTTP&r,std::string&accept,int&status){status=400;if(r.metodo!="GET"||r.protocolo!="HTTP/1.1")return false;std::string up=valorCabecalho(r,"Upgrade");std::transform(up.begin(),up.end(),up.begin(),[](unsigned char c){return char(std::tolower(c));});if(up!="websocket"||!cabecalhoContemToken(valorCabecalho(r,"Connection"),"upgrade"))return false;if(valorCabecalho(r,"Sec-WebSocket-Version")!="13"){status=426;return false;}std::string key=apararWebSocket(valorCabecalho(r,"Sec-WebSocket-Key")),decoded;if(!base64Decodificar(key,decoded)||decoded.size()!=16)return false;auto digest=sha1(key+GUID_WEBSOCKET);accept=base64Codificar(digest.data(),digest.size());return true;}
std::string respostaFechamentoWebSocket(uint16_t code){return std::string(1,char((code>>8)&255))+char(code&255);}
}

// ============ HTTP CLIENT ============

RespostaHTTP ServicoRede::http_get(const std::string& url) {
    return fazer_requisicao_http("GET", url, "", {});
}

RespostaHTTP ServicoRede::http_post(const std::string& url, const std::string& dados) {
    return fazer_requisicao_http("POST", url, dados, {});
}

RespostaHTTP ServicoRede::http_put(const std::string& url, const std::string& dados) {
    return fazer_requisicao_http("PUT", url, dados, {});
}

RespostaHTTP ServicoRede::http_delete(const std::string& url) {
    return fazer_requisicao_http("DELETE", url, "", {});
}

RespostaHTTP ServicoRede::http_patch(const std::string& url, const std::string& dados) {
    return fazer_requisicao_http("PATCH", url, dados, {});
}

RespostaHTTP ServicoRede::http_request(const std::string& metodo, const std::string& url,
                                        const std::string& dados,
                                        const std::map<std::string, std::string>& cabecalhos) {
    return fazer_requisicao_http(metodo, url, dados, cabecalhos);
}

// ============ VALIDAÇÃO DE URL ============

bool ServicoRede::url_valida(const std::string& url) {
    // Regex simples para validar URL
    std::regex url_regex(
        R"(^(https?:\/\/)?([\da-z\.-]+)\.([a-z\.]{2,6})([\/\w \.-]*)*\/?$)",
        std::regex::icase
    );
    return std::regex_match(url, url_regex);
}

std::map<std::string, std::string> ServicoRede::url_parsear(const std::string& url) {
    std::map<std::string, std::string> partes;
    
    std::regex url_regex(
        R"(^((https?)://)?([^:/?#]+)(:(\d+))?([^?#]*)(\?([^#]*))?(#(.*))?)",
        std::regex::icase
    );
    
    std::smatch match;
    if (std::regex_match(url, match, url_regex)) {
        partes["protocolo"] = match[2].str();
        partes["host"] = match[3].str();
        partes["porta"] = match[5].str();
        partes["caminho"] = match[6].str();
        partes["query"] = match[8].str();
        partes["fragmento"] = match[10].str();
        
        if (partes["protocolo"].empty()) partes["protocolo"] = "http";
        if (partes["porta"].empty()) {
            partes["porta"] = partes["protocolo"] == "https" ? "443" : "80";
        }
    }
    
    return partes;
}

// ============ CODIFICAÇÃO URL ============

std::string ServicoRede::url_codificar(const std::string& texto) {
    std::string resultado;
    
    for (unsigned char c : texto) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            resultado += c;
        } else {
            char buf[4];
            snprintf(buf, sizeof(buf), "%%%02X", c);
            resultado += buf;
        }
    }
    
    return resultado;
}

std::string ServicoRede::url_decodificar(const std::string& texto) {
    std::string resultado;
    
    for (size_t i = 0; i < texto.length(); ++i) {
        if (texto[i] == '+') {
            resultado += ' ';
            continue;
        }
        if (texto[i] == '%' && i + 2 < texto.length()) {
            char hex[3] = {texto[i+1], texto[i+2], '\0'};
            char* endptr;
            long val = strtol(hex, &endptr, 16);
            if (*endptr == '\0') {
                resultado += static_cast<char>(val);
                i += 2;
                continue;
            }
        }
        resultado += texto[i];
    }
    
    return resultado;
}

// ============ DNS ============

std::vector<std::string> ServicoRede::dns_resolver(const std::string& hostname) {
    // Verificar cache primeiro
    {
        std::lock_guard<std::mutex> lock(cache_mutex);
        auto it = cache_dns.find(hostname);
        if (it != cache_dns.end()) {
            return it->second;
        }
    }
    
    std::vector<std::string> ips;
    
    struct addrinfo hints, *result;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    
    int rc = getaddrinfo(hostname.c_str(), nullptr, &hints, &result);
    if (rc == 0) {
        for (struct addrinfo* p = result; p != nullptr; p = p->ai_next) {
            char ip[INET6_ADDRSTRLEN];
            
            if (p->ai_family == AF_INET) {
                struct sockaddr_in* addr = (struct sockaddr_in*)p->ai_addr;
                inet_ntop(AF_INET, &addr->sin_addr, ip, sizeof(ip));
                ips.push_back(ip);
            } else if (p->ai_family == AF_INET6) {
                struct sockaddr_in6* addr = (struct sockaddr_in6*)p->ai_addr;
                inet_ntop(AF_INET6, &addr->sin6_addr, ip, sizeof(ip));
                ips.push_back(ip);
            }
        }
        freeaddrinfo(result);
    }
    
    // Atualizar cache
    if (!ips.empty()) {
        std::lock_guard<std::mutex> lock(cache_mutex);
        cache_dns[hostname] = ips;
    }
    
    return ips;
}

std::string ServicoRede::dns_reverso(const std::string& ip) {
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = inet_addr(ip.c_str());
    
    char host[NI_MAXHOST];
    int rc = getnameinfo((struct sockaddr*)&addr, sizeof(addr), host, sizeof(host), nullptr, 0, 0);
    
    if (rc == 0) {
        return host;
    }
    
    return "";
}

// ============ UTILITÁRIOS DE REDE ============

std::string ServicoRede::ip_local() {
    char hostname[1024];
    if (gethostname(hostname, sizeof(hostname)) == 0) {
        struct addrinfo hints, *result;
        memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        
        if (getaddrinfo(hostname, nullptr, &hints, &result) == 0) {
            for (struct addrinfo* p = result; p != nullptr; p = p->ai_next) {
                if (p->ai_family == AF_INET) {
                    struct sockaddr_in* addr = (struct sockaddr_in*)p->ai_addr;
                    char ip[INET_ADDRSTRLEN];
                    inet_ntop(AF_INET, &addr->sin_addr, ip, sizeof(ip));
                    
                    // Ignorar loopback
                    if (std::string(ip) != "127.0.0.1") {
                        freeaddrinfo(result);
                        return ip;
                    }
                }
            }
            freeaddrinfo(result);
        }
    }
    
    return "127.0.0.1";
}

std::string ServicoRede::ip_publico() {
    // Tentar obter IP público via API externa
    RespostaHTTP resp = http_get("http://api.ipify.org");
    if (!resp.falhou && resp.codigo == 200) {
        return resp.conteudo;
    }
    
    return "";
}

bool ServicoRede::verificar_conectividade() {
    RespostaHTTP resp = http_get("http://google.com");
    return !resp.falhou;
}

bool ServicoRede::ping(const std::string& host, int timeout_ms) {
#ifdef _WIN32
    // No Windows, ping requer CreateProcess
    std::string cmd = "ping -n 1 -w " + std::to_string(timeout_ms) + " " + host + " > nul 2>&1";
    return system(cmd.c_str()) == 0;
#else
    std::string cmd = "ping -c 1 -W " + std::to_string(timeout_ms / 1000) + " " + host + " > /dev/null 2>&1";
    return system(cmd.c_str()) == 0;
#endif
}

// ============ MÉTODOS PRIVADOS ============

RespostaHTTP ServicoRede::fazer_requisicao_http(const std::string& metodo, const std::string& url,
                                                 const std::string& dados,
                                                 const std::map<std::string, std::string>& cabecalhos) {
    RespostaHTTP resposta;
    
    int porta;
    std::string host = extrair_host_porta(url, porta);
    
    if (host.empty()) {
        resposta.falhou = true;
        resposta.erro = "URL inválida: " + url;
        return resposta;
    }
    
    int socket_fd;
    if (!conectar_socket(host, porta, socket_fd)) {
        resposta.falhou = true;
        resposta.erro = "Não foi possível conectar a " + host + ":" + std::to_string(porta);
        return resposta;
    }
    
    // Construir requisição HTTP
    std::string caminho = "/";
    size_t pos = url.find(host);
    if (pos != std::string::npos) {
        pos += host.length();
        if (url[pos] == ':') {
            // Pular porta
            pos = url.find('/', pos);
        }
        if (pos != std::string::npos && pos < url.length()) {
            caminho = url.substr(pos);
        } else {
            caminho = "/";
        }
    }
    
    std::stringstream req;
    req << metodo << " " << caminho << " HTTP/1.1\r\n";
    req << "Host: " << host << "\r\n";
    
    for (const auto& [chave, valor] : cabecalhos) {
        req << chave << ": " << valor << "\r\n";
    }
    
    if (!dados.empty()) {
        req << "Content-Length: " << dados.length() << "\r\n";
        req << "Content-Type: application/json\r\n";
    }
    
    req << "Connection: close\r\n\r\n";
    
    if (!dados.empty()) {
        req << dados;
    }
    
    if (!enviar_socket(socket_fd, req.str())) {
        resposta.falhou = true;
        resposta.erro = "Erro ao enviar requisição";
        fechar_socket_plataforma(socket_fd);
        return resposta;
    }
    
    std::string resposta_raw = receber_socket(socket_fd, 5000);
    fechar_socket_plataforma(socket_fd);
    
    if (resposta_raw.empty()) {
        resposta.falhou = true;
        resposta.erro = "Resposta vazia";
        return resposta;
    }
    
    // Parsear resposta HTTP
    size_t linha_end = resposta_raw.find("\r\n");
    if (linha_end == std::string::npos) {
        resposta.falhou = true;
        resposta.erro = "Resposta HTTP inválida";
        return resposta;
    }
    
    std::string linha_status = resposta_raw.substr(0, linha_end);
    sscanf(linha_status.c_str(), "HTTP/1.%*d %d", &resposta.codigo);
    
    size_t cabecalhos_end = resposta_raw.find("\r\n\r\n");
    if (cabecalhos_end != std::string::npos) {
        std::string cabecalhos_str = resposta_raw.substr(linha_end + 2, cabecalhos_end - linha_end - 2);
        resposta.cabecalhos = parsear_cabecalhos_http(cabecalhos_str);
        resposta.conteudo = resposta_raw.substr(cabecalhos_end + 4);
    } else {
        resposta.conteudo = resposta_raw;
    }
    
    resposta.falhou = false;
    return resposta;
}

std::string ServicoRede::extrair_host_porta(const std::string& url, int& porta) {
    porta = 80;
    
    // Remover protocolo
    std::string url_limpa = url;
    size_t pos = url.find("://");
    if (pos != std::string::npos) {
        if (url.substr(0, pos) == "https") porta = 443;
        url_limpa = url.substr(pos + 3);
    }
    
    // Extrair host (até /, : ou fim)
    size_t path_start = url_limpa.find('/');
    if (path_start == 0) path_start = std::string::npos;
    
    size_t porta_pos = url_limpa.find(':');
    size_t host_end = url_limpa.find_first_of("/:");
    
    std::string host;
    if (host_end == std::string::npos) {
        host = url_limpa;
    } else {
        host = url_limpa.substr(0, host_end);
    }
    
    // Extrair porta explícita
    if (porta_pos != std::string::npos) {
        size_t porta_end = url_limpa.find('/', porta_pos);
        if (porta_end == std::string::npos) {
            porta_end = url_limpa.length();
        }
        std::string porta_str = url_limpa.substr(porta_pos + 1, porta_end - porta_pos - 1);
        try {
            porta = std::stoi(porta_str);
        } catch (...) {}
    }
    
    return host;
}

std::string ServicoRede::construir_cabecalhos_http(const std::map<std::string, std::string>& cabecalhos) {
    std::string resultado;
    for (const auto& [chave, valor] : cabecalhos) {
        resultado += chave + ": " + valor + "\r\n";
    }
    return resultado;
}

std::map<std::string, std::string> ServicoRede::parsear_cabecalhos_http(const std::string& cabecalhos) {
    std::map<std::string, std::string> resultado;
    std::stringstream ss(cabecalhos);
    std::string linha;
    
    while (std::getline(ss, linha, '\n')) {
        if (linha.back() == '\r') linha.pop_back();
        
        size_t colon = linha.find(':');
        if (colon != std::string::npos) {
            std::string chave = linha.substr(0, colon);
            std::string valor = linha.substr(colon + 1);
            
            // Remover espaços
            chave.erase(0, chave.find_first_not_of(" \t"));
            chave.erase(chave.find_last_not_of(" \t") + 1);
            valor.erase(0, valor.find_first_not_of(" \t"));
            valor.erase(valor.find_last_not_of(" \t") + 1);
            
            resultado[chave] = valor;
        }
    }
    
    return resultado;
}

bool ServicoRede::conectar_socket(const std::string& host, int porta, int& socket_fd) {
#ifdef _WIN32
    if (!iniciar_winsock()) return false;
#endif
    
    struct addrinfo hints, *result;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    
    std::string porta_str = std::to_string(porta);
    int rc = getaddrinfo(host.c_str(), porta_str.c_str(), &hints, &result);
    if (rc != 0) return false;
    
    for (struct addrinfo* p = result; p != nullptr; p = p->ai_next) {
        socket_fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (socket_fd < 0) continue;
        
        // Timeout de conexão
#ifdef _WIN32
        u_long mode = 1;
        ioctlsocket(socket_fd, FIONBIO, &mode);
#else
        int flags = fcntl(socket_fd, F_GETFL, 0);
        fcntl(socket_fd, F_SETFL, flags | O_NONBLOCK);
#endif
        
        if (connect(socket_fd, p->ai_addr, p->ai_addrlen) < 0) {
#ifdef _WIN32
            if (WSAGetLastError() != WSAEWOULDBLOCK) {
                fechar_socket_plataforma(socket_fd);
                continue;
            }
#else
            if (errno != EINPROGRESS) {
                fechar_socket_plataforma(socket_fd);
                continue;
            }
#endif
            
            // Aguardar conexão
            fd_set fdset;
            FD_ZERO(&fdset);
            FD_SET(socket_fd, &fdset);
            
            struct timeval tv;
            tv.tv_sec = 5;
            tv.tv_usec = 0;
            
            if (select(socket_fd + 1, nullptr, &fdset, nullptr, &tv) <= 0) {
                fechar_socket_plataforma(socket_fd);
                continue;
            }
            
            int so_error;
            socklen_t len = sizeof(so_error);
            getsockopt(socket_fd, SOL_SOCKET, SO_ERROR, (char*)&so_error, &len);
            if (so_error != 0) {
                fechar_socket_plataforma(socket_fd);
                continue;
            }
        }
        
        // Voltar para modo bloqueante
#ifdef _WIN32
        u_long mode_block = 0;
        ioctlsocket(socket_fd, FIONBIO, &mode_block);
#else
        fcntl(socket_fd, F_SETFL, flags & ~O_NONBLOCK);
#endif
        
        freeaddrinfo(result);
        return true;
    }
    
    freeaddrinfo(result);
    fechar_socket_plataforma(socket_fd);
    return false;
}

bool ServicoRede::enviar_socket(int socket_fd, const std::string& dados) {
    size_t total = 0;
    size_t len = dados.length();
    
    while (total < len) {
        int sent = send(socket_fd, dados.c_str() + total, len - total, 0);
        if (sent < 0) return false;
        total += sent;
    }
    
    return true;
}

std::string ServicoRede::receber_socket(int socket_fd, int timeout_ms) {
    std::string resultado;
    char buffer[4096];
    
    // Configurar timeout
#ifdef _WIN32
    int timeout = timeout_ms;
    setsockopt(socket_fd, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout));
#else
    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    setsockopt(socket_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif
    
    while (true) {
        int bytes = recv(socket_fd, buffer, sizeof(buffer) - 1, 0);
        if (bytes < 0) {
#ifdef _WIN32
            if (WSAGetLastError() == WSAETIMEDOUT) break;
#else
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
#endif
            break;
        }
        if (bytes == 0) break;
        
        buffer[bytes] = '\0';
        resultado += buffer;
    }
    
    return resultado;
}

// ============ SERVIDOR HTTP COMPLETO ============

// Estruturas internas do servidor
struct RotaHTTP {
    std::string metodo;
    std::string caminho;
    std::vector<std::string> parametros;
    HandlerHTTP handler;
};

struct RotaWebSocket { std::string caminho; HandlerWebSocket handler; };

struct ServidorHTTPInterno {
    int id;
    int porta;
    int socket_servidor;
    std::atomic<bool> rodando;
    std::vector<RotaHTTP> rotas;
    std::vector<MiddlewareHTTP> middlewares;
    std::vector<RotaWebSocket> rotas_websocket;
    std::mutex websockets_mutex;
    std::set<int> websockets_ativos;
    std::thread thread_aceitacao;
    
    ServidorHTTPInterno(int pid, int pporta) : id(pid), porta(pporta), socket_servidor(-1), rodando(false) {}
};

static std::unordered_map<int, std::shared_ptr<ServidorHTTPInterno>> servidores;
static std::mutex servidores_mutex;
static std::atomic<int> proximo_id_servidor{1};

// Funções auxiliares do servidor
namespace {
    std::vector<std::string> dividir(const std::string& s, char delim) {
        std::vector<std::string> resultado;
        std::stringstream ss(s);
        std::string item;
        while (std::getline(ss, item, delim)) {
            if (!item.empty()) resultado.push_back(item);
        }
        return resultado;
    }
    
    std::string trim(const std::string& s) {
        size_t inicio = s.find_first_not_of(" \t\r\n");
        if (inicio == std::string::npos) return "";
        size_t fim = s.find_last_not_of(" \t\r\n");
        return s.substr(inicio, fim - inicio + 1);
    }
    
    std::string paraMinusculas(const std::string& s) {
        std::string r = s;
        std::transform(r.begin(), r.end(), r.begin(), ::tolower);
        return r;
    }
    
    std::map<std::string, std::string> parsearQueryString(const std::string& query) {
        std::map<std::string, std::string> resultado;
        if (query.empty()) return resultado;
        
        std::string q = query;
        if (q[0] == '?') q = q.substr(1);
        
        for (auto& par : dividir(q, '&')) {
            size_t igual = par.find('=');
            if (igual != std::string::npos) {
                std::string chave = ServicoRede::url_decodificar(par.substr(0, igual));
                std::string valor = ServicoRede::url_decodificar(par.substr(igual + 1));
                resultado[chave] = valor;
            } else {
                resultado[ServicoRede::url_decodificar(par)] = "";
            }
        }
        
        return resultado;
    }
    
    bool corresponderRota(const std::string& caminho_rota, const std::string& caminho_req,
                          std::map<std::string, std::string>& parametros_valores) {
        auto partes_rota = dividir(caminho_rota, '/');
        auto partes_req = dividir(caminho_req, '/');
        
        if (partes_rota.size() != partes_req.size()) return false;
        
        parametros_valores.clear();
        for (size_t i = 0; i < partes_rota.size(); i++) {
            if (!partes_rota[i].empty() && partes_rota[i][0] == ':') {
                std::string nome = partes_rota[i].substr(1);
                parametros_valores[nome] = ServicoRede::url_decodificar(partes_req[i]);
            } else if (partes_rota[i] != partes_req[i]) {
                return false;
            }
        }
        
        return true;
    }
    
    std::string lerRequisicaoCompleta(int socket) {
        constexpr size_t LIMITE_REQUISICAO = 1024u * 1024u;
        std::string resultado;
        char buffer[8192];
        size_t tamanho_corpo = 0;
        bool possui_tamanho_corpo = false;

        while (resultado.size() <= LIMITE_REQUISICAO) {
            int bytes = recv(socket, buffer, sizeof(buffer), 0);
            if (bytes <= 0) break;
            resultado.append(buffer, static_cast<size_t>(bytes));
            if (resultado.size() > LIMITE_REQUISICAO) return "";

            const size_t headers_end = resultado.find("\r\n\r\n");
            if (headers_end == std::string::npos) continue;

            std::stringstream linhas(resultado.substr(0, headers_end));
            std::string linha;
            bool primeira = true;
            while (std::getline(linhas, linha)) {
                if (!linha.empty() && linha.back() == '\r') linha.pop_back();
                if (primeira) { primeira = false; continue; }
                const size_t colon = linha.find(':');
                if (colon == std::string::npos) continue;
                const std::string chave = paraMinusculas(trim(linha.substr(0, colon)));
                const std::string valor = trim(linha.substr(colon + 1));
                if (chave == "transfer-encoding" && paraMinusculas(valor) != "identity")
                    return "";
                if (chave == "content-length") {
                    try {
                        size_t consumidos = 0;
                        const unsigned long long declarado = std::stoull(valor, &consumidos);
                        if (consumidos != valor.size() || declarado > LIMITE_REQUISICAO)
                            return "";
                        tamanho_corpo = static_cast<size_t>(declarado);
                        possui_tamanho_corpo = true;
                    } catch (...) { return ""; }
                }
            }
            const size_t inicio_corpo = headers_end + 4;
            if (!possui_tamanho_corpo || resultado.size() >= inicio_corpo + tamanho_corpo)
                break;
        }
        return resultado;
    }

    RequisicaoHTTP parsearRequisicao(const std::string& raw) {
        RequisicaoHTTP req;
        const size_t separador = raw.find("\r\n\r\n");
        if (separador == std::string::npos) return req;
        std::stringstream ss(raw.substr(0, separador));
        std::string linha;
        if (!std::getline(ss, linha)) return req;
        if (!linha.empty() && linha.back() == '\r') linha.pop_back();
        std::stringstream linha_ss(linha);
        linha_ss >> req.metodo >> req.caminho >> req.protocolo;

        const size_t q_pos = req.caminho.find('?');
        if (q_pos != std::string::npos) {
            const std::string query_str = req.caminho.substr(q_pos);
            req.caminho = req.caminho.substr(0, q_pos);
            req.query = parsearQueryString(query_str);
        }
        while (std::getline(ss, linha)) {
            if (!linha.empty() && linha.back() == '\r') linha.pop_back();
            const size_t colon = linha.find(':');
            if (colon == std::string::npos) continue;
            const std::string chave = trim(linha.substr(0, colon));
            const std::string valor = trim(linha.substr(colon + 1));
            if (!chave.empty()) req.cabecalhos[chave] = valor;
        }
        req.corpo = raw.substr(separador + 4);
        for (const auto& cab : req.cabecalhos) {
            if (paraMinusculas(cab.first) == "content-length") {
                try {
                    const size_t esperado = static_cast<size_t>(std::stoull(cab.second));
                    if (req.corpo.size() > esperado) req.corpo.resize(esperado);
                } catch (...) { req.metodo.clear(); }
                break;
            }
        }
        return req;
    }
    
    std::string construirRespostaHTTP(const RespostaServidor& resp) {
        std::stringstream ss;
        ss << "HTTP/1.1 " << resp.codigo << " ";
        
        switch (resp.codigo) {
            case 200: ss << "OK"; break;
            case 201: ss << "Created"; break;
            case 204: ss << "No Content"; break;
            case 301: ss << "Moved Permanently"; break;
            case 302: ss << "Found"; break;
            case 400: ss << "Bad Request"; break;
            case 401: ss << "Unauthorized"; break;
            case 403: ss << "Forbidden"; break;
            case 404: ss << "Not Found"; break;
            case 405: ss << "Method Not Allowed"; break;
            case 500: ss << "Internal Server Error"; break;
            case 501: ss << "Not Implemented"; break;
            default: ss << "Unknown"; break;
        }
        
        ss << "\r\n";
        ss << "Content-Type: " << resp.tipo_conteudo << "\r\n";
        ss << "Content-Length: " << resp.conteudo.size() << "\r\n";
        ss << "Access-Control-Allow-Origin: *\r\n";
        ss << "Access-Control-Allow-Methods: GET, POST, PUT, DELETE, PATCH, OPTIONS\r\n";
        ss << "Access-Control-Allow-Headers: Content-Type, Authorization\r\n";
        ss << "Connection: close\r\n";
        
        for (const auto& [chave, valor] : resp.cabecalhos) {
            const std::string nome = paraMinusculas(chave);
            if (chave.empty() || chave.find_first_of("\r\n:") != std::string::npos ||
                valor.find_first_of("\r\n") != std::string::npos ||
                nome == "content-length" || nome == "content-type" || nome == "connection")
                continue;
            ss << chave << ": " << valor << "\r\n";
        }
        
        ss << "\r\n";
        ss << resp.conteudo;
        
        return ss.str();
    }
    
    void processarWebSocket(std::shared_ptr<ServidorHTTPInterno> servidor,int socket_cliente,
                             const RequisicaoHTTP& req,const HandlerWebSocket& handler) {
        std::string accept;int erro=400;
        if(!validarHandshakeWebSocket(req,accept,erro)){
            std::string r=erro==426?"HTTP/1.1 426 Upgrade Required\r\nSec-WebSocket-Version: 13\r\nContent-Length: 0\r\nConnection: close\r\n\r\n":"HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            ServicoRede::enviar_socket_publico(socket_cliente,r);return;
        }
        std::string resposta="HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: "+accept+"\r\n\r\n";
        if(!ServicoRede::enviar_socket_publico(socket_cliente,resposta))return;
#ifdef _WIN32
        int timeoutSemLimite = 0;
        setsockopt(socket_cliente, SOL_SOCKET, SO_RCVTIMEO,
                   reinterpret_cast<const char*>(&timeoutSemLimite), sizeof(timeoutSemLimite));
#else
        timeval timeoutSemLimite{};
        setsockopt(socket_cliente, SOL_SOCKET, SO_RCVTIMEO, &timeoutSemLimite, sizeof(timeoutSemLimite));
#endif
        {std::lock_guard<std::mutex> l(servidor->websockets_mutex);if(!servidor->rodando)return;servidor->websockets_ativos.insert(socket_cliente);}
        bool fragmentando=false;std::string fragmentada;
        while(servidor->rodando){
            QuadroWebSocket q;if(!lerQuadroWebSocket(socket_cliente,true,q))break;
            if(q.opcode==8){if(q.payload.size()==1)enviarQuadroWebSocket(socket_cliente,8,respostaFechamentoWebSocket(1002),false);else enviarQuadroWebSocket(socket_cliente,8,q.payload,false);break;}
            if(q.opcode==9){if(!enviarQuadroWebSocket(socket_cliente,10,q.payload,false))break;continue;}
            if(q.opcode==10)continue;
            if(q.opcode==2||(q.opcode==0&&!fragmentando)||(q.opcode!=0&&q.opcode!=1)){enviarQuadroWebSocket(socket_cliente,8,respostaFechamentoWebSocket(1003),false);break;}
            std::string mensagem;
            if(q.opcode==1){if(fragmentando){enviarQuadroWebSocket(socket_cliente,8,respostaFechamentoWebSocket(1002),false);break;}if(q.final)mensagem=std::move(q.payload);else{fragmentando=true;fragmentada=std::move(q.payload);continue;}}
            else{if(!fragmentando||fragmentada.size()+q.payload.size()>LIMITE_MENSAGEM_WEBSOCKET){enviarQuadroWebSocket(socket_cliente,8,respostaFechamentoWebSocket(1002),false);break;}fragmentada+=q.payload;if(!q.final)continue;mensagem=std::move(fragmentada);fragmentada.clear();fragmentando=false;}
            if(!utf8Valido(mensagem)){enviarQuadroWebSocket(socket_cliente,8,respostaFechamentoWebSocket(1007),false);break;}
            try{std::string retorno=handler(req,mensagem);if(retorno.size()>LIMITE_MENSAGEM_WEBSOCKET||!utf8Valido(retorno)||!enviarQuadroWebSocket(socket_cliente,1,retorno,false))break;}
            catch(...){enviarQuadroWebSocket(socket_cliente,8,respostaFechamentoWebSocket(1011),false);break;}
        }
        {std::lock_guard<std::mutex> l(servidor->websockets_mutex);servidor->websockets_ativos.erase(socket_cliente);}
    }

    void processarConexao(std::shared_ptr<ServidorHTTPInterno> servidor, int socket_cliente) {
#ifdef _WIN32
        int timeout_rede = 5000;
        setsockopt(socket_cliente, SOL_SOCKET, SO_RCVTIMEO,
                   reinterpret_cast<const char*>(&timeout_rede), sizeof(timeout_rede));
#else
        timeval timeout_rede{};
        timeout_rede.tv_sec = 5;
        setsockopt(socket_cliente, SOL_SOCKET, SO_RCVTIMEO, &timeout_rede, sizeof(timeout_rede));
#endif
        std::string raw = lerRequisicaoCompleta(socket_cliente);
        if (raw.empty()) {
            fechar_socket_plataforma(socket_cliente);
            return;
        }
        
        RequisicaoHTTP req = parsearRequisicao(raw);
        if (req.metodo.empty() || req.caminho.empty() ||
            (req.protocolo != "HTTP/1.0" && req.protocolo != "HTTP/1.1")) {
            RespostaServidor invalida = RespostaServidor::erro(400, "Requisição HTTP inválida");
            ServicoRede::enviar_socket_publico(socket_cliente, construirRespostaHTTP(invalida));
            fechar_socket_plataforma(socket_cliente);
            return;
        }

        RespostaServidor resposta;
        bool rota_encontrada = false;
        bool middleware_interrompeu = false;

        for (auto& middleware : servidor->middlewares) {
            bool continuar = false;
            try {
                continuar = middleware(req, resposta);
            } catch (const std::exception& erro) {
                resposta = RespostaServidor::erroInterno();
                resposta.conteudo = "Falha no middleware HTTP: " + std::string(erro.what());
            } catch (...) {
                resposta = RespostaServidor::erroInterno();
                resposta.conteudo = "Falha desconhecida no middleware HTTP";
            }
            if (!continuar) {
                middleware_interrompeu = true;
                break;
            }
        }

        if (middleware_interrompeu) {
            const std::string resposta_str = construirRespostaHTTP(resposta);
            ServicoRede::enviar_socket_publico(socket_cliente, resposta_str);
            fechar_socket_plataforma(socket_cliente);
            return;
        }

        // OPTIONS também percorre a cadeia; se nenhum middleware responder,
        // permanece disponível a resposta preflight padrão.
        if (req.metodo == "OPTIONS") {
            resposta.codigo = 204;
            resposta.conteudo = "";
            const std::string resposta_str = construirRespostaHTTP(resposta);
            ServicoRede::enviar_socket_publico(socket_cliente, resposta_str);
            fechar_socket_plataforma(socket_cliente);
            return;
        }

        for (const auto& rotaWs : servidor->rotas_websocket) {
            std::map<std::string, std::string> params;
            if (!corresponderRota(rotaWs.caminho, req.caminho, params)) continue;
            req.parametros = std::move(params);
            if (paraMinusculas(valorCabecalho(req, "Upgrade")) != "websocket") {
                RespostaServidor r=RespostaServidor::erro(426,"Esta rota exige WebSocket");
                r.cabecalhos["Sec-WebSocket-Version"]="13";
                ServicoRede::enviar_socket_publico(socket_cliente,construirRespostaHTTP(r));
                fechar_socket_plataforma(socket_cliente);return;
            }
            processarWebSocket(servidor,socket_cliente,req,rotaWs.handler);
            fechar_socket_plataforma(socket_cliente);return;
        }

        for (auto& rota : servidor->rotas) {
            if (paraMinusculas(rota.metodo) != paraMinusculas(req.metodo)) continue;
            
            std::map<std::string, std::string> params;
            if (corresponderRota(rota.caminho, req.caminho, params)) {
                req.parametros = params;
                try {
                    resposta = rota.handler(req);
                } catch (const std::exception& e) {
                    resposta = RespostaServidor::erroInterno();
                    resposta.conteudo = "<h1>500 - Erro interno</h1><p>" + std::string(e.what()) + "</p>";
                }
                rota_encontrada = true;
                break;
            }
        }
        
        if (!rota_encontrada) {
            resposta = RespostaServidor::naoEncontrado();
        }
        
        std::string resposta_str = construirRespostaHTTP(resposta);
        ServicoRede::enviar_socket_publico(socket_cliente, resposta_str);
        fechar_socket_plataforma(socket_cliente);
    }
    
    void threadAceitacao(std::shared_ptr<ServidorHTTPInterno> servidor) {
        while (servidor->rodando) {
            sockaddr_in cliente_endereco;
            socklen_t cliente_tamanho = sizeof(cliente_endereco);
            int socket_cliente = accept(servidor->socket_servidor, (struct sockaddr*)&cliente_endereco, &cliente_tamanho);
            
            if (socket_cliente < 0) {
                if (!servidor->rodando) break;
                continue;
            }
            
            std::thread([servidor, socket_cliente]() {
                processarConexao(servidor, socket_cliente);
            }).detach();
        }
    }
}

// API pública do servidor HTTP
int ServicoRede::criar_servidor(int porta, const std::string& endereco_bind) {
    if (porta < 0 || porta > 65535 || endereco_bind.empty()) return -1;
#ifdef _WIN32
    if (!iniciar_winsock()) return -1;
#endif
    const int id = proximo_id_servidor++;
    auto servidor = std::make_shared<ServidorHTTPInterno>(id, porta);
    servidor->socket_servidor = socket(AF_INET, SOCK_STREAM, 0);
    if (servidor->socket_servidor < 0) return -1;
    int opt = 1;
    setsockopt(servidor->socket_servidor, SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in endereco{};
    endereco.sin_family = AF_INET;
    endereco.sin_port = htons(static_cast<uint16_t>(porta));
    if (endereco_bind == "localhost") {
        endereco.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    } else if (inet_pton(AF_INET, endereco_bind.c_str(), &endereco.sin_addr) != 1) {
        fechar_socket_plataforma(servidor->socket_servidor);
        return -1;
    }
    if (bind(servidor->socket_servidor, reinterpret_cast<struct sockaddr*>(&endereco), sizeof(endereco)) < 0) {
        std::cerr << "[Rede BR] Erro ao fazer bind em " << endereco_bind << ":" << porta << std::endl;
        fechar_socket_plataforma(servidor->socket_servidor);
        return -1;
    }
    if (listen(servidor->socket_servidor, 32) < 0) {
        std::cerr << "[Rede BR] Erro ao escutar na porta " << porta << std::endl;
        fechar_socket_plataforma(servidor->socket_servidor);
        return -1;
    }
    sockaddr_in endereco_real{};
    socklen_t tamanho_endereco = sizeof(endereco_real);
    if (getsockname(servidor->socket_servidor,
                    reinterpret_cast<struct sockaddr*>(&endereco_real), &tamanho_endereco) == 0)
        servidor->porta = ntohs(endereco_real.sin_port);

    {
        std::lock_guard<std::mutex> lock(servidores_mutex);
        servidores[id] = servidor;
    }
    return id;
}

int ServicoRede::porta_servidor(int servidor_id) {
    std::lock_guard<std::mutex> lock(servidores_mutex);
    auto it = servidores.find(servidor_id);
    return it == servidores.end() ? -1 : it->second->porta;
}

bool ServicoRede::adicionar_rota(int servidor_id, const std::string& metodo, const std::string& caminho, HandlerHTTP handler) {
    std::lock_guard<std::mutex> lock(servidores_mutex);
    auto it = servidores.find(servidor_id);
    if (it == servidores.end() || it->second->rodando) return false;

    RotaHTTP rota;
    rota.metodo = metodo;
    rota.caminho = caminho;
    rota.handler = handler;
    
    for (auto& parte : dividir(caminho, '/')) {
        if (!parte.empty() && parte[0] == ':') {
            rota.parametros.push_back(parte.substr(1));
        }
    }
    
    it->second->rotas.push_back(rota);
    return true;
}

bool ServicoRede::adicionar_middleware(int servidor_id, MiddlewareHTTP middleware) {
    std::lock_guard<std::mutex> lock(servidores_mutex);
    auto it = servidores.find(servidor_id);
    if (it == servidores.end() || it->second->rodando) return false;

    it->second->middlewares.push_back(middleware);
    return true;
}

bool ServicoRede::adicionar_websocket(int servidor_id,const std::string& caminho,HandlerWebSocket handler) {
    if(!handler||caminho.empty()||caminho.front()!='/')return false;
    std::lock_guard<std::mutex> l(servidores_mutex);auto it=servidores.find(servidor_id);
    if(it==servidores.end()||it->second->rodando)return false;
    it->second->rotas_websocket.push_back({caminho,std::move(handler)});return true;
}

bool ServicoRede::iniciar_servidor(int servidor_id) {
    std::lock_guard<std::mutex> lock(servidores_mutex);
    auto it = servidores.find(servidor_id);
    if (it == servidores.end()) return false;
    
    auto& servidor = it->second;
    if (servidor->rodando) return true;
    
    servidor->rodando = true;
    servidor->thread_aceitacao = std::thread(threadAceitacao, servidor);
    
    std::cerr << "[Rede BR] Servidor HTTP rodando em http://localhost:" << servidor->porta << std::endl;
    return true;
}

bool ServicoRede::parar_servidor(int servidor_id) {
    std::lock_guard<std::mutex> lock(servidores_mutex);
    auto it = servidores.find(servidor_id);
    if (it == servidores.end()) return false;
    
    auto& servidor = it->second;
    servidor->rodando = false;
    {
        std::lock_guard<std::mutex> wsLock(servidor->websockets_mutex);
        for (int fd : servidor->websockets_ativos) {
#ifdef _WIN32
            shutdown(fd, SD_BOTH);
#else
            shutdown(fd, SHUT_RDWR);
#endif
        }
    }

    if (servidor->socket_servidor >= 0) {
        interromper_socket_plataforma(servidor->socket_servidor);
        servidor->socket_servidor = -1;
    }
    
    if (servidor->thread_aceitacao.joinable()) {
        servidor->thread_aceitacao.join();
    }
    
    servidores.erase(it);
    return true;
}

bool ServicoRede::servidor_rodando(int servidor_id) {
    std::lock_guard<std::mutex> lock(servidores_mutex);
    auto it = servidores.find(servidor_id);
    if (it == servidores.end()) return false;
    return it->second->rodando;
}

void ServicoRede::parar_todos_servidores() {
    std::lock_guard<std::mutex> lock(servidores_mutex);
    for (auto& [id, servidor] : servidores) {
        servidor->rodando = false;
        {
            std::lock_guard<std::mutex> wsLock(servidor->websockets_mutex);
            for (int fd : servidor->websockets_ativos) {
#ifdef _WIN32
                shutdown(fd, SD_BOTH);
#else
                shutdown(fd, SHUT_RDWR);
#endif
            }
        }
        if (servidor->socket_servidor >= 0) {
            interromper_socket_plataforma(servidor->socket_servidor);
            servidor->socket_servidor = -1;
        }
        if (servidor->thread_aceitacao.joinable()) {
            servidor->thread_aceitacao.join();
        }
    }
    servidores.clear();
}


namespace {
struct ClienteWebSocketInterno{int fd;std::mutex envio,recebimento;std::atomic<bool> fechado{false};explicit ClienteWebSocketInterno(int s):fd(s){}};
std::mutex clientesWsMutex;std::unordered_map<int,std::shared_ptr<ClienteWebSocketInterno>> clientesWs;std::atomic<int> proximoClienteWs{1};
std::shared_ptr<ClienteWebSocketInterno> clienteWs(int id){std::lock_guard<std::mutex> l(clientesWsMutex);auto i=clientesWs.find(id);return i==clientesWs.end()?nullptr:i->second;}
void timeoutWs(int s,int ms){
#ifdef _WIN32
int t=ms;setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&t),sizeof(t));setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<const char*>(&t),sizeof(t));
#else
timeval t{};t.tv_sec=ms/1000;t.tv_usec=(ms%1000)*1000;setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof(t));setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,&t,sizeof(t));
#endif
}
std::string headerResposta(const std::map<std::string,std::string>& h,const std::string& name){std::string n=name;std::transform(n.begin(),n.end(),n.begin(),[](unsigned char c){return char(std::tolower(c));});for(auto&x:h){std::string k=x.first;std::transform(k.begin(),k.end(),k.begin(),[](unsigned char c){return char(std::tolower(c));});if(k==n)return x.second;}return "";}
bool lerHandshakeWs(int s,std::string& out){out.clear();char c;while(out.size()<16384){int n=recv(s,&c,1,0);if(n<=0)return false;out.push_back(c);if(out.size()>=4&&out.compare(out.size()-4,4,"\r\n\r\n")==0)return true;}return false;}
}
int ServicoRede::websocket_conectar(const std::string& url){
 if(url.rfind("ws://",0)!=0)return -1;
#ifdef _WIN32
 if(!iniciar_winsock())return -1;
#endif
 int porta=80;std::string host=extrair_host_porta(url,porta);if(host.empty()||porta<1||porta>65535)return -1;
 size_t es=url.find("://"),ini=es==std::string::npos?0:es+3,slash=url.find_first_of("/?#",ini);
 std::string authority=slash==std::string::npos?url.substr(ini):url.substr(ini,slash-ini);
 std::string path=slash==std::string::npos?"/":url.substr(slash);size_t frag=path.find('#');if(frag!=std::string::npos)path.resize(frag);if(path.empty())path="/";if(path[0]=='?')path="/"+path;
 if(path.find_first_of("\r\n ")!=std::string::npos||authority.find_first_of("\r\n ")!=std::string::npos)return -1;
 int fd=-1;if(!conectar_socket(host,porta,fd))return -1;timeoutWs(fd,5000);
 std::array<unsigned char,16> nonce{};std::random_device rd;for(auto&b:nonce)b=static_cast<unsigned char>(rd());std::string key=base64Codificar(nonce.data(),nonce.size());
 std::stringstream req;req<<"GET "<<path<<" HTTP/1.1\r\nHost: "<<authority<<"\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: "<<key<<"\r\nSec-WebSocket-Version: 13\r\n\r\n";
 if(!enviar_socket_publico(fd,req.str())){fechar_socket_plataforma(fd);return -1;}
 std::string raw;if(!lerHandshakeWs(fd,raw)){fechar_socket_plataforma(fd);return -1;}size_t le=raw.find("\r\n"),he=raw.find("\r\n\r\n");
 if(le==std::string::npos||he==std::string::npos||raw.substr(0,le).find(" 101 ")==std::string::npos){fechar_socket_plataforma(fd);return -1;}
 std::map<std::string,std::string> headers;std::stringstream ss(raw.substr(le+2,he-le-2));std::string line;while(std::getline(ss,line)){if(!line.empty()&&line.back()=='\r')line.pop_back();size_t c=line.find(':');if(c!=std::string::npos)headers[apararWebSocket(line.substr(0,c))]=apararWebSocket(line.substr(c+1));}
 auto digest=sha1(key+GUID_WEBSOCKET);std::string expected=base64Codificar(digest.data(),digest.size());
 std::string upgrade=headerResposta(headers,"Upgrade");std::transform(upgrade.begin(),upgrade.end(),upgrade.begin(),[](unsigned char c){return char(std::tolower(c));});
 if(upgrade!="websocket"||!cabecalhoContemToken(headerResposta(headers,"Connection"),"upgrade")||headerResposta(headers,"Sec-WebSocket-Accept")!=expected){fechar_socket_plataforma(fd);return -1;}
 int id=proximoClienteWs++;{std::lock_guard<std::mutex> l(clientesWsMutex);clientesWs[id]=std::make_shared<ClienteWebSocketInterno>(fd);}return id;
}
bool ServicoRede::websocket_enviar(int id,const std::string& msg){if(msg.size()>LIMITE_MENSAGEM_WEBSOCKET||!utf8Valido(msg))return false;auto c=clienteWs(id);if(!c||c->fechado)return false;std::lock_guard<std::mutex> l(c->envio);if(c->fechado)return false;return enviarQuadroWebSocket(c->fd,1,msg,true);}
std::string ServicoRede::websocket_receber(int id){auto c=clienteWs(id);if(!c||c->fechado)return "";std::lock_guard<std::mutex> r(c->recebimento);bool frag=false;std::string acc;while(!c->fechado){QuadroWebSocket q;if(!lerQuadroWebSocket(c->fd,false,q))return "";if(q.opcode==8){std::lock_guard<std::mutex> l(c->envio);if(!c->fechado)enviarQuadroWebSocket(c->fd,8,q.payload,true);c->fechado=true;return "";}if(q.opcode==9){std::lock_guard<std::mutex> l(c->envio);if(!c->fechado)enviarQuadroWebSocket(c->fd,10,q.payload,true);continue;}if(q.opcode==10)continue;if(q.opcode==2||(q.opcode==0&&!frag)||(q.opcode!=0&&q.opcode!=1))return "";if(q.opcode==1){if(frag)return "";if(q.final)return utf8Valido(q.payload)?q.payload:"";frag=true;acc=std::move(q.payload);}else{if(!frag||acc.size()+q.payload.size()>LIMITE_MENSAGEM_WEBSOCKET)return "";acc+=q.payload;if(q.final)return utf8Valido(acc)?acc:"";}}return "";}
bool ServicoRede::websocket_ping(int id,const std::string& data){if(data.size()>125)return false;auto c=clienteWs(id);if(!c||c->fechado)return false;std::lock_guard<std::mutex> l(c->envio);if(c->fechado)return false;return enviarQuadroWebSocket(c->fd,9,data,true);}
bool ServicoRede::websocket_fechar(int id){std::shared_ptr<ClienteWebSocketInterno> c;{std::lock_guard<std::mutex> l(clientesWsMutex);auto i=clientesWs.find(id);if(i==clientesWs.end())return false;c=i->second;clientesWs.erase(i);}{std::lock_guard<std::mutex> l(c->envio);if(!c->fechado)enviarQuadroWebSocket(c->fd,8,respostaFechamentoWebSocket(1000),true);c->fechado=true;}interromper_socket_plataforma(c->fd);return true;}
