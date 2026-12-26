cmake_minimum_required(VERSION 3.20)

project(GFXlang VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(LLVM REQUIRED CONFIG)

message(STATUS "Found LLVM ${LLVM_PACKAGE_VERSION}")
message(STATUS "Using LLVMConfig.cmake in: ${LLVM_DIR}")

if(NOT "SPIRV" IN_LIST LLVM_TARGETS_TO_BUILD)
    message(FATAL_ERROR "LLVM was built without the SPIRV target. Install/build LLVM with SPIRV enabled.")
endif()

add_executable(gfxc
    src/main.cpp
    src/tokenizer.cpp
    src/ast.cpp
    src/parser.cpp
    src/loader.cpp
    src/codegen_cpu/cpu_types.cpp
    src/codegen_cpu/cpu_builtins.cpp
    src/codegen_cpu/cpu_expr.cpp
    src/codegen_cpu/cpu_stmt.cpp
    src/codegen_cpu/cpu_module.cpp
    src/types.h
)

target_include_directories(gfxc PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_include_directories(gfxc SYSTEM PRIVATE
    ${LLVM_INCLUDE_DIRS}
)

separate_arguments(LLVM_DEFINITIONS_LIST NATIVE_COMMAND ${LLVM_DEFINITIONS})
target_compile_definitions(gfxc PRIVATE ${LLVM_DEFINITIONS_LIST})

if(MSVC)
    target_compile_options(gfxc PRIVATE /W4)
else()
    target_compile_options(gfxc PRIVATE -Wall -Wextra -Wpedantic)
    if(NOT LLVM_ENABLE_RTTI)
        target_compile_options(gfxc PRIVATE -fno-rtti)
    endif()
endif()

if(LLVM_LINK_LLVM_DYLIB)
    target_link_libraries(gfxc PRIVATE LLVM)
else()
    llvm_map_components_to_libnames(LLVM_LIBS
        core
        support
        irreader
        passes
        target
        native
        SPIRV
    )
    target_link_libraries(gfxc PRIVATE ${LLVM_LIBS})
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(X11 REQUIRED IMPORTED_TARGET x11)
pkg_check_modules(EPOXY REQUIRED IMPORTED_TARGET epoxy)

add_library(gfx_runtime STATIC
    runtime/gfx_runtime.c
    runtime/gfx_arena.c
    runtime/gfx_pool.c
    runtime/gfx_string.c
    runtime/opengl/opengl.c
    runtime/opengl/x11/x11.c
)
target_include_directories(gfx_runtime PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/runtime
    ${CMAKE_CURRENT_SOURCE_DIR}/runtime/opengl
)
if(MSVC)
    target_compile_options(gfx_runtime PRIVATE /W4)
else()
    target_compile_options(gfx_runtime PRIVATE -Wall -Wextra -Wpedantic)
endif()
target_link_libraries(gfx_runtime PUBLIC
    PkgConfig::X11
    PkgConfig::EPOXY
)

add_dependencies(gfxc gfx_runtime)
target_compile_definitions(gfxc PRIVATE
    GFXC_RUNTIME_LIB="$<TARGET_FILE:gfx_runtime>"
    GFXC_STD_DIR="${CMAKE_CURRENT_SOURCE_DIR}/std"
    GFXC_STD_LIB="${CMAKE_CURRENT_BINARY_DIR}/libgfx_std.so"
    GFXC_STD_LIB_DIR="${CMAKE_CURRENT_BINARY_DIR}"
)

# Precompile std/*.gfx modules into libgfx_std.so
set(GFX_STD_MODULES io str)
set(GFX_STD_OBJS "")
foreach(MOD ${GFX_STD_MODULES})
    set(STD_OBJ "${CMAKE_CURRENT_BINARY_DIR}/std_${MOD}.o")
    add_custom_command(
        OUTPUT "${STD_OBJ}"
        COMMAND $<TARGET_FILE:gfxc> -c --module ${MOD} "${CMAKE_CURRENT_SOURCE_DIR}/std/${MOD}.gfx" -o "${STD_OBJ}"
        DEPENDS gfxc "${CMAKE_CURRENT_SOURCE_DIR}/std/${MOD}.gfx"
        COMMENT "Compiling std::${MOD}"
    )
    list(APPEND GFX_STD_OBJS "${STD_OBJ}")
endforeach()

set(GFX_STD_SO "${CMAKE_CURRENT_BINARY_DIR}/libgfx_std.so")
add_custom_command(
    OUTPUT "${GFX_STD_SO}"
    COMMAND ${CMAKE_C_COMPILER} -shared ${GFX_STD_OBJS} -o "${GFX_STD_SO}"
    DEPENDS ${GFX_STD_OBJS}
    COMMENT "Linking libgfx_std.so"
)
add_custom_target(gfx_std ALL DEPENDS "${GFX_STD_SO}")
