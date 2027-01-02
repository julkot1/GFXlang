#include "parser.h"

struct Parser {
    const std::vector<Token>& tokens;
    size_t pos = 0;
    std::vector<std::string>* errors = nullptr;
};

static const Token& peek(const Parser& p) {
    return p.tokens[p.pos];
}

static bool at_end(const Parser& p) {
    return peek(p).kind == TokenKind::Eof;
}

static bool check(const Parser& p, TokenKind kind) {
    return peek(p).kind == kind;
}

static const Token& advance(Parser& p) {
    const Token& tok = p.tokens[p.pos];
    if (!at_end(p)) p.pos++;
    return tok;
}

static bool match(Parser& p, TokenKind kind) {
    if (!check(p, kind)) return false;
    advance(p);
    return true;
}

static void add_error(Parser& p, const Token& tok, const std::string& msg) {
    std::string loc = std::to_string(tok.line) + ":" + std::to_string(tok.col);
    p.errors->push_back(loc + ": " + msg + " (got " + token_kind_name(tok.kind) +
                        (tok.text.empty() ? "" : " '" + tok.text + "'") + ")");
}

static Token expect(Parser& p, TokenKind kind, const char* what) {
    if (check(p, kind)) return advance(p);
    add_error(p, peek(p), std::string("expected ") + what);
    return peek(p);
}

static Expr parse_expr(Parser& p);
static Type parse_type(Parser& p);
static Field parse_field(Parser& p);
static Stmt parse_stmt(Parser& p);

static std::vector<Type> parse_type_list(Parser& p, TokenKind closing, const char* closing_str) {
    std::vector<Type> items;
    while (!check(p, closing) && !at_end(p)) {
        items.push_back(parse_type(p));
        if (!match(p, TokenKind::Comma)) break;
    }
    expect(p, closing, closing_str);
    return items;
}

static std::vector<Expr> parse_expr_list(Parser& p, TokenKind closing, const char* closing_str) {
    std::vector<Expr> items;
    while (!check(p, closing) && !at_end(p)) {
        items.push_back(parse_expr(p));
        if (!match(p, TokenKind::Comma)) break;
    }
    expect(p, closing, closing_str);
    return items;
}

static std::vector<Field> parse_field_list(Parser& p, TokenKind closing, const char* closing_str) {
    std::vector<Field> items;
    while (!check(p, closing) && !at_end(p)) {
        items.push_back(parse_field(p));
        if (!match(p, TokenKind::Comma)) break;
    }
    expect(p, closing, closing_str);
    return items;
}

static Type parse_type(Parser& p) {
    Type t;
    if (match(p, TokenKind::LParen)) {
        t.kind = TypeKind::Tuple;
        t.params = parse_type_list(p, TokenKind::RParen, "')'");
        return t;
    }

    Token name = expect(p, TokenKind::Ident, "type name");
    t.name = name.text;
    t.kind = parse_type_kind(name.text);
    if (match(p, TokenKind::Lt)) {
        if (t.kind == TypeKind::Array) {
            t.params.push_back(parse_type(p));
            if (match(p, TokenKind::Comma)) {
                Token size_tok = expect(p, TokenKind::IntLit, "array size");
                if (size_tok.kind == TokenKind::IntLit) {
                    t.array_size = std::stoi(size_tok.text);
                }
            }
            expect(p, TokenKind::Gt, "'>'");
        } else {
            t.params = parse_type_list(p, TokenKind::Gt, "'>'");
        }
    }
    return t;
}

static Field parse_field(Parser& p) {
    Token name = expect(p, TokenKind::Ident, "field name");
    expect(p, TokenKind::Colon, "':'");
    return {name.text, parse_type(p), name.line};
}

// --- Expressions ---

static Expr parse_primary(Parser& p);
static Expr parse_postfix(Parser& p);

static int binary_precedence(TokenKind kind) {
    switch (kind) {
        case TokenKind::Or:    return 1;
        case TokenKind::And:   return 2;
        case TokenKind::EqEq:
        case TokenKind::NotEq: return 3;
        case TokenKind::Lt:
        case TokenKind::Gt:
        case TokenKind::LtEq:
        case TokenKind::GtEq:  return 4;
        case TokenKind::Add:
        case TokenKind::Minus: return 10;
        case TokenKind::Mul:
        case TokenKind::Div:
        case TokenKind::Mod:   return 20;
        default:               return -1;
    }
}

static BinOp token_to_binop(TokenKind kind) {
    switch (kind) {
        case TokenKind::Add:   return BinOp::Add;
        case TokenKind::Minus: return BinOp::Sub;
        case TokenKind::Mul:   return BinOp::Mul;
        case TokenKind::Div:   return BinOp::Div;
        case TokenKind::Mod:   return BinOp::Mod;
        case TokenKind::EqEq:  return BinOp::Eq;
        case TokenKind::NotEq: return BinOp::NotEq;
        case TokenKind::Lt:    return BinOp::Lt;
        case TokenKind::Gt:    return BinOp::Gt;
        case TokenKind::LtEq:  return BinOp::LtEq;
        case TokenKind::GtEq:  return BinOp::GtEq;
        case TokenKind::And:   return BinOp::And;
        case TokenKind::Or:    return BinOp::Or;
        default:               return BinOp::Add;
    }
}

static Expr parse_unary(Parser& p) {
    switch (peek(p).kind) {
        case TokenKind::Minus: {
            Token op = advance(p);
            Expr e;
            e.kind = ExprKind::UnaryMinus;
            e.text = op.text;
            e.args.push_back(parse_unary(p));
            e.line = op.line;
            return e;
        }
        case TokenKind::Add: {
            Token op = advance(p);
            Expr e;
            e.kind = ExprKind::UnaryPlus;
            e.text = op.text;
            e.args.push_back(parse_unary(p));
            e.line = op.line;
            return e;
        }
        case TokenKind::Not: {
            Token op = advance(p);
            Expr e;
            e.kind = ExprKind::UnaryNot;
            e.text = op.text;
            e.args.push_back(parse_unary(p));
            e.line = op.line;
            return e;
        }
        default:
            return parse_postfix(p);
    }
}

static Expr parse_binary(Parser& p, Expr left, int min_prec) {
    while (true) {
        int prec = binary_precedence(peek(p).kind);
        if (prec < min_prec) break;

        Token op = advance(p);
        Expr right = parse_unary(p);

        while (binary_precedence(peek(p).kind) > prec) {
            right = parse_binary(p, right, binary_precedence(peek(p).kind));
        }

        Expr bin;
        bin.kind = ExprKind::Binary;
        bin.op = token_to_binop(op.kind);
        bin.text = op.text;
        bin.args.push_back(left);
        bin.args.push_back(right);
        bin.line = op.line;
        left = bin;
    }
    return left;
}

static Expr parse_literal(Parser& p, ExprKind kind) {
    Token t = advance(p);
    Expr e;
    e.kind = kind;
    e.text = t.text;
    e.line = t.line;
    return e;
}

static bool is_generic_method_call(const Parser& p) {
    size_t i = p.pos;
    int depth = 0;
    while (i < p.tokens.size()) {
        TokenKind k = p.tokens[i].kind;
        if (k == TokenKind::Lt) {
            depth++;
        } else if (k == TokenKind::Gt) {
            depth--;
            if (depth == 0) {
                return (i + 1 < p.tokens.size()) && p.tokens[i + 1].kind == TokenKind::LParen;
            }
        } else if (k != TokenKind::Ident && k != TokenKind::IntLit &&
                   k != TokenKind::Comma && k != TokenKind::LParen &&
                   k != TokenKind::RParen) {
            return false;
        }
        i++;
    }
    return false;
}

static Expr parse_static_call(Parser& p, const Token& name) {
    Type receiver;
    receiver.name = name.text;
    receiver.kind = parse_type_kind(name.text);
    if (match(p, TokenKind::Lt)) {
        receiver.params = parse_type_list(p, TokenKind::Gt, "'>'");
    }

    expect(p, TokenKind::ColonColon, "'::'");
    Token method = expect(p, TokenKind::Ident, "method or variant name");
    std::vector<Type> method_type_args;
    if (check(p, TokenKind::Lt) && is_generic_method_call(p)) {
        advance(p);
        method_type_args = parse_type_list(p, TokenKind::Gt, "'>'");
    }

    if (method_type_args.empty() && !check(p, TokenKind::LParen)) {
        Expr e;
        e.kind = ExprKind::ScopedIdent;
        e.type = receiver;
        e.text = method.text;
        e.line = name.line;
        return e;
    }

    expect(p, TokenKind::LParen, "'('");

    Expr e;
    e.kind = ExprKind::StaticCall;
    e.type = receiver;
    e.text = method.text;
    e.type_args = std::move(method_type_args);
    e.args = parse_expr_list(p, TokenKind::RParen, "')'");
    e.line = name.line;
    return e;
}

static Expr parse_struct_lit(Parser& p, const Token& name) {
    Expr e;
    e.kind = ExprKind::StructLit;
    e.text = name.text;
    e.line = name.line;

    expect(p, TokenKind::LBrace, "'{'");
    while (!check(p, TokenKind::RBrace) && !at_end(p)) {
        Token field = expect(p, TokenKind::Ident, "field name");
        expect(p, TokenKind::Colon, "':'");
        e.field_names.push_back(field.text);
        e.args.push_back(parse_expr(p));
        if (!match(p, TokenKind::Comma)) break;
    }
    expect(p, TokenKind::RBrace, "'}'");
    return e;
}

static Expr parse_call(Parser& p, const Token& name) {
    advance(p); // '('
    Expr e;
    e.kind = ExprKind::Call;
    e.text = name.text;
    e.args = parse_expr_list(p, TokenKind::RParen, "')'");
    e.line = name.line;
    return e;
}

static bool is_generic_static_call(const Parser& p) {
    size_t i = p.pos;
    int depth = 0;
    while (i < p.tokens.size()) {
        TokenKind k = p.tokens[i].kind;
        if (k == TokenKind::Lt) {
            depth++;
        } else if (k == TokenKind::Gt) {
            depth--;
            if (depth == 0) {
                return (i + 1 < p.tokens.size()) && p.tokens[i + 1].kind == TokenKind::ColonColon;
            }
        } else if (k != TokenKind::Ident && k != TokenKind::IntLit &&
                   k != TokenKind::Comma && k != TokenKind::LParen &&
                   k != TokenKind::RParen) {
            return false;
        }
        i++;
    }
    return false;
}

static Expr parse_ident_expr(Parser& p) {
    Token name = advance(p);
    switch (peek(p).kind) {
        case TokenKind::Lt:
            if (is_generic_static_call(p)) return parse_static_call(p, name);
            break;
        case TokenKind::ColonColon: return parse_static_call(p, name);
        case TokenKind::LBrace:     return parse_struct_lit(p, name);
        case TokenKind::LParen:     return parse_call(p, name);
        default:                    break;
    }
    Expr e;
    e.kind = ExprKind::Ident;
    e.text = name.text;
    e.line = name.line;
    return e;
}

static Expr parse_paren_or_tuple(Parser& p) {
    Token open = advance(p);
    Expr first = parse_expr(p);
    if (!match(p, TokenKind::Comma)) {
        expect(p, TokenKind::RParen, "')'");
        return first;
    }

    Expr tuple;
    tuple.kind = ExprKind::Tuple;
    tuple.line = open.line;
    tuple.args.push_back(first);
    std::vector<Expr> rest = parse_expr_list(p, TokenKind::RParen, "')'");
    for (Expr& elem : rest) tuple.args.push_back(elem);
    return tuple;
}

static Expr parse_array(Parser& p) {
    Token open = advance(p);
    Expr arr;
    arr.kind = ExprKind::Array;
    arr.line = open.line;
    arr.args = parse_expr_list(p, TokenKind::RBracket, "']'");
    return arr;
}

static Expr parse_cast(Parser& p, ExprKind kind) {
    Token kw = advance(p);
    expect(p, TokenKind::Lt, "'<'");
    Type target = parse_type(p);
    expect(p, TokenKind::Gt, "'>'");
    expect(p, TokenKind::LParen, "'('");
    Expr val = parse_expr(p);
    expect(p, TokenKind::RParen, "')'");

    Expr e;
    e.kind = kind;
    e.type = target;
    e.args.push_back(val);
    e.line = kw.line;
    return e;
}



static Expr parse_len(Parser& p) {
    Token kw = advance(p);
    expect(p, TokenKind::LParen, "'('");
    Expr val = parse_expr(p);
    expect(p, TokenKind::RParen, "')'");

    Expr e;
    e.kind = ExprKind::Len;
    e.type.name = TYPE_INT;
    e.type.kind = TypeKind::Int;
    e.args.push_back(val);
    e.line = kw.line;
    return e;
}

static Expr parse_primary(Parser& p) {
    switch (peek(p).kind) {
        case TokenKind::IntLit:    return parse_literal(p, ExprKind::IntLit);
        case TokenKind::ByteLit:   return parse_literal(p, ExprKind::ByteLit);
        case TokenKind::FloatLit:  return parse_literal(p, ExprKind::FloatLit);
        case TokenKind::StringLit: return parse_literal(p, ExprKind::StringLit);
        case TokenKind::KwNull:    return parse_literal(p, ExprKind::NullLit);
        case TokenKind::Ident:     return parse_ident_expr(p);
        case TokenKind::KwCast:    return parse_cast(p, ExprKind::Cast);
        case TokenKind::KwBitcast: return parse_cast(p, ExprKind::Bitcast);
        case TokenKind::KwLen:     return parse_len(p);
        case TokenKind::LParen:    return parse_paren_or_tuple(p);
        case TokenKind::LBracket:  return parse_array(p);
        default:
            add_error(p, peek(p), "expected expression");
            advance(p);
            return {};
    }
}

static Expr parse_postfix(Parser& p) {
    Expr expr = parse_primary(p);
    while (true) {
        if (match(p, TokenKind::Dot)) {
            Token field = expect(p, TokenKind::Ident, "field name");
            Expr access;
            access.kind = ExprKind::FieldAccess;
            access.text = field.text;
            access.args.push_back(expr);
            access.line = field.line;
            expr = access;
        } else if (match(p, TokenKind::LBracket)) {
            Token open = p.tokens[p.pos - 1];
            if (match(p, TokenKind::DotDot)) {
                Expr slice_expr;
                slice_expr.kind = ExprKind::Slice;
                slice_expr.args.push_back(expr);
                slice_expr.has_slice_start = false;
                if (!check(p, TokenKind::RBracket)) {
                    slice_expr.has_slice_end = true;
                    slice_expr.args.push_back(parse_expr(p));
                }
                expect(p, TokenKind::RBracket, "']'");
                slice_expr.line = open.line;
                expr = slice_expr;
            } else {
                Expr first = parse_expr(p);
                if (match(p, TokenKind::DotDot)) {
                    Expr slice_expr;
                    slice_expr.kind = ExprKind::Slice;
                    slice_expr.args.push_back(expr);
                    slice_expr.args.push_back(first);
                    slice_expr.has_slice_start = true;
                    if (!check(p, TokenKind::RBracket)) {
                        slice_expr.has_slice_end = true;
                        slice_expr.args.push_back(parse_expr(p));
                    }
                    expect(p, TokenKind::RBracket, "']'");
                    slice_expr.line = open.line;
                    expr = slice_expr;
                } else {
                    expect(p, TokenKind::RBracket, "']'");
                    Expr index_expr;
                    index_expr.kind = ExprKind::Index;
                    index_expr.args.push_back(expr);
                    index_expr.args.push_back(first);
                    index_expr.line = open.line;
                    expr = index_expr;
                }
            }
        } else {
            break;
        }
    }
    return expr;
}

static Expr parse_expr(Parser& p) {
    return parse_binary(p, parse_unary(p), 0);
}

// --- Statements ---

static Stmt parse_return(Parser& p) {
    Token kw = advance(p);
    Stmt s;
    s.kind = StmtKind::Return;
    s.line = kw.line;
    if (!check(p, TokenKind::Semicolon)) {
        s.has_expr = true;
        s.expr = parse_expr(p);
    }
    expect(p, TokenKind::Semicolon, "';'");
    return s;
}

static Stmt parse_let(Parser& p) {
    Token kw = advance(p);
    Stmt s;
    s.kind = StmtKind::Let;
    s.line = kw.line;
    s.name = expect(p, TokenKind::Ident, "variable name").text;
    if (match(p, TokenKind::Colon)) {
        s.has_type = true;
        s.type = parse_type(p);
    }
    if (match(p, TokenKind::Eq)) {
        s.has_expr = true;
        s.expr = parse_expr(p);
    }
    expect(p, TokenKind::Semicolon, "';'");
    return s;
}

static Stmt parse_draw(Parser& p) {
    Token kw = advance(p);
    Stmt s;
    s.kind = StmtKind::Draw;
    s.line = kw.line;
    s.name = expect(p, TokenKind::Ident, "pipeline name").text;
    expect(p, TokenKind::LParen, "'('");
    s.args = parse_expr_list(p, TokenKind::RParen, "')'");
    expect(p, TokenKind::Semicolon, "';'");
    return s;
}

static Stmt parse_assign_or_expr(Parser& p, bool require_semi = true) {
    int line = peek(p).line;
    Expr lhs = parse_expr(p);

    if (match(p, TokenKind::Eq)) {
        Expr rhs = parse_expr(p);
        if (require_semi) expect(p, TokenKind::Semicolon, "';'");

        if (lhs.kind == ExprKind::Ident) {
            Stmt s;
            s.kind = StmtKind::Assign;
            s.name = lhs.text;
            s.has_expr = true;
            s.expr = rhs;
            s.line = lhs.line;
            return s;
        }
        if (lhs.kind == ExprKind::FieldAccess || lhs.kind == ExprKind::Index) {
            Stmt s;
            s.kind = StmtKind::LValueAssign;
            s.args.push_back(lhs);
            s.has_expr = true;
            s.expr = rhs;
            s.line = lhs.line;
            return s;
        }
        add_error(p, peek(p), "invalid assignment target");
        return {};
    }

    Stmt s;
    s.kind = StmtKind::Expr;
    s.line = line;
    s.has_expr = true;
    s.expr = lhs;
    if (require_semi) expect(p, TokenKind::Semicolon, "';'");
    return s;
}

static std::vector<Stmt> parse_block(Parser& p) {
    std::vector<Stmt> body;
    expect(p, TokenKind::LBrace, "'{'");
    while (!check(p, TokenKind::RBrace) && !at_end(p)) {
        body.push_back(parse_stmt(p));
    }
    expect(p, TokenKind::RBrace, "'}'");
    return body;
}

static Stmt parse_if(Parser& p) {
    Token kw = advance(p);
    Stmt s;
    s.kind = StmtKind::If;
    s.line = kw.line;
    s.has_expr = true;
    s.expr = parse_expr(p);
    s.then_body = parse_block(p);
    if (match(p, TokenKind::KwElse)) {
        if (check(p, TokenKind::KwIf)) {
            s.else_body.push_back(parse_if(p));
        } else {
            s.else_body = parse_block(p);
        }
    }
    return s;
}

static Stmt parse_switch(Parser& p) {
    Token kw = advance(p);
    Stmt s;
    s.kind = StmtKind::Switch;
    s.line = kw.line;
    s.has_expr = true;
    s.expr = parse_expr(p);
    
    expect(p, TokenKind::LBrace, "'{'");
    while (!check(p, TokenKind::RBrace) && !at_end(p)) {
        SwitchCase sc;
        sc.cond_value = parse_expr(p);
        expect(p, TokenKind::Arrow, "'->'");
        sc.body = parse_block(p);
        s.switch_cases.push_back(sc);
    }
    expect(p, TokenKind::RBrace, "'}'");

    return s;
}

static Stmt parse_for(Parser& p) {
    Token kw = advance(p);
    Stmt s;
    s.kind = StmtKind::For;
    s.line = kw.line;

    expect(p, TokenKind::LParen, "'('");

    if (!match(p, TokenKind::Semicolon)) {
        if (check(p, TokenKind::KwLet)) {
            s.init_stmt.push_back(parse_let(p));
        } else {
            s.init_stmt.push_back(parse_assign_or_expr(p, true));
        }
    }

    if (!check(p, TokenKind::Semicolon)) {
        s.has_expr = true;
        s.expr = parse_expr(p);
    }
    expect(p, TokenKind::Semicolon, "';'");

    if (!check(p, TokenKind::RParen)) {
        s.step_stmt.push_back(parse_assign_or_expr(p, false));
    }
    expect(p, TokenKind::RParen, "')'");

    s.then_body = parse_block(p);
    return s;
}

static Stmt parse_stmt(Parser& p) {
    switch (peek(p).kind) {
        case TokenKind::KwReturn: return parse_return(p);
        case TokenKind::KwLet:    return parse_let(p);
        case TokenKind::KwDraw:   return parse_draw(p);
        case TokenKind::KwIf:     return parse_if(p);
        case TokenKind::kwFor:    return parse_for(p);
        case TokenKind::KwSwitch: return parse_switch(p);
        case TokenKind::KwElse:
            add_error(p, peek(p), "unexpected 'else' without matching 'if'");
            advance(p);
            return {};
        default:                  return parse_assign_or_expr(p);
    }
}

// --- Top-level declarations ---

static StructDecl parse_struct(Parser& p) {
    Token kw = expect(p, TokenKind::KwStruct, "'struct'");
    Token name = expect(p, TokenKind::Ident, "struct name");
    expect(p, TokenKind::LBrace, "'{'");

    StructDecl decl;
    decl.name = name.text;
    decl.line = kw.line;
    decl.fields = parse_field_list(p, TokenKind::RBrace, "'}'");
    return decl;
}

static FnDecl parse_fn(Parser& p) {
    bool is_extern = match(p, TokenKind::kwExtern);
    Token kw = expect(p, TokenKind::KwFn, "'fn'");
    Token name;
    if (check(p, TokenKind::KwVertex) || check(p, TokenKind::KwFragment)) {
        name = advance(p);
    } else {
        name = expect(p, TokenKind::Ident, "function name");
    }

    FnDecl fn;
    fn.name = name.text;
    fn.line = kw.line;
    fn.is_extenrnal = is_extern;
    if (match(p, TokenKind::LParen)) {
        fn.params = parse_field_list(p, TokenKind::RParen, "')'");
    }
    if (match(p, TokenKind::Arrow)) {
        fn.has_return_type = true;
        fn.return_type = parse_type(p);
    }

    if (fn.is_extenrnal) {
        expect(p, TokenKind::Semicolon, "';'");
        return fn;
    }

    fn.body = parse_block(p);
    return fn;
}


static EnumDecl parse_enum(Parser& p) {
    Token kw = expect(p, TokenKind::KwEnum, "'enum'");
    Token name = expect(p, TokenKind::Ident, "enum name");

    EnumDecl enumDecl;
    enumDecl.name = name.text;
    enumDecl.line = kw.line;

    expect(p, TokenKind::LBrace, "'{'");
    while (!check(p, TokenKind::RBrace) && !at_end(p)) {
        Token variant = expect(p, TokenKind::Ident, "enum variant name");
        if (variant.kind == TokenKind::Ident) {
            enumDecl.values.push_back(variant.text);
        } else {
            advance(p);
        }
        if (!match(p, TokenKind::Comma)) break;
    }
    expect(p, TokenKind::RBrace, "'}'");

    return enumDecl;
}


static ConstDecl parse_consts(Parser& p) {
    Token kw = expect(p, TokenKind::KwConsts, "'consts'");
    Token name = expect(p, TokenKind::Ident, "consts name");

    ConstDecl consts;
    consts.name = name.text;
    consts.line = kw.line;

    expect(p, TokenKind::Lt, "'<'");
    consts.type = parse_type(p);
    expect(p, TokenKind::Gt, "'>'");

    expect(p, TokenKind::LBrace, "'{'");
    while (!check(p, TokenKind::RBrace) && !at_end(p)) {
        Token entry = expect(p, TokenKind::Ident, "const name");
        if (entry.kind == TokenKind::Ident) {
            expect(p, TokenKind::Eq, "'='");
            Expr value = parse_expr(p);
            consts.values.emplace_back(entry.text, std::move(value));
        } else {
            advance(p); // avoid infinite loop on bad token
        }
        if (!match(p, TokenKind::Comma)) break;
    }
    expect(p, TokenKind::RBrace, "'}'");

    return consts;
}

static PipelineDecl parse_pipeline(Parser& p) {
    Token kw = expect(p, TokenKind::KwPipeline, "'pipeline'");
    Token name = expect(p, TokenKind::Ident, "pipeline name");
    expect(p, TokenKind::LBrace, "'{'");

    PipelineDecl pipe;
    pipe.name = name.text;
    pipe.line = kw.line;

    while (!check(p, TokenKind::RBrace) && !at_end(p)) {
        switch (peek(p).kind) {
            case TokenKind::KwInput:
                advance(p);
                pipe.vertex_inputs.push_back(parse_field(p));
                expect(p, TokenKind::Semicolon, "';'");
                break;
            case TokenKind::KwInout:
                advance(p);
                pipe.inouts.push_back(parse_field(p));
                expect(p, TokenKind::Semicolon, "';'");
                break;
            case TokenKind::KwVertex:
                advance(p);
                expect(p, TokenKind::KwInput, "'input'");
                pipe.vertex_inputs.push_back(parse_field(p));
                expect(p, TokenKind::Semicolon, "';'");
                break;
            case TokenKind::KwFragment:
                advance(p);
                expect(p, TokenKind::KwOutput, "'output'");
                pipe.fragment_outputs.push_back(parse_field(p));
                expect(p, TokenKind::Semicolon, "';'");
                break;
            case TokenKind::KwFn:
                pipe.stages.push_back(parse_fn(p));
                break;
            default:
                add_error(p, peek(p), "unexpected token in pipeline");
                advance(p);
                break;
        }
    }
    expect(p, TokenKind::RBrace, "'}'");
    return pipe;
}

static GlobalDecl parse_global(Parser& p) {
    Token kw = expect(p, TokenKind::KwLet, "'let'");
    Token name = expect(p, TokenKind::Ident, "global variable name");

    GlobalDecl g;
    g.name = name.text;
    g.line = kw.line;
    if (match(p, TokenKind::Colon)) {
        g.has_type = true;
        g.type = parse_type(p);
    }
    if (match(p, TokenKind::Eq)) {
        g.has_init = true;
        g.init = parse_expr(p);
    }
    expect(p, TokenKind::Semicolon, "';'");
    return g;
}

static std::string path_stem(const std::string& path) {
    size_t slash = path.find_last_of("/\\");
    std::string name = (slash == std::string::npos) ? path : path.substr(slash + 1);
    size_t dot = name.find_last_of('.');
    return (dot == std::string::npos) ? name : name.substr(0, dot);
}

static ImportDecl parse_import(Parser& p) {
    Token kw = expect(p, TokenKind::kwImport, "'@import'");
    ImportDecl imp;
    imp.line = kw.line;

    if (check(p, TokenKind::StringLit)) {
        Token str = advance(p);
        imp.path = str.text;
        imp.alias = path_stem(str.text);
        match(p, TokenKind::Semicolon);
        return imp;
    }

    std::vector<std::string> segs;
    segs.push_back(expect(p, TokenKind::Ident, "module name or string path").text);
    while (match(p, TokenKind::ColonColon)) {
        segs.push_back(expect(p, TokenKind::Ident, "module segment").text);
    }
    match(p, TokenKind::Semicolon);

    imp.alias = segs.back();
    size_t start = 0;
    if (segs.size() >= 2 && segs[0] == "std") {
        imp.is_std = true;
        start = 1;
    }
    for (size_t i = start; i < segs.size(); i++) {
        if (i > start) imp.path += "/";
        imp.path += segs[i];
    }
    imp.path += ".gfx";
    return imp;
}

bool parse(const std::vector<Token>& tokens, Program& out, std::vector<std::string>& errors) {
    Parser p{tokens, 0, &errors};
    while (!at_end(p)) {
        switch (peek(p).kind) {
            case TokenKind::kwImport:   out.imports.push_back(parse_import(p)); break;
            case TokenKind::KwStruct:   out.structs.push_back(parse_struct(p)); break;
            case TokenKind::KwPipeline: out.pipelines.push_back(parse_pipeline(p)); break;
            case TokenKind::KwLet:      out.globals.push_back(parse_global(p)); break;
            case TokenKind::kwExtern:
            case TokenKind::KwFn:       out.functions.push_back(parse_fn(p)); break;
            case TokenKind::KwEnum:     out.enums.push_back(parse_enum(p)); break;
            case TokenKind::KwConsts:   out.consts.push_back(parse_consts(p)); break;
            default:
                add_error(p, peek(p), "unexpected top-level token");
                advance(p);
                break;
        }
    }
    return errors.empty();
}
