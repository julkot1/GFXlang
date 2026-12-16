#pragma once

#include "ast.h"
#include "tokenizer.h"

#include <string>
#include <vector>

bool parse(const std::vector<Token>& tokens, Program& out, std::vector<std::string>& errors);
