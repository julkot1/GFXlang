#include "loader.h"
#include "parser.h"
#include "tokenizer.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace fs = std::filesystem;

struct Loader {
    std::string std_dir;
    std::unordered_map<std::string, std::string> path_to_id;
    std::unordered_set<std::string> used_ids;
    std::unordered_set<std::string> loading;
    std::vector<LoadedModule>* out = nullptr;
    std::vector<std::string>* errors = nullptr;
};

static bool read_source_file(const std::string& path, std::string& out) {
    std::ifstream file(path);
    if (!file.is_open()) return false;
    std::ostringstream ss;
    ss << file.rdbuf();
    out = ss.str();
    return true;
}

static std::string alloc_module_id(Loader& l, const std::string& preferred) {
    if (preferred.empty()) return "";
    std::string id = preferred;
    int suffix = 1;
    while (l.used_ids.count(id)) {
        id = preferred + "_" + std::to_string(suffix++);
    }
    l.used_ids.insert(id);
    return id;
}

static fs::path resolve_import_path(const Loader& l, const fs::path& current_file,
                                    const ImportDecl& imp, bool& resolved_in_std) {
    if (imp.is_std) {
        resolved_in_std = true;
        return fs::path(l.std_dir) / imp.path;
    }
    fs::path local = current_file.parent_path() / imp.path;
    if (fs::exists(local)) {
        resolved_in_std = false;
        return local;
    }
    fs::path in_std = fs::path(l.std_dir) / imp.path;
    if (fs::exists(in_std)) {
        resolved_in_std = true;
        return in_std;
    }
    resolved_in_std = false;
    return local;
}

static std::string load_one(Loader& l, const fs::path& file_path,
                            const std::string& preferred_id, bool is_std_import) {
    std::error_code ec;
    fs::path canon_path = fs::weakly_canonical(file_path, ec);
    std::string key = ec ? file_path.string() : canon_path.string();

    auto existing = l.path_to_id.find(key);
    if (existing != l.path_to_id.end()) {
        return existing->second;
    }

    if (l.loading.count(key)) {
        l.errors->push_back("circular import detected: '" + key + "'");
        return "";
    }

    std::string source;
    if (!read_source_file(key, source)) {
        l.errors->push_back("cannot open file '" + file_path.string() + "'");
        return "";
    }

    std::vector<Token> tokens = tokenize(source);
    Program prog;
    std::vector<std::string> parse_errs;
    if (!parse(tokens, prog, parse_errs)) {
        for (const std::string& err : parse_errs) {
            l.errors->push_back(file_path.string() + ":" + err);
        }
        return "";
    }

    std::string mod_id = alloc_module_id(l, preferred_id);
    l.path_to_id[key] = mod_id;
    l.loading.insert(key);

    LoadedModule mod;
    mod.id = mod_id;
    mod.filepath = key;
    mod.is_std = is_std_import;
    mod.ast = prog;

    for (const ImportDecl& imp : prog.imports) {
        bool target_is_std = false;
        fs::path target = resolve_import_path(l, key, imp, target_is_std);
        std::string target_id = load_one(l, target, imp.alias, target_is_std);
        if (!target_id.empty()) {
            mod.imports[imp.alias] = target_id;
        }
    }

    l.loading.erase(key);
    l.out->push_back(mod);
    return mod_id;
}

bool load_modules(const std::string& entry_path,
                  const std::string& std_dir,
                  const std::string& root_mod_id,
                  std::vector<LoadedModule>& out,
                  std::vector<std::string>& errors) {
    Loader l;
    l.std_dir = std_dir;
    l.out = &out;
    l.errors = &errors;

    load_one(l, fs::path(entry_path), root_mod_id, false);
    return errors.empty();
}
