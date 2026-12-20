# Third-party notices

anjson's own source is licensed under the [MIT License](LICENSE).
Third-party components retain their own licences and terms; nothing in this
repository relicenses them.

This file is an inventory with pointers, not a substitute for a licence text.
The authoritative licence for any dependency is the one distributed with it.

## Development-only references (not distributed)

The following projects are used only during development to compare behaviour or
benchmark performance. No source code from them is vendored or distributed in
this repository; yyjson sources are supplied externally via `JSON_LIBS_DIR`.
The C benchmark controls under `tests/bench/json/` that include `yyjson.h` are
harnesses written for this project and are not built unless the user provides
a yyjson checkout.

| Component | Version used for validation | Location in workspace | Purpose | Licence |
| --- | --- | --- | --- | --- |
| yyjson | external source snapshot | `~/projects/anjson-refs/yyjson` (or `$JSON_LIBS_DIR/yyjson`) | Optional C comparison control in `tests/bench/bench_dom_parity.py` and `tests/bench/bench_json_dimensions.py` | MIT |

The harnesses fall back to skipping the C yyjson controls when the sources are
absent. The hand-written C controls (`bench_c_valid.c`, `bench_c_ops.c`) and
the source snippets in `tests/bench/json/` are part of this repository under
the MIT License.

## Interface-compatibility reference (no source distributed)

`compat/yyjson/yyjson.h` and `compat/yyjson/src/compat.anl` implement a
read/query subset whose function names, type constants, prototypes and semantics
follow yyjson 0.13.0 (Copyright (c) 2020 YaoYuan, MIT License,
<https://github.com/ibireme/yyjson>). The implementation is independent AnLang
code and the header is a hand-written subset; no yyjson source files are
vendored or distributed in this repository. See
[`compat/yyjson/README.md`](compat/yyjson/README.md) for the supported subset
and known differences.

## Build and test tooling

Not distributed with this repository:

| Tool | Used for | Licence |
| --- | --- | --- |
| AnLang / AnLangCode (`anlangc`, standard library, runtime archive) | Compiling and checking `.anl` sources and generated IR | MIT |
| LLVM / clang | Native code generation and C/C benchmark compilation | Apache-2.0 with LLVM exceptions / Apache-2.0 |
| GNU Make, GNU libc, binutils | Build and test scripts | GPL / LGPL |
| Rust / Cargo, Go | Optional cross-language benchmark rows | MIT / Apache-2.0 / BSD-3-Clause |
| Python 3 | Test harnesses and benchmark orchestration | PSF-2.0 |

## System libraries

The compiled test binaries link against the platform C library and math library
(`libc`, `libm`, `libdl`) and zlib where required by the AnLang runtime; these
are not redistributed here and their licences attach to the built binary and
your distribution.
