#include "parser.h"

struct Parser {
    const std::vector<Token>& tokens;
    size_t pos = 0;
    std::vector<std::string>* errors = nullptr;
};

static const Token& peek(const Parser& p) {
    return p.tokens[p.pos];
}

static const Token& peek_next(const Parser& p) {
    if (p.pos + 1 < p.tokens.size()) return p.tokens[p.pos + 1];
    return p.tokens.back();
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

static Type parse_type(Parser& p) {
    Type t;
    if (match(p, TokenKind::LParen)) {
        t.kind = TypeKind::Tuple;
        while (!check(p, TokenKind::RParen) && !at_end(p)) {
            t.params.push_back(parse_type(p));
            if (!match(p, TokenKind::Comma)) break;
        }
        expect(p, TokenKind::RParen, "')'");
        return t;
    }

    Token name = expect(p, TokenKind::Ident, "type name");
    t.name = name.text;
    t.kind = parse_type_kind(name.text);

    if (match(p, TokenKind::LAngle)) {
        while (!check(p, TokenKind::RAngle) && !at_end(p)) {
            t.params.push_back(parse_type(p));
            if (!match(p, TokenKind::Comma)) break;
        }
        expect(p, TokenKind::RAngle, "'>'");
    }
    return t;
}

static std::vector<Expr> parse_arg_list(Parser& p, TokenKind closing, const char* closing_str) {
    std::vector<Expr> args;
    while (!check(p, closing) && !at_end(p)) {
        args.push_back(parse_expr(p));
        if (!match(p, TokenKind::Comma)) break;
    }
    expect(p, closing, closing_str);
    return args;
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
        Expr val = parse_expr(p);
        e.field_names.push_back(field.text);
        e.args.push_back(val);
        if (!match(p, TokenKind::Comma)) break;
    }
    expect(p, TokenKind::RBrace, "'}'");
    return e;
}

static Expr parse_ident_expr(Parser& p) {
    Token name = advance(p);

    // Type<T>::method(...) or Type::method(...)
    if (check(p, TokenKind::LAngle) || check(p, TokenKind::ColonColon)) {
        Type receiver;
        receiver.name = name.text;
        receiver.kind = parse_type_kind(name.text);
        if (match(p, TokenKind::LAngle)) {
            while (!check(p, TokenKind::RAngle) && !at_end(p)) {
                receiver.params.push_back(parse_type(p));
                if (!match(p, TokenKind::Comma)) break;
            }
            expect(p, TokenKind::RAngle, "'>'");
        }
        expect(p, TokenKind::ColonColon, "'::'");
        Token method = expect(p, TokenKind::Ident, "method name");
        expect(p, TokenKind::LParen, "'('");

        Expr e;
        e.kind = ExprKind::StaticCall;
        e.type = receiver;
        e.text = method.text;
        e.args = parse_arg_list(p, TokenKind::RParen, "')'");
        e.line = name.line;
        return e;
    }

    // Struct literal: Vertex { pos: ..., col: ... }
    if (check(p, TokenKind::LBrace)) {
        return parse_struct_lit(p, name);
    }

    // Function / constructor call: vec4(...)
    if (match(p, TokenKind::LParen)) {
        Expr e;
        e.kind = ExprKind::Call;
        e.text = name.text;
        e.args = parse_arg_list(p, TokenKind::RParen, "')'");
        e.line = name.line;
        return e;
    }

    Expr e;
    e.kind = ExprKind::Ident;
    e.text = name.text;
    e.line = name.line;
    return e;
}

static Expr parse_primary(Parser& p) {
    const Token& tok = peek(p);

    if (tok.kind == TokenKind::Minus) {
        Token op = advance(p);
        Expr e;
        e.kind = ExprKind::UnaryMinus;
        e.text = "-";
        e.args.push_back(parse_primary(p));
        e.line = op.line;
        return e;
    }

    if (tok.kind == TokenKind::IntLit) {
        Token t = advance(p);
        return {ExprKind::IntLit, t.text, {}, {}, {}, t.line};
    }
    if (tok.kind == TokenKind::FloatLit) {
        Token t = advance(p);
        return {ExprKind::FloatLit, t.text, {}, {}, {}, t.line};
    }
    if (tok.kind == TokenKind::StringLit) {
        Token t = advance(p);
        return {ExprKind::StringLit, t.text, {}, {}, {}, t.line};
    }
    if (tok.kind == TokenKind::Ident) {
        return parse_ident_expr(p);
    }

    if (tok.kind == TokenKind::LParen) {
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
        while (!check(p, TokenKind::RParen) && !at_end(p)) {
            tuple.args.push_back(parse_expr(p));
            if (!match(p, TokenKind::Comma)) break;
        }
        expect(p, TokenKind::RParen, "')'");
        return tuple;
    }

    if (tok.kind == TokenKind::LBracket) {
        Token open = advance(p);
        Expr arr;
        arr.kind = ExprKind::Array;
        arr.line = open.line;
        arr.args = parse_arg_list(p, TokenKind::RBracket, "']'");
        return arr;
    }

    add_error(p, tok, "expected expression");
    advance(p);
    return {};
}

static Expr parse_expr(Parser& p) {
    Expr expr = parse_primary(p);
    while (match(p, TokenKind::Dot)) {
        Token field = expect(p, TokenKind::Ident, "field name");
        Expr access;
        access.kind = ExprKind::FieldAccess;
        access.text = field.text;
        access.args.push_back(expr);
        access.line = field.line;
        expr = access;
    }
    return expr;
}

static Stmt parse_stmt(Parser& p) {
    const Token& tok = peek(p);

    if (match(p, TokenKind::KwReturn)) {
        Stmt s;
        s.kind = StmtKind::Return;
        s.line = tok.line;
        if (!check(p, TokenKind::Semicolon)) {
            s.has_expr = true;
            s.expr = parse_expr(p);
        }
        expect(p, TokenKind::Semicolon, "';'");
        return s;
    }

    if (match(p, TokenKind::KwLet)) {
        Stmt s;
        s.kind = StmtKind::Let;
        s.line = tok.line;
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

    if (match(p, TokenKind::KwDraw)) {
        Stmt s;
        s.kind = StmtKind::Draw;
        s.line = tok.line;
        s.name = expect(p, TokenKind::Ident, "pipeline name").text;
        expect(p, TokenKind::LParen, "'('");
        s.args = parse_arg_list(p, TokenKind::RParen, "')'");
        expect(p, TokenKind::Semicolon, "';'");
        return s;
    }

    if (check(p, TokenKind::Ident) && peek_next(p).kind == TokenKind::Eq) {
        Token name = advance(p);
        advance(p); // '='
        Stmt s;
        s.kind = StmtKind::Assign;
        s.name = name.text;
        s.has_expr = true;
        s.expr = parse_expr(p);
        s.line = name.line;
        expect(p, TokenKind::Semicolon, "';'");
        return s;
    }

    Stmt s;
    s.kind = StmtKind::Expr;
    s.line = tok.line;
    s.has_expr = true;
    s.expr = parse_expr(p);
    expect(p, TokenKind::Semicolon, "';'");
    return s;
}

static Field parse_field(Parser& p) {
    Token name = expect(p, TokenKind::Ident, "field name");
    expect(p, TokenKind::Colon, "':'");
    Type type = parse_type(p);
    return {name.text, type, name.line};
}

static StructDecl parse_struct(Parser& p) {
    Token kw = expect(p, TokenKind::KwStruct, "'struct'");
    Token name = expect(p, TokenKind::Ident, "struct name");
    expect(p, TokenKind::LBrace, "'{'");

    StructDecl decl;
    decl.name = name.text;
    decl.line = kw.line;
    while (!check(p, TokenKind::RBrace) && !at_end(p)) {
        decl.fields.push_back(parse_field(p));
        if (!match(p, TokenKind::Comma)) break;
    }
    expect(p, TokenKind::RBrace, "'}'");
    return decl;
}

static FnDecl parse_fn(Parser& p) {
    Token kw = expect(p, TokenKind::KwFn, "'fn'");
    Token name = expect(p, TokenKind::Ident, "function name");

    FnDecl fn;
    fn.name = name.text;
    fn.line = kw.line;

    if (match(p, TokenKind::LParen)) {
        while (!check(p, TokenKind::RParen) && !at_end(p)) {
            fn.params.push_back(parse_field(p));
            if (!match(p, TokenKind::Comma)) break;
        }
        expect(p, TokenKind::RParen, "')'");
    }

    if (match(p, TokenKind::Arrow)) {
        fn.has_return_type = true;
        fn.return_type = parse_type(p);
    }

    expect(p, TokenKind::LBrace, "'{'");
    while (!check(p, TokenKind::RBrace) && !at_end(p)) {
        fn.body.push_back(parse_stmt(p));
    }
    expect(p, TokenKind::RBrace, "'}'");
    return fn;
}

static PipelineDecl parse_pipeline(Parser& p) {
    Token kw = expect(p, TokenKind::KwPipeline, "'pipeline'");
    Token name = expect(p, TokenKind::Ident, "pipeline name");
    expect(p, TokenKind::LBrace, "'{'");

    PipelineDecl pipe;
    pipe.name = name.text;
    pipe.line = kw.line;

    while (!check(p, TokenKind::RBrace) && !at_end(p)) {
        if (match(p, TokenKind::KwInput)) {
            pipe.inputs.push_back(parse_field(p));
            expect(p, TokenKind::Semicolon, "';'");
        } else if (check(p, TokenKind::KwFn)) {
            pipe.stages.push_back(parse_fn(p));
        } else {
            add_error(p, peek(p), "unexpected token in pipeline");
            advance(p);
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

bool parse(const std::vector<Token>& tokens, Program& out, std::vector<std::string>& errors) {
    Parser p{tokens, 0, &errors};
    while (!at_end(p)) {
        if (check(p, TokenKind::KwStruct)) {
            out.structs.push_back(parse_struct(p));
        } else if (check(p, TokenKind::KwPipeline)) {
            out.pipelines.push_back(parse_pipeline(p));
        } else if (check(p, TokenKind::KwLet)) {
            out.globals.push_back(parse_global(p));
        } else if (check(p, TokenKind::KwFn)) {
            out.functions.push_back(parse_fn(p));
        } else {
            add_error(p, peek(p), "unexpected top-level token");
            advance(p);
        }
    }
    return errors.empty();
}
