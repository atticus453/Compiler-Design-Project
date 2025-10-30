# C → RISC-V Mini Compiler

A small educational compiler that takes a subset of C, builds an Abstract Syntax Tree (AST) with byacc/flex, and emits RISC-V assembly.

The pipeline is: Lexer (flex) → Parser (byacc) → AST (C++17) → Codegen (RISC‑V).


## Features at a glance

- Lexer via flex with C keywords, literals, operators, and comments.
- Parser via byacc generating a structured AST:
  - Declarations: scalar, pointers, arrays with optional initializers.
  - Functions: prototypes and definitions with parameter lists.
  - Statements: block, expression, if/else, switch/case/default, while, do-while, for, return, break, continue.
  - Expressions: assignment, logical/bitwise/relational/shift/arithmetic, prefix/postfix (++/--, &, *, +, -, ~, !), cast, function call, array subscript.
- AST nodes (`Node`) with tags (NOTAG/SDEC/ADEC/FDEC/FDEF/EXPR/STMT), children array, and helpful `set(...)` helpers.
- RISC‑V codegen:
  - Function prologue/epilogue and a simple stack frame per function.
  - Local variable and parameter slots with `s0` (frame pointer)–relative addressing.
  - Simple register management for expression evaluation.
  - Constant folding for many pure-constant expressions and basic pointer-deref cases.
  - Arrays lowered to pointer arithmetic: `a[i]` → `*(a + i)`.
  - Control-flow labels for loops/if/switch with proper break/continue.


## Repository layout

- `scanner.l` — Flex lexer definitions and tokenization rules.
- `parser.y` — byacc grammar, precedence, and AST construction actions. At the end of parsing, triggers code generation.
- `yystype.h/.cpp` — AST node definitions, helpers, and pretty-print utilities.
- `code.h/.c` — RISC‑V code generator (C++17): stack frame layout, expression/statement lowering, and emission helpers.
- `Makefile` — Build pipeline: byacc → flex → C++ objects → `codegen` executable.
- `commands.txt` — Example external commands for running under the RISC‑V Spike simulator (requires external toolchain and support files not included here).


## Build requirements

- Linux environment (tested assumptions).
- Tools:
  - byacc (YACC-compatible parser generator)
  - flex
  - g++ with C++17 support
- Optional for running on RISC‑V:
  - RISC‑V GNU toolchain: `riscv64-unknown-elf-gcc`
  - Spike simulator and proxy kernel: `spike`, `pk`
  - A small C driver (e.g., `Spike/assembly/main.c`) to call the emitted functions (not included in this repo).


## Quick start

Build the compiler:

```bash
make clean
make
```

Generate RISC‑V assembly from a C file (stdin → `codegen.S`):

```bash
./codegen < your_program.c
```

Link and run on Spike (requires external toolchain and driver; paths are examples):

```bash
# Link your generated assembly with a small driver that calls your function(s)
riscv64-unknown-elf-gcc Spike/assembly/main.c codegen.S -o m.out
spike pk m.out
```

Notes:
- The parser currently writes output to `codegen.S`. The `Makefile`’s `clean` rule removes `output.s`, which doesn’t match. If you prefer `output.s`, either:
  - change `init_code_generator("codegen.S")` in `parser.y` to `output.s`, or
  - update your run commands to use `codegen.S` consistently.


## Language subset and semantics

- Declarations: `int`, `char`, `float`, `double`, `void`, `long`, `short`, `signed`, `unsigned`, `const`, with pointers (`*`) and arrays (`[]`). Initializers support `= expr` and `{ ... }` lists.
- Functions: prototypes and definitions with zero or more parameters (parser supports lists; codegen currently passes up to two args via a0/a1; extend for more via a2..a7 or stack).
- Statements: `{}`, expression statements, `if/else`, `switch/case/default` (cases may be empty), `while`, `do/while`, `for(init; cond; iter)`, `return`, `break`, `continue`.
- Expressions: assignment `=`, logic `&& || !`, bitwise `& | ^ ~`, relational and equality, shifts `<< >>`, arithmetic `+ - * / %`, prefix (`++ -- & * + - ~ !`), postfix (`++ --`), cast `(type)expr`, calls `f(...)`, array `a[i]` (lowered).
- Literals: integers (32‑bit wrap modeled), floats, char, string, and `NULL` (treated as integer 0). Macros HIGH/LOW may be defined externally; lexer maps them or you can pass `-DHIGH=1 -DLOW=0` when compiling C for golden references.


## Code generation details

- Stack frame:
  - Saves `ra` and `s0` at the top of the frame; `s0` points to caller’s `sp` (frame-top convention).
  - Locals get negative offsets from `s0`. Arrays reserve `len * 4` bytes (assumes 4-byte int elements). Scalars reserve 8 bytes by default.
  - Parameters are assigned indices (0→a0, 1→a1) and also get local slots; entry code stores a0/a1 into their slots.
- Loads/stores:
  - Variable load uses `ld reg, off(s0)`; stores often use `sw` for expressions/arrays (see Caveats below).
  - Address-of `&x`: `addi reg, s0, off(x)`.
  - Deref `*p`: compute address, then `lw reg, 0(reg)`.
- Expressions:
  - Constant folding for many pure-constant subtrees; handling of `*p` when `p` targets a known-constant variable.
  - Binary ops use `add/sub/mul/div/rem`, comparisons with `slt/seqz/snez/xori` combinations.
  - Short function calls: arguments loaded right-to-left into a0, a1; then `call f`.
  - Array indexing: `a[i]` → `base(s0) + (i<<2)`; deref with `lw`/store with `sw`.
- Control flow: structured labels for loops and if/else; correct handling of nested `break`/`continue` via label stacks.


## Caveats and consistency notes

- 32-bit vs 64-bit width: loads sometimes use `ld` (64‑bit) and stores use `sw` (32‑bit). Decide on a consistent integer width (RV64 or RV32 semantics) and unify:
  - RV64 integers: prefer `ld/sd`, or pair `lw/sw` with `addw/subw/...` for 32‑bit arithmetic.
- Arguments > 2: only a0/a1 implemented; extend for a2..a7 and stack spill per RISC‑V ABI.
- Type sizes: arrays assume 4‑byte `int`. If you support `char/float/double`, adjust element sizes and select `lb/lw/ld` and `sb/sw/sd` appropriately.
- External run environment (`Spike/assembly/main.c`, Spike/pk, toolchain) isn’t part of this repo; adapt paths in `commands.txt` to your setup.


## Developing and debugging

- Generate parser/lexer artifacts only:

```bash
make yacc-only   # y.tab.c, y.tab.h
make scanner     # lex.yy.c
```

- Inspect shift/reduce conflicts:

```bash
make conflict    # produces y.output
```

- AST debugging:
  - `yystype.cpp` has utilities for XML-like prints (currently not invoked in the default flow).
  - `code.c` contains an internal `dump(...)` helper; there are commented debug prints you can enable around function generation.


## Example usage patterns

- Just emit assembly for inspection:

```bash
./codegen < examples/your_case.c   # produces codegen.S
```

- Run under Spike (requires toolchain + driver):

```bash
riscv64-unknown-elf-gcc Spike/assembly/main.c codegen.S -o m.out
spike pk m.out
```


## Roadmap ideas

- Unify 32/64-bit data width and instruction selection.
- Implement full argument passing (a0..a7) and stack-based extras.
- Type-aware codegen for `char/float/double`, alignment, and correct load/store sizes.
- More aggressive constant folding and dead-code elimination.
- Better register allocation and spill handling.
- Enhanced error reporting in parser/lexer with source locations.


## Acknowledgements

- Built with flex and byacc.
- Targets RISC‑V; can be experimented with Spike.

---
If you need, I can switch the output filename to `output.s` in the sources and align the Makefile/commands accordingly, or add a minimal driver and example to run end-to-end under Spike.
