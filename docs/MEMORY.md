# GFXlang Memory Management

GFXlang is designed for real-time graphics applications with three memory-management constraints:

- **No tracing GC** — deterministic frame times, no stop-the-world pauses.
- **No pervasive manual `malloc`/`free`** — allocate in bulk or scoped lifetimes instead of freeing individual objects.
- **No borrow checker** — simple to write and simple to compile to LLVM IR.

---

## Overview

| Type | Status | Backing Storage | Use Case |
| :--- | :--- | :--- | :--- |
| `Array<T, N>` | Implemented | Stack / inline | Small compile-time fixed arrays (copied by value) |
| `Array<T>` | Implemented | View (`{ ptr, len }`) | Runtime-sized arrays, function parameters, arena allocations |
| `Arena` / `frame` | Implemented | Heap (chained blocks) | Bulk, scene, and per-frame scratch allocations |
| `MANUAL \| SCOPE \| FUNC \| CHAIN` | Planned | Defer / lifetime modes | Automatic cleanup policies for `Arena` and `Pool<T>` |
| `Pool<T>` + `Handle<T>` | Implemented | Heap (generational slot map) | Individual long-lived objects, entities, graphs |
| `Ref<T>` | Planned | Non-null pointer (`T*`) | Pass-by-reference mutation, single-object arena allocation |
| `Ptr<T>` | Planned | Nullable raw pointer (`T*`) | Low-level `extern fn` C FFI interop |

---

## 1. Unified Arrays (`Array<T, N>` & `Array<T>`) *(Implemented)*

GFXlang unifies fixed arrays and slices under a single `Array` type:

- **`Array<T, N>`** — compile-time fixed size `[N x T]`, stored inline on the stack (or inside a struct/global).
- **`Array<T>`** — runtime-sized view `{ ptr, len }` (`%gfx.Array`), cheap to pass around and mutate in place.

### Automatic Coercion (`Array<T, N>` → `Array<T>`)

Any fixed `Array<T, N>` or array literal `[1, 2, 3]` automatically coerces to `Array<T>` when passed to a function, assigned to an `Array<T>` variable/field, or uploaded via `Buffer<T>::from(...)`. When coercing a variable, the view points directly at that variable's storage (zero copy).

```gfx
fn sum(nums: Array<int>) -> int {
    let total: int = 0;
    for (let i: int = 0; i < len(nums); i = i + 1) {
        total = total + nums[i];
    }
    return total;
}

fn init() {
    let fixed: Array<int, 3> = [1, 2, 3];
    let dyn: Array<int> = level_arena::alloc<int>(100);

    let a = sum(fixed);      // Array<int, 3> coerces to Array<int>
    let b = sum([4, 5, 6]);  // literal coerces to Array<int>
    let c = sum(dyn);        // already Array<int>
}
```

> **Note on stack views:** An `Array<T>` initialized from a stack array or literal points to the current function's stack frame and must not be returned out of the function. To return an `Array<T>`, allocate it in an `Arena`.

---

## 2. Arenas (`Arena` & `frame`) *(Implemented)*

An `Arena` is a bump-pointer allocator backed by a linked list of heap blocks ([gfx_arena.c](file:///home/julian/dev/GFXlang/runtime/gfx_arena.c)). Individual allocations are never freed; instead, the whole arena is reset or freed at once.

### API

| Call | Description |
| :--- | :--- |
| `Arena::new()` | Create an arena with default initial block size (`65536` bytes / 64 KB) |
| `Arena::new(initial_bytes)` | Create an arena with a custom initial block size hint in bytes |
| `a::alloc<T>(count)` | Allocate `count` zero-initialized, properly aligned elements; returns `Array<T>` |
| `a::reset()` | Reset all block offsets to `0`, keeping allocated blocks for zero-syscall reuse |
| `a::free()` | Free all blocks back to the OS and null out the arena variable |
| `frame::alloc<T>(count)` | Allocate from the built-in per-frame arena (auto-reset after every `loop(dt)`) |
| `frame::reset()` | Manually reset the built-in frame arena |

### Growth & Safety

- If an allocation does not fit in the current block, `__gfxlang_arena_alloc` checks for an already-allocated `next` block (after a `reset()`) or allocates a new block of size `max(prev_cap * 2, size + align)`.
- Allocating from an uninitialized or freed `Arena` aborts with a clear error message instead of silently corrupting memory.
- `Buffer<T>::from(arr)` accepts arena-allocated `Array<T>` directly.

### Example

See [examples/arena.gfx](file:///home/julian/dev/GFXlang/examples/arena.gfx).

```gfx
let level_arena: Arena;
let mesh: Buffer<Vertex>;

fn init() {
    level_arena = Arena::new();
    let verts: Array<Vertex> = level_arena::alloc<Vertex>(3);
    verts[0] = Vertex { pos: vec3(-0.5, -0.5, 0.5), col: vec3(1.0, 0.0, 0.0) };
    verts[1] = Vertex { pos: vec3( 0.5, -0.5, 0.5), col: vec3(0.0, 1.0, 0.0) };
    verts[2] = Vertex { pos: vec3( 0.0,  0.5, 0.5), col: vec3(0.0, 0.0, 1.0) };

    mesh = Buffer<Vertex>::from(verts);
    level_arena::free();
}

fn loop(dt: float) {
    let scratch: Array<float> = frame::alloc<float>(64); // auto-reset after loop()
    scratch[0] = dt;
    draw TrianglePipeline(mesh);
}
```

### Self-Hosted Dynamic Containers

Growable containers can already be written in GFXlang on top of `Arena` + `Array<T>`:

```gfx
struct IntList {
    data: Array<int>,
    count: int,
    arena: Arena,
}

fn list_push(l: IntList, val: int) -> IntList {
    let data = l.data;
    if (l.count >= len(data)) {
        let a = l.arena;
        let grown = a::alloc<int>(len(data) * 2);
        for (let i: int = 0; i < l.count; i = i + 1) {
            grown[i] = data[i];
        }
        data = grown;
    }
    data[l.count] = val;
    return IntList { data: data, count: l.count + 1, arena: l.arena };
}
```

---

## 3. Lifetime / Defer Modes (`MANUAL | SCOPE | FUNC | CHAIN`) *(Planned)*

Both `Arena::new(...)` and `Pool<T>::new(...)` will accept an optional lifetime policy controlling when cleanup runs automatically:

```gfx
let a = Arena::new(MANUAL);         // or Arena::new()
let b = Arena::new(SCOPE);          // freed at end of current { ... } block
let c = Arena::new(FUNC);           // freed when current function returns
let d = Arena::new(CHAIN);          // freed when the CALLER function returns
let e = Arena::new(SCOPE, 1048576); // policy + custom initial byte capacity
```

### Modes

| Mode | Freed when | Mechanism | Best for |
| :--- | :--- | :--- | :--- |
| **`MANUAL`** *(default)* | User calls `::free()` | None | Globals, scenes/levels, explicit lifetimes |
| **`SCOPE`** | Current `{ ... }` block exits (or early `return`) | Compile-time scope stack in `codegen_cpu.cpp` | Temporary block/loop-iteration work |
| **`FUNC`** | Enclosing function returns | Runtime cleanup frame stack (current frame) | Function-wide temp allocations (even created inside `if`/`for`) |
| **`CHAIN`** | **Caller** function returns | Runtime cleanup frame stack (parent frame) | Helper functions returning heap-allocated `Array<T>` without taking an `Arena` parameter |

### `CHAIN` Example

```gfx
fn load_triangle() -> Array<Vertex> {
    let a = Arena::new(CHAIN); // lives until caller returns
    let verts = a::alloc<Vertex>(3);
    verts[0] = Vertex { pos: vec3(-0.5, -0.5, 0.5), col: vec3(1.0, 0.0, 0.0) };
    verts[1] = Vertex { pos: vec3( 0.5, -0.5, 0.5), col: vec3(0.0, 1.0, 0.0) };
    verts[2] = Vertex { pos: vec3( 0.0,  0.5, 0.5), col: vec3(0.0, 0.0, 1.0) };
    return verts;
}

fn init() {
    let verts = load_triangle(); // valid throughout init()
    mesh = Buffer<Vertex>::from(verts);
} // <-- `a` from load_triangle() is freed automatically here
```

### Runtime Architecture & Edge Cases

To support `FUNC` (including allocations inside loops) and `CHAIN` (including across separate modules / `.so` boundaries) without complex ABI changes:

1. **Runtime Cleanup Frame Stack (`runtime/gfx_defer.c`, ~50 lines of C):**
   - Maintains a stack of active function frames (`frames[depth]`) and a flat list of `{ void* ptr, void (*free_fn)(void*) }` entries per frame.
   - Functions push a frame marker on entry (`__gfxlang_defer_enter`) and free all entries in that frame before every `return` (`__gfxlang_defer_exit`).
   - `FUNC` registers into `frames[depth - 1]` (current function).
   - `CHAIN` registers into `frames[depth - 2]` (caller function).
2. **`SCOPE` stays pure compile-time:**
   - Emits `::free()` directly at the end of `{ ... }` and before `return`, with zero runtime stack traffic.
3. **Double-free safety:**
   - Calling `a::free()` manually before scope/function exit cancels/clears the entry and nulls the variable, so the deferred cleanup is a safe no-op.
4. **Top-level fallback:**
   - If `CHAIN` is used inside `init()` or `loop()` where `depth < 2` (called from C `main()`), it safely falls back to `FUNC` (frees when `init()`/`loop()` returns).
5. **Known `CHAIN` rules:**
   - `CHAIN` extends lifetime by **one** call frame only (to the immediate caller). If data needs to travel multiple frames up, pass an `Arena` parameter from the owner.
   - Avoid calling a `CHAIN`-allocating helper inside a tight loop if the caller is long-lived—memory won't be reclaimed until the caller returns.

---

## 4. Pools & Generational Handles (`Pool<T>` + `Handle<T>`) *(Implemented)*

Arenas excel at bulk lifetimes; **`Pool<T>`** handles individual objects of type `T` that are created and destroyed in arbitrary order (entities, lights, meshes, scene-graph nodes).

### Design

- Internally a type-erased contiguous slot map ([gfx_pool.c](file:///home/julian/Desktop/GFXlang/runtime/gfx_pool.c)):
  - `data[]`: contiguous array of `T` (cache-friendly storage)
  - `gen[]`: `uint32_t` generation counter per slot (starts at `1`; `0` is reserved for `null` / uninitialized handles)
  - `alive[]`: liveness flags
  - `free_list[]`: recycled slot indices
- Inserting returns a **`Handle<T>`** (`{ index: i32, gen: i32 }`) rather than a raw pointer:
  - **Use-after-free safe:** Removing an item increments `gen[index]`; stale handles fail generation checks cleanly.
  - **Resize safe:** Reallocating the pool's backing array never invalidates existing handles.
  - **Graphs & cycles:** Structs can hold `Handle<Node>` freely without reference cycles or a borrow checker.
  - **Matches GPU handles:** Mirrors `Buffer<T>`'s handle model.

### API

| Call / Op | Description |
| :--- | :--- |
| `Pool<T>::new()` / `Pool<T>::new(cap)` | Create a pool with default (`64`) or custom initial slot capacity (`MANUAL` policy also accepted) |
| `p::add(val)` | Insert `val` into an available slot; returns `Handle<T>` |
| `p[h]` / `p::get(h)` | Read element `T` by handle (aborts on stale or `null` handle) |
| `p[h] = val` / `p::set(h, val)` | Overwrite element `T` in place by handle (aborts on stale or `null` handle) |
| `p::remove(h)` | Remove element if `h` is alive (increments slot generation; returns `bool`) |
| `p::valid(h)` | Return `true` if `h` refers to a currently alive element with matching generation |
| `len(p)` | Return current count of alive elements in `p` |
| `p::reset()` | Clear all live elements, bump their generations to invalidate old handles, and keep capacity |
| `p::free()` | Free backing memory back to the OS and null out the pool variable |
| `h1 == h2`, `h == null` | Compare handles (or check against `null`), plus read-only `h.index` and `h.gen` fields |

### Example

See [examples/pool.gfx](file:///home/julian/Desktop/GFXlang/examples/pool.gfx).

```gfx
struct Enemy {
    pos: vec3,
    hp: float,
    target: Handle<Enemy>,
}

let enemies: Pool<Enemy>;

fn init() {
    enemies = Pool<Enemy>::new(MANUAL);

    let boss = enemies::add(Enemy { pos: vec3(0.0, 0.0, 0.0), hp: 100.0, target: null });
    let grunt = enemies::add(Enemy { pos: vec3(2.0, 0.0, 0.0), hp: 20.0, target: boss });

    enemies::remove(boss);

    if (enemies::valid(enemies[grunt].target)) {
        // skipped safely — boss was removed
    }

    enemies::free();
}
```

---

## 5. References & Raw Pointers (`Ref<T>` & `Ptr<T>`) *(Planned)*

### `Ref<T>` (Non-null reference)

- Lowered to `ptr` (tagged with element type `T` in codegen).
- Auto-dereferences on field access and assignment (`r.count = r.count + 1`).
- Primary uses:
  - Pass-by-reference parameters: `fn list_push(l: Ref<IntList>, val: int)` (mutates in place without returning a copy).
  - Single-object arena allocation: `let p: Ref<Player> = level_arena::alloc_one<Player>()`.

### `Ptr<T>` (Nullable raw pointer)

- Explicit nullable pointer (`null` allowed) for low-level `extern fn` C interoperability (e.g. file handles, C library structs, `void*` callbacks).

---

## 6. Implementation Roadmap

1. **Done:** `Arena`, built-in `frame` arena, unified `Array<T>` / `Array<T, N>` with coercion, `Buffer<T>::from(Array<T>)`, and `Pool<T>` + `Handle<T>` (`runtime/gfx_pool.c`).
2. **Next — Defer / Lifetime Modes:** Add `runtime/gfx_defer.c` + `MANUAL | SCOPE | FUNC | CHAIN` support to `Arena::new(...)` and `Pool<T>::new(...)`.
3. **Field Assignment + `Ref<T>` + `Ptr<T>`:** Add `a.b = x` and `a.arr[i] = x` statements in `parser.cpp`/`codegen_cpu.cpp`, then `Ref<T>` and `Ptr<T>`.
