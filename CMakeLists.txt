cmake_minimum_required(VERSION 3.20)

project(GFXlang VERSION 0.1.0 LANGUAGES C CXX)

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
