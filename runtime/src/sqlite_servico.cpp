// Serviço SQLite nativo da linguagem BR.
// Usa a biblioteca oficial SQLite3 (sqlite3.h / libsqlite3), não um formato próprio.
#include <sqlite3.h>
#include <cstdint>
#include <iomanip>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <algorithm>
#include <cctype>

struct ParametroSQLite {
    enum Tipo { NULO, INTEIRO, DECIMAL, BOOLEANO, TEXTO, BLOB } tipo = NULO;
    int64_t inteiro = 0;
    double decimal = 0.0;
    bool booleano = false;
    std::string texto;
};
struct CelulaSQLite { int tipo = SQLITE_NULL; std::string valor; };
struct ResultadoSQLite {
    std::vector<std::string> colunas;
    std::vector<std::vector<CelulaSQLite>> linhas;
    std::string erro;
    bool sucesso = false;
    int linhas_afetadas = 0;
    int64_t ultimo_id = 0;

    std::string paraTexto() const {
        if (!sucesso) return "[SQLite] Erro: " + erro;
        std::ostringstream ss;
        if (!colunas.empty()) {
            ss << "[SQLite] Colunas: ";
            for (size_t i=0;i<colunas.size();++i) { if(i) ss << ", "; ss << colunas[i]; }
            ss << "\n";
        }
        for (const auto& linha : linhas) {
            ss << "[SQLite] ";
            for (size_t i=0;i<linha.size();++i) {
                if(i) ss << " | ";
                if(linha[i].tipo==SQLITE_NULL) ss << "NULL";
                else if(linha[i].tipo==SQLITE_BLOB) ss << "0x" << linha[i].valor;
                else ss << linha[i].valor;
            }
            ss << "\n";
        }
        if(linhas_afetadas>0) ss << "[SQLite] Linhas afetadas: " << linhas_afetadas << "\n";
        if(ultimo_id>0) ss << "[SQLite] Último ID: " << ultimo_id << "\n";
        if(colunas.empty() && linhas.empty() && linhas_afetadas==0)
            ss << "[SQLite] Comando executado com sucesso\n";
        return ss.str();
    }
    static std::string escaparJSON(const std::string& valor) {
        std::ostringstream ss;
        for(unsigned char c:valor) {
            switch(c) {
                case '"': ss << "\\\""; break;
                case '\\': ss << "\\\\"; break;
                case '\b': ss << "\\b"; break;
                case '\f': ss << "\\f"; break;
                case '\n': ss << "\\n"; break;
                case '\r': ss << "\\r"; break;
                case '\t': ss << "\\t"; break;
                default:
                    if(c<0x20) ss << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                                  << static_cast<unsigned int>(c) << std::dec;
                    else ss << static_cast<char>(c);
            }
        }
        return ss.str();
    }
    std::string paraJSON() const {
        if(!sucesso) return "{\"sucesso\":false,\"erro\":\""+escaparJSON(erro)+"\"}";
        std::ostringstream ss;
        ss << "{\"sucesso\":true,\"linhas_afetadas\":" << linhas_afetadas
           << ",\"ultimo_id\":" << ultimo_id << ",\"colunas\":[";
        for(size_t i=0;i<colunas.size();++i) { if(i) ss << ","; ss << "\"" << escaparJSON(colunas[i]) << "\""; }
        ss << "],\"linhas\":[";
        for(size_t i=0;i<linhas.size();++i) {
            if(i) ss << ",";
            ss << "[";
            for(size_t j=0;j<linhas[i].size();++j) {
                if(j) ss << ",";
                const auto& celula=linhas[i][j];
                if(celula.tipo==SQLITE_NULL) ss << "null";
                else if(celula.tipo==SQLITE_INTEGER || celula.tipo==SQLITE_FLOAT) ss << celula.valor;
                else ss << "\"" << escaparJSON(celula.valor) << "\"";
            }
            ss << "]";
        }
        ss << "]}";
        return ss.str();
    }
};

struct ConexaoSQLite {
    sqlite3* handle=nullptr;
    std::mutex mutex;
    explicit ConexaoSQLite(sqlite3* db):handle(db){}
    ~ConexaoSQLite(){ if(handle) sqlite3_close_v2(handle); }
};
static std::mutex mutexConexoesSQLite;
static std::map<std::string,std::shared_ptr<ConexaoSQLite>> conexoesSQLite;

static std::shared_ptr<ConexaoSQLite> obterConexaoSQLite(const std::string& caminho) {
    const std::string chave=caminho.empty()?":memory:":caminho;
    std::lock_guard<std::mutex> guarda(mutexConexoesSQLite);
    auto existente=conexoesSQLite.find(chave);
    if(existente!=conexoesSQLite.end()) return existente->second;
    sqlite3* db=nullptr;
    const int codigo=sqlite3_open_v2(chave.c_str(),&db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_FULLMUTEX,nullptr);
    if(codigo!=SQLITE_OK) {
        const std::string mensagem=db?sqlite3_errmsg(db):sqlite3_errstr(codigo);
        if(db) sqlite3_close_v2(db);
        throw std::runtime_error(mensagem);
    }
    sqlite3_extended_result_codes(db,1);
    sqlite3_busy_timeout(db,5000);
    char* erro=nullptr;
    const int pragma=sqlite3_exec(db,"PRAGMA foreign_keys = ON;",nullptr,nullptr,&erro);
    if(pragma!=SQLITE_OK) {
        std::string mensagem=erro?erro:sqlite3_errmsg(db);
        sqlite3_free(erro); sqlite3_close_v2(db);
        throw std::runtime_error(mensagem);
    }
    auto conexao=std::make_shared<ConexaoSQLite>(db);
    conexoesSQLite.emplace(chave,conexao);
    return conexao;
}
static std::string trimSQLite(const std::string& valor) {
    const size_t inicio=valor.find_first_not_of(" \t\r\n");
    if(inicio==std::string::npos) return {};
    const size_t fim=valor.find_last_not_of(" \t\r\n");
    return valor.substr(inicio,fim-inicio+1);
}
static bool comecaSQLite(const std::string& texto,const std::string& prefixo) {
    if(texto.size()<prefixo.size()) return false;
    for(size_t i=0;i<prefixo.size();++i)
        if(std::tolower(static_cast<unsigned char>(texto[i]))!=std::tolower(static_cast<unsigned char>(prefixo[i]))) return false;
    return texto.size()==prefixo.size() || std::isspace(static_cast<unsigned char>(texto[prefixo.size()]));
}

// Mantém comandos de conveniência em português e não altera SQL nativo.
// Texto entre aspas e identificadores citados não são traduzidos.
static std::string traduzirQuery(const std::string& entrada) {
    const std::string q=trimSQLite(entrada);
    if(q.empty()) return q;
    static const char* nativos[]={"select","with","insert","replace","update","delete","create","drop","alter",
        "pragma","begin","commit","rollback","savepoint","release","explain","vacuum","attach","detach","analyze"};
    for(const char* palavra:nativos) if(comecaSQLite(q,palavra)) return q;

    static const std::map<std::string,std::string> comandos={
        {"crie","CREATE"},{"criar","CREATE"},{"insira","INSERT"},{"inserir","INSERT"},
        {"atualize","UPDATE"},{"atualizar","UPDATE"},{"remova","DELETE"},{"remover","DELETE"},
        {"selecione","SELECT"},{"selecionar","SELECT"},{"solte","DROP"},{"soltar","DROP"}
    };
    static const std::map<std::string,std::string> palavras={
        {"tabela","TABLE"},{"em","INTO"},{"de","FROM"},{"onde","WHERE"},{"e","AND"},{"ou","OR"},{"nao","NOT"},
        {"defina","SET"},{"definir","SET"},{"valores","VALUES"},{"por","BY"},{"ascendente","ASC"},{"descendente","DESC"},
        {"distinto","DISTINCT"},{"inteiro","INTEGER"},{"int","INTEGER"},{"numero","REAL"},{"decimal","REAL"},
        {"real","REAL"},{"texto","TEXT"},{"string","TEXT"},{"booleano","BOOLEAN"},{"bool","BOOLEAN"},
        {"data","DATE"},{"hora","TIME"},{"data_hora","DATETIME"},{"blob","BLOB"},{"nulo","NULL"}
    };
    std::ostringstream saida;
    size_t i=0; bool primeiro=true;
    while(i<q.size()) {
        const char c=q[i];
        if(c=='\'' || c=='"' || c==96 || c=='[') {
            const char fecha=c=='['?']':c;
            saida << c; ++i;
            while(i<q.size()) {
                const char atual=q[i++]; saida << atual;
                if(atual==fecha) {
                    if(i<q.size() && q[i]==fecha && c!='[') { saida << q[i++]; continue; }
                    break;
                }
                if(atual=='\\' && i<q.size()) saida << q[i++];
            }
            primeiro=false; continue;
        }
        const unsigned char uc=static_cast<unsigned char>(c);
        if(std::isalnum(uc) || c=='_') {
            const size_t inicio=i;
            while(i<q.size()) {
                const unsigned char atual=static_cast<unsigned char>(q[i]);
                if(!(std::isalnum(atual)||q[i]=='_')) break;
                ++i;
            }
            std::string token=q.substr(inicio,i-inicio), minusculo=token;
            std::transform(minusculo.begin(),minusculo.end(),minusculo.begin(),
                [](unsigned char x){return static_cast<char>(std::tolower(x));});
            if(primeiro) {
                auto comando=comandos.find(minusculo);
                if(comando!=comandos.end()) saida << comando->second;
                else { auto palavra=palavras.find(minusculo); saida << (palavra==palavras.end()?token:palavra->second); }
                primeiro=false;
            } else {
                auto palavra=palavras.find(minusculo);
                saida << (palavra==palavras.end()?token:palavra->second);
            }
            continue;
        }
        saida << c;
        if(!std::isspace(uc)) primeiro=false;
        ++i;
    }
    std::string traduzida=saida.str();
    if(comecaSQLite(traduzida,"CREATE") && traduzida.find("TABLE")==std::string::npos) traduzida.insert(7,"TABLE ");
    if(comecaSQLite(traduzida,"INSERT") && traduzida.find("INTO")==std::string::npos) traduzida.insert(7,"INTO ");
    if(comecaSQLite(traduzida,"DELETE") && traduzida.find("FROM")==std::string::npos) traduzida.insert(7,"FROM ");
    if(comecaSQLite(traduzida,"DROP") && traduzida.find("TABLE")==std::string::npos) traduzida.insert(5,"TABLE ");
    return traduzida;
}

static std::string valorCelulaSQLite(sqlite3_stmt* stmt,int coluna,int& tipo) {
    tipo=sqlite3_column_type(stmt,coluna);
    if(tipo==SQLITE_NULL) return {};
    if(tipo==SQLITE_BLOB) {
        const auto* bytes=static_cast<const unsigned char*>(sqlite3_column_blob(stmt,coluna));
        const int tamanho=sqlite3_column_bytes(stmt,coluna);
        static const char hex[]="0123456789ABCDEF";
        std::string saida; saida.reserve(static_cast<size_t>(std::max(0,tamanho))*2);
        for(int i=0;i<tamanho;++i) { saida.push_back(hex[bytes[i]>>4]); saida.push_back(hex[bytes[i]&0x0F]); }
        return saida;
    }
    const unsigned char* texto=sqlite3_column_text(stmt,coluna);
    const int tamanho=sqlite3_column_bytes(stmt,coluna);
    if(!texto||tamanho<=0) return {};
    return std::string(reinterpret_cast<const char*>(texto),static_cast<size_t>(tamanho));
}
static int vincularParametroSQLite(sqlite3_stmt* stmt,int indice,const ParametroSQLite& p) {
    switch(p.tipo) {
        case ParametroSQLite::NULO: return sqlite3_bind_null(stmt,indice);
        case ParametroSQLite::INTEIRO: return sqlite3_bind_int64(stmt,indice,p.inteiro);
        case ParametroSQLite::DECIMAL: return sqlite3_bind_double(stmt,indice,p.decimal);
        case ParametroSQLite::BOOLEANO: return sqlite3_bind_int(stmt,indice,p.booleano?1:0);
        case ParametroSQLite::BLOB: return sqlite3_bind_blob(stmt,indice,p.texto.data(),static_cast<int>(p.texto.size()),SQLITE_TRANSIENT);
        case ParametroSQLite::TEXTO: default:
            return sqlite3_bind_text(stmt,indice,p.texto.data(),static_cast<int>(p.texto.size()),SQLITE_TRANSIENT);
    }
}
static ResultadoSQLite executarSQLiteInterno(const std::string& consulta,const std::string& caminho_banco,
    const std::vector<ParametroSQLite>& parametros={}) {
    ResultadoSQLite resultado;
    try {
        const std::string sql=traduzirQuery(consulta);
        auto conexao=obterConexaoSQLite(caminho_banco);
        std::lock_guard<std::mutex> guarda(conexao->mutex);
        const char* cursor=sql.c_str(); const char* fim=cursor+sql.size();
        size_t indiceParametro=0; bool executou=false;
        while(cursor<fim) {
            sqlite3_stmt* stmt=nullptr; const char* proximo=nullptr;
            const int preparado=sqlite3_prepare_v2(conexao->handle,cursor,static_cast<int>(fim-cursor),&stmt,&proximo);
            if(preparado!=SQLITE_OK) {
                resultado.erro=sqlite3_errmsg(conexao->handle);
                if(stmt) sqlite3_finalize(stmt);
                return resultado;
            }
            if(!proximo || proximo<=cursor) { if(stmt) sqlite3_finalize(stmt); break; }
            cursor=proximo;
            if(!stmt) continue;
            executou=true;
            const int total=sqlite3_bind_parameter_count(stmt);
            if(indiceParametro+static_cast<size_t>(total)>parametros.size()) {
                resultado.erro="Quantidade insuficiente de parâmetros vinculados";
                sqlite3_finalize(stmt); return resultado;
            }
            for(int i=0;i<total;++i) {
                if(vincularParametroSQLite(stmt,i+1,parametros[indiceParametro+static_cast<size_t>(i)])!=SQLITE_OK) {
                    resultado.erro=sqlite3_errmsg(conexao->handle); sqlite3_finalize(stmt); return resultado;
                }
            }
            indiceParametro+=static_cast<size_t>(total);
            const int nColunas=sqlite3_column_count(stmt);
            std::vector<std::string> colunasAtuais;
            for(int i=0;i<nColunas;++i) {
                const char* nome=sqlite3_column_name(stmt,i);
                colunasAtuais.emplace_back(nome?nome:"");
            }
            if(nColunas>0) {
                if(resultado.colunas!=colunasAtuais) resultado.linhas.clear();
                resultado.colunas=std::move(colunasAtuais);
            }
            int passo=SQLITE_OK;
            while((passo=sqlite3_step(stmt))==SQLITE_ROW) {
                std::vector<CelulaSQLite> linha; linha.reserve(static_cast<size_t>(nColunas));
                for(int i=0;i<nColunas;++i) {
                    CelulaSQLite celula; celula.valor=valorCelulaSQLite(stmt,i,celula.tipo);
                    linha.push_back(std::move(celula));
                }
                resultado.linhas.push_back(std::move(linha));
            }
            if(passo!=SQLITE_DONE) {
                resultado.erro=sqlite3_errmsg(conexao->handle); sqlite3_finalize(stmt); return resultado;
            }
            if(!sqlite3_stmt_readonly(stmt)) resultado.linhas_afetadas+=sqlite3_changes(conexao->handle);
            resultado.ultimo_id=sqlite3_last_insert_rowid(conexao->handle);
            sqlite3_finalize(stmt);
        }
        if(!executou) { resultado.erro="Nenhuma instrução SQL foi informada"; return resultado; }
        if(indiceParametro!=parametros.size()) {
            resultado.erro="Foram fornecidos parâmetros não utilizados pela consulta"; return resultado;
        }
        resultado.sucesso=true; return resultado;
    } catch(const std::exception& erro) { resultado.erro=erro.what(); return resultado; }
}
static std::string executarSQLite(const std::string& consulta,const std::string& caminho_banco=":memory:",
    const std::vector<ParametroSQLite>& parametros={}) {
    return executarSQLiteInterno(consulta,caminho_banco,parametros).paraTexto();
}
static std::string executarSQLiteJSON(const std::string& consulta,const std::string& caminho_banco=":memory:",
    const std::vector<ParametroSQLite>& parametros={}) {
    return executarSQLiteInterno(consulta,caminho_banco,parametros).paraJSON();
}
static std::string versaoSQLite(){ return sqlite3_libversion(); }
static std::string integridadeSQLite(const std::string& caminho_banco=":memory:"){
    return executarSQLite("PRAGMA integrity_check;",caminho_banco);
}
static std::string citarIdentificadorSQLite(const std::string& identificador) {
    if(identificador.empty()) throw std::runtime_error("Identificador SQL vazio");
    std::string citado="\"";
    for(char c:identificador) { if(c=='"') citado+="\"\""; else citado+=c; }
    return citado+"\"";
}
static std::string checksumMigracaoSQLite(const std::string& sql) {
    uint64_t hash=14695981039346656037ull;
    for(unsigned char c:sql) { hash^=c; hash*=1099511628211ull; }
    std::ostringstream ss; ss << std::hex << std::setfill('0') << std::setw(16) << hash;
    return ss.str();
}
static std::string aplicarMigracaoSQLite(int64_t versao,const std::string& sql,const std::string& caminho_banco=":memory:") {
    if(versao<=0) return "[SQLite] Erro: a versão da migração deve ser positiva";
    if(trimSQLite(sql).empty()) return "[SQLite] Erro: script de migração vazio";
    try {
        auto conexao=obterConexaoSQLite(caminho_banco);
        std::lock_guard<std::mutex> guarda(conexao->mutex);
        sqlite3* db=conexao->handle; char* erro=nullptr;
        const char* criar="CREATE TABLE IF NOT EXISTS \"__br_migrations\" (\"version\" INTEGER PRIMARY KEY,"
            "\"checksum\" TEXT NOT NULL,\"applied_at\" TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP)";
        int codigo=sqlite3_exec(db,criar,nullptr,nullptr,&erro);
        if(codigo!=SQLITE_OK) {
            std::string mensagem=erro?erro:sqlite3_errmsg(db); sqlite3_free(erro);
            return "[SQLite] Erro: "+mensagem;
        }
        sqlite3_stmt* consulta=nullptr;
        codigo=sqlite3_prepare_v2(db,"SELECT \"checksum\" FROM \"__br_migrations\" WHERE \"version\"=?1",-1,&consulta,nullptr);
        if(codigo!=SQLITE_OK) return "[SQLite] Erro: "+std::string(sqlite3_errmsg(db));
        sqlite3_bind_int64(consulta,1,versao); codigo=sqlite3_step(consulta);
        if(codigo==SQLITE_ROW) {
            const unsigned char* checksum=sqlite3_column_text(consulta,0);
            const std::string existente=checksum?reinterpret_cast<const char*>(checksum):"";
            sqlite3_finalize(consulta);
            if(existente!=checksumMigracaoSQLite(sql))
                return "[SQLite] Erro: a migração aplicada foi alterada; crie uma nova versão";
            return "[SQLite] Migração "+std::to_string(versao)+" já aplicada";
        }
        sqlite3_finalize(consulta);
        if(codigo!=SQLITE_DONE) return "[SQLite] Erro: "+std::string(sqlite3_errmsg(db));
        codigo=sqlite3_exec(db,"BEGIN IMMEDIATE;",nullptr,nullptr,&erro);
        if(codigo!=SQLITE_OK) {
            std::string mensagem=erro?erro:sqlite3_errmsg(db); sqlite3_free(erro);
            return "[SQLite] Erro: "+mensagem;
        }
        codigo=sqlite3_exec(db,sql.c_str(),nullptr,nullptr,&erro);
        if(codigo!=SQLITE_OK) {
            std::string mensagem=erro?erro:sqlite3_errmsg(db); sqlite3_free(erro);
            sqlite3_exec(db,"ROLLBACK;",nullptr,nullptr,nullptr);
            return "[SQLite] Erro na migração: "+mensagem;
        }
        sqlite3_stmt* inserir=nullptr;
        codigo=sqlite3_prepare_v2(db,"INSERT INTO \"__br_migrations\" (\"version\",\"checksum\") VALUES (?1,?2)",-1,&inserir,nullptr);
        if(codigo==SQLITE_OK) {
            const std::string checksum=checksumMigracaoSQLite(sql);
            sqlite3_bind_int64(inserir,1,versao);
            sqlite3_bind_text(inserir,2,checksum.c_str(),-1,SQLITE_TRANSIENT);
            codigo=sqlite3_step(inserir);
        }
        if(inserir) sqlite3_finalize(inserir);
        if(codigo!=SQLITE_DONE) {
            const std::string mensagem=sqlite3_errmsg(db);
            sqlite3_exec(db,"ROLLBACK;",nullptr,nullptr,nullptr);
            return "[SQLite] Erro ao registrar migração: "+mensagem;
        }
        codigo=sqlite3_exec(db,"COMMIT;",nullptr,nullptr,&erro);
        if(codigo!=SQLITE_OK) {
            std::string mensagem=erro?erro:sqlite3_errmsg(db); sqlite3_free(erro);
            sqlite3_exec(db,"ROLLBACK;",nullptr,nullptr,nullptr);
            return "[SQLite] Erro ao confirmar migração: "+mensagem;
        }
        return "[SQLite] Migração "+std::to_string(versao)+" aplicada";
    } catch(const std::exception& erro) { return "[SQLite] Erro: "+std::string(erro.what()); }
}
static void fecharBanco(const std::string& caminho_banco) {
    const std::string chave=caminho_banco.empty()?":memory:":caminho_banco;
    std::lock_guard<std::mutex> guarda(mutexConexoesSQLite);
    conexoesSQLite.erase(chave);
}
static void fecharTodosBancos() {
    std::lock_guard<std::mutex> guarda(mutexConexoesSQLite);
    conexoesSQLite.clear();
}
