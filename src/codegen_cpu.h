#pragma once

#include "ast.h"

#include <string>
#include <vector>

bool codegen_cpu(const Program& prog,
                 std::string& ir_out,
                 const std::string& obj_path,
                 std::vector<std::string>& errors);
