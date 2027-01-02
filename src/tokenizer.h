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
    ByteLit,
    FloatLit,
    StringLit,

    // Keywords 
    KwStruct,
    KwPipeline,
    KwInput,
    KwOutput,
    KwInout,
    KwVertex,
    KwFragment,
    KwFn,
    KwReturn,
    KwLet,
    KwDraw,
    KwIf,
    KwElse,
    kwFor, 
    kwExtern,
    kwImport,
    KwCast,
    KwBitcast,
    KwLen,
    KwNull,
    KwEnum,
    KwConsts,
    KwTaggedunion,
    KwSwitch,

    // Delimiters
    LBrace,    // {
    RBrace,    // }
    LParen,    // (
    RParen,    // )
    LBracket,  // [
    RBracket,  // ]
    Colon,     // :
    Comma,     // ,
    Semicolon, // ;
    Dot,       // .
    DotDot,    // ..

    // Operators
    Eq,         // =
    Minus,      // -
    Arrow,      // ->
    ColonColon, // ::
    Add, // +
    Mul, // *
    Div, // /
    Mod, // %
    Gt,  // >
    Lt,  // <
    EqEq, // ==
    NotEq, // !=
    GtEq, // >=
    LtEq, // <=
    Not, // !
    And, // and
    Or,  // or
};

struct Token {
    TokenKind kind;
    std::string text;
    int line;
    int col;
};

const char* token_kind_name(TokenKind kind);
std::vector<Token> tokenize(const std::string& src);
