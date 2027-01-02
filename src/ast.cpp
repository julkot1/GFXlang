#include "ast.h"

#include <iostream>

static void print_indent(int n) {
    for (int i = 0; i < n; i++) std::cout << "  ";
}

static std::string format_type(const Type& t) {
    if (t.kind == TypeKind::Tuple) {
        std::string s = "(";
        for (size_t i = 0; i < t.params.size(); i++) {
            if (i > 0) s += ", ";
            s += format_type(t.params[i]);
        }
        s += ")";
        return s;
    }
    std::string s = t.name;
    if (!t.params.empty()) {
        s += "<";
        for (size_t i = 0; i < t.params.size(); i++) {
            if (i > 0) s += ", ";
            s += format_type(t.params[i]);
        }
        if (t.kind == TypeKind::Array && t.array_size >= 0) {
            s += ", " + std::to_string(t.array_size);
        }
        s += ">";
    }
    return s;
}

static void print_expr(const Expr& e, int indent) {
    print_indent(indent);
    switch (e.kind) {
        case ExprKind::IntLit:
            std::cout << "Int(" << e.text << ")\n";
            break;
        case ExprKind::ByteLit:
            std::cout << "Byte(" << e.text << ")\n";
            break;
        case ExprKind::FloatLit:
            std::cout << "Float(" << e.text << ")\n";
            break;
        case ExprKind::StringLit:
            std::cout << "String(\"" << e.text << "\")\n";
            break;
        case ExprKind::NullLit:
            std::cout << "Null\n";
            break;
        case ExprKind::Ident:
            std::cout << "Ident(" << e.text << ")\n";
            break;
        case ExprKind::UnaryPlus:
            std::cout << "UnaryPlus\n";
            if (!e.args.empty()) print_expr(e.args[0], indent + 1);
            break;
        case ExprKind::UnaryMinus:
            std::cout << "UnaryMinus\n";
            if (!e.args.empty()) print_expr(e.args[0], indent + 1);
            break;
        case ExprKind::UnaryNot:
            std::cout << "UnaryNot\n";
            if (!e.args.empty()) print_expr(e.args[0], indent + 1);
            break;
        case ExprKind::Binary:
            std::cout << "Binary(" << e.text << ")\n";
            for (const Expr& operand : e.args) print_expr(operand, indent + 1);
            break;
        case ExprKind::FieldAccess:
            std::cout << "FieldAccess(." << e.text << ")\n";
            if (!e.args.empty()) print_expr(e.args[0], indent + 1);
            break;
        case ExprKind::Index:
            std::cout << "Index\n";
            for (const Expr& a : e.args) print_expr(a, indent + 1);
            break;
        case ExprKind::Slice:
            std::cout << "Slice("
                      << (e.has_slice_start ? "start" : "")
                      << ".."
                      << (e.has_slice_end ? "end" : "")
                      << ")\n";
            for (const Expr& a : e.args) print_expr(a, indent + 1);
            break;
        case ExprKind::Call:
            std::cout << "Call(" << e.text << ")\n";
            for (const Expr& arg : e.args) print_expr(arg, indent + 1);
            break;
        case ExprKind::StaticCall:
            std::cout << "StaticCall(" << format_type(e.type) << "::" << e.text;
            if (!e.type_args.empty()) {
                std::cout << "<";
                for (size_t i = 0; i < e.type_args.size(); i++) {
                    if (i > 0) std::cout << ", ";
                    std::cout << format_type(e.type_args[i]);
                }
                std::cout << ">";
            }
            std::cout << ")\n";
            for (const Expr& arg : e.args) print_expr(arg, indent + 1);
            break;
        case ExprKind::ScopedIdent:
            std::cout << "ScopedIdent(" << format_type(e.type) << "::" << e.text << ")\n";
            break;
        case ExprKind::Cast:
            std::cout << "Cast<" << format_type(e.type) << ">\n";
            if (!e.args.empty()) print_expr(e.args[0], indent + 1);
            break;
        case ExprKind::Bitcast:
            std::cout << "Bitcast<" << format_type(e.type) << ">\n";
            if (!e.args.empty()) print_expr(e.args[0], indent + 1);
            break;
        case ExprKind::Len:
            std::cout << "Len\n";
            if (!e.args.empty()) print_expr(e.args[0], indent + 1);
            break;
        case ExprKind::Tuple:
            std::cout << "Tuple\n";
            for (const Expr& elem : e.args) print_expr(elem, indent + 1);
            break;
        case ExprKind::Array:
            std::cout << "Array\n";
            for (const Expr& elem : e.args) print_expr(elem, indent + 1);
            break;
        case ExprKind::StructLit:
            std::cout << "StructLit(" << e.text << ")\n";
            for (size_t i = 0; i < e.field_names.size() && i < e.args.size(); i++) {
                print_indent(indent + 1);
                std::cout << e.field_names[i] << ":\n";
                print_expr(e.args[i], indent + 2);
            }
            break;
    }
}

static void print_stmt(const Stmt& s, int indent) {
    print_indent(indent);
    switch (s.kind) {
        case StmtKind::Return:
            std::cout << "Return\n";
            if (s.has_expr) print_expr(s.expr, indent + 1);
            break;
        case StmtKind::Let:
            std::cout << "Let " << s.name;
            if (s.has_type) std::cout << ": " << format_type(s.type);
            std::cout << "\n";
            if (s.has_expr) print_expr(s.expr, indent + 1);
            break;
        case StmtKind::Assign:
            std::cout << "Assign " << s.name << "\n";
            if (s.has_expr) print_expr(s.expr, indent + 1);
            break;
        case StmtKind::LValueAssign:
            std::cout << "LValueAssign\n";
            if (!s.args.empty()) print_expr(s.args[0], indent + 1);
            if (s.has_expr) print_expr(s.expr, indent + 1);
            break;
        case StmtKind::Draw:
            std::cout << "Draw " << s.name << "\n";
            for (const Expr& arg : s.args) print_expr(arg, indent + 1);
            break;
        case StmtKind::Expr:
            std::cout << "ExprStmt\n";
            if (s.has_expr) print_expr(s.expr, indent + 1);
            break;
        case StmtKind::If:
            std::cout << "If\n";
            if (s.has_expr) print_expr(s.expr, indent + 1);
            for (const Stmt& st : s.then_body) print_stmt(st, indent + 1);
            if (!s.else_body.empty()) {
                print_indent(indent);
                std::cout << "Else\n";
                for (const Stmt& st : s.else_body) print_stmt(st, indent + 1);
            }
            break;
        case StmtKind::Else:
            std::cout << "Else\n";
            break;
        case StmtKind::For:
            std::cout << "For\n";
            for (const Stmt& st : s.init_stmt) print_stmt(st, indent + 1);
            if (s.has_expr) print_expr(s.expr, indent + 1);
            for (const Stmt& st : s.step_stmt) print_stmt(st, indent + 1);
            for (const Stmt& st : s.then_body) print_stmt(st, indent + 1);
            break;
        case StmtKind::Switch:
            std::cout << "Switch\n";
            if (s.has_expr) print_expr(s.expr, indent + 1);
            for (const SwitchCase& sc : s.switch_cases) {
                print_indent(indent + 1);
                std::cout << "Case\n";
                print_expr(sc.cond_value, indent + 2);
                for (const Stmt& st : sc.body) print_stmt(st, indent + 2);
            }
            break;
    }
}

static void print_fn(const FnDecl& fn, int indent) {
    print_indent(indent);
    std::cout << (fn.is_extenrnal ? "ExternFn " : "Fn ") << fn.name << "(";
    for (size_t i = 0; i < fn.params.size(); i++) {
        if (i > 0) std::cout << ", ";
        std::cout << fn.params[i].name << ": " << format_type(fn.params[i].type);
    }
    std::cout << ")";
    if (fn.has_return_type) {
        std::cout << " -> " << format_type(fn.return_type);
    }
    std::cout << "\n";
    for (const Stmt& s : fn.body) print_stmt(s, indent + 1);
}

void print_ast(const Program& prog) {
    std::cout << "Program\n";

    for (const ImportDecl& imp : prog.imports) {
        print_indent(1);
        std::cout << "Import " << imp.alias << " (" << (imp.is_std ? "std/" : "") << imp.path << ")\n";
    }

    for (const EnumDecl& en : prog.enums) {
        print_indent(1);
        std::cout << "Enum " << en.name << "\n";
        for (const std::string& v : en.values) {
            print_indent(2);
            std::cout << v << "\n";
        }
    }

    for (const ConstDecl& c : prog.consts) {
        print_indent(1);
        std::cout << "Consts " << c.name << "<" << format_type(c.type) << ">\n";
        for (const auto& [k, v] : c.values) {
            print_indent(2);
            std::cout << k << " =\n";
            print_expr(v, 3);
        }
    }

    for (const StructDecl& s : prog.structs) {
        print_indent(1);
        std::cout << "Struct " << s.name << "\n";
        for (const Field& f : s.fields) {
            print_indent(2);
            std::cout << f.name << ": " << format_type(f.type) << "\n";
        }
    }

    for (const PipelineDecl& p : prog.pipelines) {
        print_indent(1);
        std::cout << "Pipeline " << p.name << "\n";
        for (const Field& in : p.vertex_inputs) {
            print_indent(2);
            std::cout << "VertexInput " << in.name << ": " << format_type(in.type) << "\n";
        }
        for (const Field& io : p.inouts) {
            print_indent(2);
            std::cout << "Inout " << io.name << ": " << format_type(io.type) << "\n";
        }
        for (const Field& out : p.fragment_outputs) {
            print_indent(2);
            std::cout << "FragmentOutput " << out.name << ": " << format_type(out.type) << "\n";
        }
        for (const FnDecl& stage : p.stages) {
            print_fn(stage, 2);
        }
    }

    for (const GlobalDecl& g : prog.globals) {
        print_indent(1);
        std::cout << "Global " << g.name;
        if (g.has_type) std::cout << ": " << format_type(g.type);
        std::cout << "\n";
        if (g.has_init) print_expr(g.init, 2);
    }

    for (const FnDecl& fn : prog.functions) {
        print_fn(fn, 1);
    }
}
