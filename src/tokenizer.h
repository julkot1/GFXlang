#pragma once

#include <string>
#include <vector>

enum class TokenKind {
    // Special
    Eof,
    Unknown,

    // Identifiers & literals
    Ident,
    IntLit,
    FloatLit,
    StringLit,

    // Keywords (MVP)
    KwStruct,
    KwPipeline,
    KwInput,
    KwFn,
    KwReturn,
    KwLet,
    KwDraw,

    // Delimiters
    LBrace,    // {
    RBrace,    // }
    LParen,    // (
    RParen,    // )
    LBracket,  // [
    RBracket,  // ]
    LAngle,    // <
    RAngle,    // >
    Colon,     // :
    Comma,     // ,
    Semicolon, // ;
    Dot,       // .

    // Operators
    Eq,         // =
    Minus,      // -
    Arrow,      // ->
    ColonColon, // ::
};

struct Token {
    TokenKind kind;
    std::string text;
    int line;
    int col;
};

const char* token_kind_name(TokenKind kind);
std::vector<Token> tokenize(const std::string& src);
