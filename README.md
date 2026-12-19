# GFXlang

**GFXlang** (`gfxc`, `.gfx` files) is a single-source heterogeneous graphics language for writing CPU application logic, declarative graphics pipelines, and GPU shaders in one file.

The compiler performs a Host/Device split and compiles Ahead-Of-Time (AOT) into a standalone native executable via LLVM, eliminating duplicated vertex structs and graphics API boilerplate.

## Example

```gfx
struct Vertex {
    pos: vec3,
    col: vec3,
}

pipeline LitCube {
    input v: Vertex;

    fn vertex -> (vec4, vec3) {
        return (vec4(v.pos, 1.0), v.col);
    }

    fn fragment(col: vec3) -> vec4 {
        return vec4(col, 1.0);
    }
}

let cube_mesh : Buffer<Vertex>;

fn init() {
    window(1280, 720, "GFXlang");
    cube_mesh = Buffer<Vertex>::from([
        Vertex { pos: vec3(-0.5, -0.5, 0.5), col: vec3(1.0, 0.0, 0.0) },
        Vertex { pos: vec3( 0.5, -0.5, 0.5), col: vec3(0.0, 1.0, 0.0) },
        Vertex { pos: vec3( 0.5,  0.5, 0.5), col: vec3(0.0, 0.0, 1.0) },
    ]);
}

fn loop(dt: float) {
    clear(vec4(0.08, 0.09, 0.11, 1.0));
    draw LitCube(cube_mesh);
}
```

## Architecture & Tech Stack

| Layer | Technology | Role |
| :--- | :--- | :--- |
| Compiler (`gfxc`) | C++20 | Hand-written tokenizer, recursive-descent parser, AST, and codegen |
| CPU Backend | LLVM (`IRBuilder` + `TargetMachine`) | Compiles structs, globals, `init`, and `loop` to native `.o` |
| GPU Backend | LLVM (`SPIRV` target) | Compiles `pipeline` shader stages to SPIR-V bytecode *(in progress)* |
| Runtime (`libgfx_runtime.a`) | C11 + OpenGL 4.6 DSA + X11/GLX + libepoxy | Thin C runtime for windowing, frame loop, buffers, and draw calls |
| Build System | CMake + Ninja | Builds `gfxc` and `libgfx_runtime.a` |

## Requirements (Linux)

- C++20 / C11 compiler (`g++` or `clang++`)
- CMake >= 3.20 and Ninja
- LLVM built with the `SPIRV` target enabled
- `libX11` and `libepoxy` (`pkg-config` modules `x11`, `epoxy`)

## Build & Run

```bash
# Build the compiler and runtime
./build.sh              # debug (default), or: ./build.sh release / ./build.sh clean

# Compile a .gfx file into a standalone native executable
./build/gfxc examples/example.gfx -o app

# Run it
./app
```
