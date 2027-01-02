#pragma once

#include "loader.h"

#include <cstdint>
#include <string>
#include <vector>

struct CompiledPipeline {
    std::string name;
    std::string vert_ll;
    std::string frag_ll;
    std::vector<uint8_t> vert_spv;
    std::vector<uint8_t> frag_spv;
};

bool codegen_program(const std::vector<LoadedModule>& modules,
                     std::string& ir_out,
                     std::vector<CompiledPipeline>& pipelines_out,
                     const std::string& obj_path,
                     std::vector<std::string>& errors,
                     bool no_gfx);
