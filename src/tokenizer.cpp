#include "tokenizer.h"
#include "types.h"

#include <cctype>
#include <unordered_map>

static const std::unordered_map<std::string, TokenKind> kKeywords = {
    {KW_STRUCT, TokenKind::KwStruct},
    {KW_PIPELINE, TokenKind::KwPipeline},
    {KW_INPUT, TokenKind::KwInput},
    {KW_OUTPUT, TokenKind::KwOutput},
    {KW_INOUT, TokenKind::KwInout},
    {KW_VERTEX, TokenKind::KwVertex},
    {KW_FRAGMENT, TokenKind::KwFragment},
    {KW_FN, TokenKind::KwFn},
    {KW_RETURN, TokenKind::KwReturn},
    {KW_LET, TokenKind::KwLet},
    {KW_DRAW, TokenKind::KwDraw},
    {KW_IF, TokenKind::KwIf},
    {KW_ELSE, TokenKind::KwElse},
    {KW_AND, TokenKind::And},
    {KW_OR, TokenKind::Or},
    {KW_FOR, TokenKind::kwFor},
    {KW_EXTERN, TokenKind::kwExtern},
    {KW_IMPORT, TokenKind::kwImport},
    {KW_CAST, TokenKind::KwCast},
    {KW_BITCAST, TokenKind::KwBitcast},
    {KW_LEN, TokenKind::KwLen},
    {KW_NULL, TokenKind::KwNull},
    {KW_ENUM, TokenKind::KwEnum},
    {KW_CONSTS, TokenKind::KwConsts},
    {KW_TAGGEDUNION, TokenKind::KwTaggedunion},
    {KW_SWITCH, TokenKind::KwSwitch},

};

struct Lexer {
    const std::string& src;
    size_t pos = 0;
    int line = 1;
    int col = 1;
};

const char* token_kind_name(TokenKind kind) {
    switch (kind) {
        case TokenKind::Eof:        return "Eof";
        case TokenKind::Unknown:    return "Unknown";
        case TokenKind::Ident:      return "Ident";
        case TokenKind::IntLit:     return "IntLit";
        case TokenKind::ByteLit:    return "ByteLit";
        case TokenKind::FloatLit:   return "FloatLit";
        case TokenKind::StringLit:  return "StringLit";
        case TokenKind::KwStruct:   return "KwStruct";
        case TokenKind::KwPipeline: return "KwPipeline";
        case TokenKind::KwInput:    return "KwInput";
        case TokenKind::KwOutput:   return "KwOutput";
        case TokenKind::KwInout:    return "KwInout";
        case TokenKind::KwVertex:   return "KwVertex";
        case TokenKind::KwFragment: return "KwFragment";
        case TokenKind::KwFn:       return "KwFn";
        case TokenKind::KwReturn:   return "KwReturn";
        case TokenKind::KwLet:      return "KwLet";
        case TokenKind::KwDraw:     return "KwDraw"; 
        case TokenKind::KwIf:       return "KwIf";
        case TokenKind::KwElse:     return "KwElse";
        case TokenKind::LBrace:     return "LBrace";
        case TokenKind::RBrace:     return "RBrace";
        case TokenKind::LParen:     return "LParen";
        case TokenKind::RParen:     return "RParen";
        case TokenKind::LBracket:   return "LBracket";
        case TokenKind::RBracket:   return "RBracket";
        case TokenKind::Colon:      return "Colon";
        case TokenKind::Comma:      return "Comma";
        case TokenKind::Semicolon:  return "Semicolon";
        case TokenKind::Dot:        return "Dot";
        case TokenKind::DotDot:     return "DotDot";
        case TokenKind::Eq:         return "Eq";
        case TokenKind::Minus:      return "Minus";
        case TokenKind::Arrow:      return "Arrow";
        case TokenKind::ColonColon: return "ColonColon";
        case TokenKind::Add:        return "Add";
        case TokenKind::Mul:        return "Mul";
        case TokenKind::Div:        return "Div";
        case TokenKind::Mod:        return "Mod";
        case TokenKind::Gt:         return "Gt";
        case TokenKind::Lt:         return "Lt";
        case TokenKind::EqEq:       return "EqEq";
        case TokenKind::NotEq:      return "NotEq";
        case TokenKind::GtEq:       return "GtEq";
        case TokenKind::LtEq:       return "LtEq";
        case TokenKind::Not:        return "Not";
        case TokenKind::And:        return "And";
        case TokenKind::Or:         return "Or";
        case TokenKind::kwFor:      return "kwFor";
        case TokenKind::kwExtern:   return "kwExtern";
        case TokenKind::kwImport:   return "kwImport";
        case TokenKind::KwCast:     return "KwCast";
        case TokenKind::KwBitcast:  return "KwBitcast";
        case TokenKind::KwLen:      return "KwLen";
        case TokenKind::KwNull:     return "KwNull";
        case TokenKind::KwEnum:     return "KwEnum";
        case TokenKind::KwConsts:   return "KwConsts";
        case TokenKind::KwTaggedunion:return "KwTaggedUnion";
        case TokenKind::KwSwitch:   return "KwSwitch";
    }
    return "Unknown";
}

static bool is_ident_start(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '@';
}

static bool is_ident_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

static bool is_digit(char c) {
    return std::isdigit(static_cast<unsigned char>(c)) != 0;
}

static bool at_end(const Lexer& lex) {
    return lex.pos >= lex.src.size();
}

static char peek(const Lexer& lex) {
    return at_end(lex) ? '\0' : lex.src[lex.pos];
}

static char peek_next(const Lexer& lex) {
    return (lex.pos + 1 < lex.src.size()) ? lex.src[lex.pos + 1] : '\0';
}

static char advance(Lexer& lex) {
    char c = lex.src[lex.pos++];
    if (c == '\n') {
        lex.line++;
        lex.col = 1;
    } else {
        lex.col++;
    }
    return c;
}

static void skip_ignored(Lexer& lex) {
    while (!at_end(lex)) {
        char c = peek(lex);
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            advance(lex);
        } else if (c == '/' && peek_next(lex) == '/') {
            while (!at_end(lex) && peek(lex) != '\n') advance(lex);
        } else {
            break;
        }
    }
}

static Token read_ident(Lexer& lex, int start_line, int start_col) {
    size_t start = lex.pos;
    advance(lex);
    while (!at_end(lex) && is_ident_char(peek(lex))) advance(lex);
    std::string word = lex.src.substr(start, lex.pos - start);
    auto it = kKeywords.find(word);
    TokenKind kind = (it != kKeywords.end()) ? it->second : TokenKind::Ident;
    return {kind, word, start_line, start_col};
}

static Token read_number(Lexer& lex, int start_line, int start_col) {
    size_t start = lex.pos;
    bool is_float = false;
    while (!at_end(lex) && is_digit(peek(lex))) advance(lex);
    if (peek(lex) == '.' && is_digit(peek_next(lex))) {
        is_float = true;
        advance(lex);
        while (!at_end(lex) && is_digit(peek(lex))) advance(lex);
    }
    TokenKind kind = is_float ? TokenKind::FloatLit : TokenKind::IntLit;
    return {kind, lex.src.substr(start, lex.pos - start), start_line, start_col};
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static bool decode_escape(Lexer& lex, char& out) {
    if (at_end(lex)) return false;
    char esc = advance(lex);
    switch (esc) {
        case 'n':  out = '\n'; return true;
        case 't':  out = '\t'; return true;
        case 'r':  out = '\r'; return true;
        case '0':  out = '\0'; return true;
        case '\\': out = '\\'; return true;
        case '"':  out = '"';  return true;
        case '\'': out = '\''; return true;
        case 'x': {
            int hi = hex_val(peek(lex));
            if (hi < 0) return false;
            advance(lex);
            int lo = hex_val(peek(lex));
            if (lo < 0) return false;
            advance(lex);
            out = static_cast<char>((hi << 4) | lo);
            return true;
        }
        default:
            return false;
    }
}

static Token read_string(Lexer& lex, int start_line, int start_col) {
    advance(lex); // opening '"'
    std::string val;
    bool ok = true;
    while (!at_end(lex) && peek(lex) != '"' && peek(lex) != '\n') {
        if (peek(lex) == '\\') {
            advance(lex);
            char decoded = '\0';
            if (decode_escape(lex, decoded)) {
                val.push_back(decoded);
            } else {
                ok = false;
            }
        } else {
            val.push_back(advance(lex));
        }
    }
    if (peek(lex) == '"') {
        advance(lex);
        return {ok ? TokenKind::StringLit : TokenKind::Unknown, val, start_line, start_col};
    }
    return {TokenKind::Unknown, val, start_line, start_col};
}

static Token read_char(Lexer& lex, int start_line, int start_col) {
    advance(lex); // opening '\''
    if (at_end(lex) || peek(lex) == '\'' || peek(lex) == '\n') {
        if (peek(lex) == '\'') advance(lex);
        return {TokenKind::Unknown, "", start_line, start_col};
    }
    char ch = '\0';
    bool ok = true;
    if (peek(lex) == '\\') {
        advance(lex);
        ok = decode_escape(lex, ch);
    } else {
        ch = advance(lex);
    }
    if (!ok || peek(lex) != '\'') {
        while (!at_end(lex) && peek(lex) != '\'' && peek(lex) != '\n') advance(lex);
        if (peek(lex) == '\'') advance(lex);
        return {TokenKind::Unknown, "", start_line, start_col};
    }
    advance(lex); // closing '\''
    unsigned byte_val = static_cast<unsigned>(static_cast<unsigned char>(ch));
    return {TokenKind::ByteLit, std::to_string(byte_val), start_line, start_col};
}


static Token read_symbol(Lexer& lex, int start_line, int start_col) {
    char c = advance(lex);
    switch (c) {
        case '{': return {TokenKind::LBrace,    "{", start_line, start_col};
        case '}': return {TokenKind::RBrace,    "}", start_line, start_col};
        case '(': return {TokenKind::LParen,    "(", start_line, start_col};
        case ')': return {TokenKind::RParen,    ")", start_line, start_col};
        case '[': return {TokenKind::LBracket,  "[", start_line, start_col};
        case ']': return {TokenKind::RBracket,  "]", start_line, start_col};
        case ',': return {TokenKind::Comma,     ",", start_line, start_col};
        case ';': return {TokenKind::Semicolon, ";", start_line, start_col};
        case '.':
            if (peek(lex) == '.') { advance(lex); return {TokenKind::DotDot, "..", start_line, start_col}; }
            return {TokenKind::Dot, ".", start_line, start_col};
        case '+': return {TokenKind::Add,       "+", start_line, start_col};
        case '*': return {TokenKind::Mul,       "*", start_line, start_col};
        case '/': return {TokenKind::Div,       "/", start_line, start_col};
        case '%': return {TokenKind::Mod,       "%", start_line, start_col};
        case '-':
            if (peek(lex) == '>') { advance(lex); return {TokenKind::Arrow, "->", start_line, start_col}; }
            return {TokenKind::Minus, "-", start_line, start_col};
        case ':':
            if (peek(lex) == ':') { advance(lex); return {TokenKind::ColonColon, "::", start_line, start_col}; }
            return {TokenKind::Colon, ":", start_line, start_col};
        case '=':
            if (peek(lex) == '=') { advance(lex); return {TokenKind::EqEq, "==", start_line, start_col}; }
            return {TokenKind::Eq, "=", start_line, start_col};
        case '!':
            if (peek(lex) == '=') { advance(lex); return {TokenKind::NotEq, "!=", start_line, start_col}; }
            return {TokenKind::Not, "!", start_line, start_col};
        case '>':
            if (peek(lex) == '=') { advance(lex); return {TokenKind::GtEq, ">=", start_line, start_col}; }
            return {TokenKind::Gt, ">", start_line, start_col};
        case '<':
            if (peek(lex) == '=') { advance(lex); return {TokenKind::LtEq, "<=", start_line, start_col}; }
            return {TokenKind::Lt, "<", start_line, start_col};
        default:
            return {TokenKind::Unknown, std::string(1, c), start_line, start_col};
    }
}

static Token next_token(Lexer& lex) {
    skip_ignored(lex);
    int start_line = lex.line;
    int start_col = lex.col;
    if (at_end(lex)) return {TokenKind::Eof, "", start_line, start_col};

    char c = peek(lex);
    if (is_ident_start(c)) return read_ident(lex, start_line, start_col);
    if (is_digit(c))       return read_number(lex, start_line, start_col);
    if (c == '"')          return read_string(lex, start_line, start_col);
    if (c == '\'')         return read_char(lex, start_line, start_col);
    return read_symbol(lex, start_line, start_col);
}

std::vector<Token> tokenize(const std::string& src) {
    Lexer lex{src};
    std::vector<Token> tokens;
    while (true) {
        Token tok = next_token(lex);
        tokens.push_back(tok);
        if (tok.kind == TokenKind::Eof) break;
    }
    return tokens;
}
