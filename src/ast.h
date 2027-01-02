#pragma once

#include <string>
#include <utility>
#include <vector>
#include "types.h"

struct Type {
    std::string name;
    TypeKind kind = TypeKind::Void;
    std::vector<Type> params; // generic args (<Vertex>, <int>) or tuple elements ((vec4, vec3))
    int array_size = -1;      // >= 0 for Array<T, size>, -1 when omitted (Array<T>)
};

struct Field {
    std::string name;
    Type type;
    int line = 0;
};

enum class BinOp {
    Add,
    Sub,
    Mul,
    Div,
    Mod,
    Eq,
    NotEq,
    Lt,
    Gt,
    LtEq,
    GtEq,
    And,
    Or,
};

enum class ExprKind {
    IntLit,
    ByteLit,
    FloatLit,
    StringLit,
    NullLit,
    Ident,
    UnaryPlus,
    UnaryMinus,
    UnaryNot,
    Binary,
    FieldAccess,
    Index,
    Slice,
    Call,
    StaticCall,
    ScopedIdent,
    Cast,
    Bitcast,
    Tuple,
    Array,
    StructLit,
    Len,
};

struct Expr {
    ExprKind kind = ExprKind::Ident;
    BinOp op = BinOp::Add;                // operator for Binary
    std::string text;                     // literal text, ident, field name, callee, or struct name
    Type type;                            // receiver type for StaticCall (e.g. Buffer<Vertex>)
    std::vector<Type> type_args;          // method type args for StaticCall (e.g. arena::alloc<Vertex>(n))
    std::vector<std::string> field_names; // field names for StructLit
    std::vector<Expr> args;               // child exprs (operand, lhs/rhs, base, call args, tuple/array elems, struct values)
    bool has_slice_start = false;         // Slice: whether start expr is present
    bool has_slice_end = false;           // Slice: whether end expr is present
    int line = 0;
};

struct EnumDecl {
    std::string name;
    std::vector<std::string> values;
    int line = 0;
};


struct ConstDecl {
    std::string name;
    std::vector<std::pair<std::string, Expr>> values;
    Type type;
    int line = 0;
};

enum class StmtKind {
    Return,
    Let,
    Assign,
    LValueAssign,
    Draw,
    Expr,
    If,
    Else,
    For,
    Switch,
};
struct Stmt;
struct SwitchCase {
    Expr cond_value;
    std::vector<Stmt> body;
};

struct Stmt {
    StmtKind kind = StmtKind::Expr;
    std::string name;              // var name (Let/Assign) or pipeline name (Draw)
    bool has_type = false;
    Type type;                     // optional type for Let
    bool has_expr = false;
    Expr expr;                     // value for Return/Let/Assign/Expr/switch or condition for If/For
    std::vector<Expr> args;        // arguments for Draw
    std::vector<Stmt> init_stmt;   // optional init stmt for For
    std::vector<Stmt> step_stmt;   // optional step stmt for For
    std::vector<Stmt> then_body;   // body for If/For
    std::vector<Stmt> else_body;   // optional else / else-if body for If
    std::vector<SwitchCase> switch_cases; // body and case for switch
    int line = 0;
};

struct StructDecl {
    std::string name;
    std::vector<Field> fields;
    int line = 0;
};

struct FnDecl {
    std::string name;
    std::vector<Field> params;
    bool has_return_type = false;
    Type return_type;
    std::vector<Stmt> body;
    int line = 0;
    bool is_extenrnal = false; // true if the function is declared with 'extern' keyword
};

struct PipelineDecl {
    std::string name;
    std::vector<Field> vertex_inputs;    // vertex input v: Vertex;
    std::vector<Field> inouts;           // inout col: vec3;
    std::vector<Field> fragment_outputs; // fragment output frag_col: vec4;
    std::vector<FnDecl> stages;
    int line = 0;
};

struct GlobalDecl {
    std::string name;
    bool has_type = false;
    Type type;
    bool has_init = false;
    Expr init;
    int line = 0;
};

struct ImportDecl {
    std::string path;   // e.g. "local.gfx", "io.gfx" (when is_std), or "utils/mesh.gfx"
    std::string alias;  // namespace name: "local", "io", "mesh"
    bool is_std = false;
    int line = 0;
};

struct Program {
    std::vector<ImportDecl> imports;
    std::vector<StructDecl> structs;
    std::vector<PipelineDecl> pipelines;
    std::vector<GlobalDecl> globals;
    std::vector<FnDecl> functions;
    std::vector<EnumDecl> enums;
    std::vector<ConstDecl> consts;
};

void print_ast(const Program& prog);
