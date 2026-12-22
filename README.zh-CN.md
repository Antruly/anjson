<div align="center">

# anjson

### 用纯 AnLang 实现的 JSON 校验器、SIMD DOM 解析器与写入器

**严格 RFC 8259 校验、零拷贝迭代式 DOM 查询、RFC 6901 JSON Pointer 助手与紧凑写入器 —— 纯 AnLang 实现，无 C 依赖。**

[![MIT License](https://img.shields.io/badge/license-MIT-f4c430?style=flat-square)](LICENSE)
[![CI](https://github.com/Antruly/anjson/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/Antruly/anjson/actions/workflows/ci.yml)
[![AnLang](https://img.shields.io/badge/AnLang-1-22d3ee?style=flat-square)](https://github.com/Antruly/AnLang)
[![Status](https://img.shields.io/badge/status-pre--1.0%20%C2%B7%20in%20development-orange?style=flat-square)](#当前状态)

[English](README.md) · **简体中文**

[概述](#概述) · [快速开始](#快速开始) · [API](#api) · [基准测试](#基准测试) · [文档](#文档)

</div>

> [!NOTE]
> anjson 是 AnLang 标准库所用 JSON DOM、校验器与写入器的独立源码仓库。AnLang 标准库
> 在 `lib/vendor/anjson/` 打包 `src/anjson.anl`，并通过 `std.json` 以完全相同的函数
> 签名对外提供。anjson 只做 JSON 解析、校验、查询、转义与格式化，不包含传输层或
> schema 系统。

## 概述

anjson 在单个无依赖 AnLang 模块 `src/anjson.anl` 中实现了完整的严格 JSON 处理管线：

- **严格校验**：单遍迭代式校验器，无递归深度限制；校验 UTF-8、`\uXXXX` 与代理对、
  控制字节、数字语法与范围（`1e999`、`NaN`、前导零等）。
- **DOM 解析**：`parse_result` 构建 4×u32 节点 arena 与 12×u32 句柄头，输入字符串经
  `str.pin` 固定而不复制，转义字符串按需写入 scratch 向量，每句柄带 8 槽路径缓存；
  支持任意嵌套深度，并在重复 parse/free 时复用句柄内存。
- **SIMD 扫描**：16 字节 `simd.*` 分块识别字符串特殊字节、转义、引号与控制字节，
  尾部与短输入走标量路径。
- **类型化查询**：`path_type`、`path_len` 与 `path_u64/i64/f64/bool/string` 按 `/`
  分段遍历，并显式返回 fallback；`value_type` 返回根类型。
- **写入与格式化**：`escape`、`quote`、`unescape_or`、`minify_or`、`pretty_or` 使用
  紧凑 `bytes.*` 缓冲与 SIMD 分块扫描；无空白的 `minify_or` 直接返回原串。
- **读取模式（C ABI）**：`anjson_parse_ex` 支持与 yyjson 位布局一致的 flags
  0..14（INSITU、STOP_WHEN_DONE、尾随逗号、注释、inf/nan、NUMBER_AS_RAW、非法
  Unicode、BIGNUM_AS_RAW、BOM、扩展数字/转义/空白、单引号字符串、无引号 key、
  未转义控制字符与复合 JSON5 flags）；`anjson_parse_insitu` 原地解析可写输入
  （字符串 NUL 终止、原地反转义，与 yyjson INSITU 语义一致）；
  `anjson_pool_init/parse/reset/free/used` 使用调用方固定 arena，free 为 O(1)；
  `anjson_path_raw` 读取 raw 数字 token。详见 [`docs/C_API.md`](docs/C_API.md)。
  可变 DOM、DOM writer 与 allocator 回调尚未实现。
- **原生 C JSON builder/写入器**：`src/builder.anl` 提供流式紧凑 JSON 构建器
  （C ABI 的 `anjson_builder_*`）：对象/数组、转义键/字符串（嵌入 NUL、`\u00XX`/短
  转义）、完整 64 位整数、与 yyjson 一致的有限浮点格式、粘性状态错误、可复用 reset
  缓冲，以及零拷贝 `data()`/`len()` 或 `write_into()` 输出。见
  [`docs/JSON_BUILDER.md`](docs/JSON_BUILDER.md)。
- **解析 DOM / 可变 DOM 写入器**：`src/writer.anl`、`src/mutable.anl` 与 C ABI
  提供 `anjson_doc_write`（解析 DOM 转 JSON，支持 yyjson 0.13.0 flags：紧凑、
  2/4 空格/tab 缩进、Unicode/斜杠转义、小写十六进制、结尾换行、inf/nan 处理）
  及可变 DOM（`anjson_mut_*`：对象/数组、构造、查询/put/add/remove/insert/set、
  深拷贝、`anjson_mut_parse` 与 `anjson_mut_write`）。可变节点采用 80 字节紧凑
  记录与 6 个内联子槽，解析输入缓冲区同时作为未转义字符串的共享 arena 前缀，
  可变字符串输出以 SIMD 分块扫描转义字符。与 `yyjson_write` /
  `yyjson_mut_write` 的字节一致性已在标准与证据语料、随机小数与浮点边界上校验；
  见 [`docs/C_API.md`](docs/C_API.md)。
- **JSON Pointer**：`pointer_escape`、`pointer_unescape_or`、`pointer_join_or`
  实现 RFC 6901 令牌处理与严格 fallback 语义。C ABI 另提供只读 DOM 访问
  （`anjson_doc_root`、`anjson_obj_getn`、`anjson_arr_get`、类型化 getter、字符串
  复制）、栈上对象/数组迭代器与 RFC 6901 `anjson_ptr_get`（带每文档指针/查找缓存），
  见 [`docs/C_API.md`](docs/C_API.md)。
- **语义一致性门禁**：`tests/json_native_parity.py` 对完整 113 用例、2000/10000 层
  嵌套、1000 次 parse/free 复用（含 ASan 泄漏检查）逐字节比较原生二进制与参考解释器。

## 快速开始

要求：AnLang 工具链（`anlangc` 与标准库）。Makefile 默认使用本机工作区快照，
可覆盖：

```sh
make check                 # 静态检查库、C ABI 包装层与基准 harness
make build                 # 构建 smoke 程序
make lib                   # 构建 C ABI 动态库（build/libanjson.so）
make capi-test             # 运行 C ABI 的 ctypes 与 C11 smoke 测试
make builder-test          # 运行 JSON builder 的 ctypes 与 C11 smoke 测试
make doc-writer-test       # 运行解析 DOM 写入器 ctypes/C11 smoke 与语料字节 parity
make mutable-test          # 运行可变 DOM ctypes/C11 smoke 测试
make mutable-diff-test     # 运行可变 DOM 对 yyjson 的差分输出测试
make read-modes-test       # 运行 INSITU/pool/flags 的 ctypes 与 C11 smoke 测试
make yyjson-compat         # 构建 yyjson 兼容子集动态库（build/libanjson_yyjson.so）
make yyjson-compat-test    # 运行 yyjson 兼容子集 C11 smoke 与符号检查
make test                  # check/build + parity（113 用例）+ smoke + C API/builder/writer/mutable/read-modes/JSONTestSuite/fuzz 测试
make bench                 # DOM/校验/查询/写入基准（yyjson 可选）
make bench-cabi            # C ABI / FFI 开销基准（重建 lib；不加入 CI）
make bench-json-builder    # HttpArena /json builder 基准对比 yyjson（docs/JSON_BUILDER.md）
make bench-yyjson-compat   # 同一 C 程序对比真 yyjson（需 yyjson 源码）
make bench-corpora         # 标准语料 + 公平性配置矩阵（docs/VALIDATION.md）
make json-testsuite-test   # JSONTestSuite 318 文件 + 深嵌套（可选套件数据）
make fuzz-json             # 差分 fuzz smoke（可选；ASan 需放宽 ulimit -v）
```

工具链覆盖：

```make
ANLANGC ?= /home/zwy/projects/anjson-refs/toolchain/anlangc
ANLANG_STD ?= /home/zwy/projects/anjson-refs/toolchain/std
CC ?= clang
JSON_LIBS_DIR ?= /home/zwy/projects/anjson-refs
```

工具链目录需包含 `anlangc`、`std/`，以及原生构建（使用 `str.parse_f64_or`）所需的
`anlangc` 同目录 `libanlangrt.a`。

最小程序：

```anl
(anl 1
  (module example)
  (import "../src/anjson.anl"
    (only parse_result free_handle path_u64 path_string valid quote))
  (fn main (params) (ret u32) (effects io alloc)
    (let doc (call parse_result "{\"a\":42,\"b\":\"hi\"}"))
    (let h (match doc (ok d) d (err o) (const i64 0)))
    (println (call path_u64 h "a" (const u64 0)))
    (println (call path_string h "b" "none"))
    (println (call quote "a\"b"))
    (call free_handle h)
    (return (const u32 0))))
```

## API

`src/anjson.anl` 声明 `(module anjson)`。主要 API：

- **写入/校验**：`escape`、`quote`、`unescape_or`、`u64_literal`、`i64_literal`、
  `bool_literal`、`null_literal`、`validate`、`valid`、`minify_or`、`pretty_or`。
- **DOM**：`parse_result -> doc_result`、`free_handle`、`value_type`、`path_type`、
  `path_len`、`path_u64/i64/f64/bool/string`，以及 yyjson 兼容 C 子集使用的
  `node_*` 节点级访问器。
- **JSON Pointer（RFC 6901）**：`pointer_escape`、`pointer_unescape_or`、
  `pointer_join_or`。

`doc_result` 是包含 `ok(handle i64)` 与 `err(offset i64)` 的枚举。原 `std.json` 模块
导出的全部 90 个声明均以相同名称和签名保留；完整导出列表与语义见
[`docs/API.md`](docs/API.md)，可执行示例见 `tests/`。

## C ABI / 其他语言调用

`make lib` 使用 `anlangc build --shared` 构建 `build/libanjson.so`。
`src/capi.anl`（`(module anjson.capi)`）导出 139 个公开 C 符号（解析/查询/读取模式/校验/
minify、builder、写入器、可变 DOM、DOM 访问/迭代与 Pointer；另有 3 个内部
`anjson__*` 辅助符号供头文件内联路径使用），声明见
[`include/anjson.h`](include/anjson.h)，完整参考见
[`docs/C_API.md`](docs/C_API.md)，builder 与 HttpArena 基准见
[`docs/JSON_BUILDER.md`](docs/JSON_BUILDER.md)。工具链需包含 `build --shared` 与原始内存桥接
原语（`bytes.new_from_raw`、`bytes.copy_to_raw`、`bytes.append_raw`），当前由
AnLang 的 `feat/c-abi-shared` 分支提供。

```sh
make lib
cc -std=c11 -O2 -Iinclude app.c -Lbuild -lanjson -Wl,-rpath,'$ORIGIN' -o app
./app
make capi-test
```

最小 C 示例：

```c
#include "anjson.h"
#include <stdio.h>
#include <string.h>

int main(void) {
    const char *json = "{\"a\":42,\"b\":\"hi\"}";
    size_t err = 0;
    int64_t doc = anjson_parse((const uint8_t *)json, strlen(json), &err);
    if (doc <= 0) return 1;
    printf("a=%llu\n", (unsigned long long)anjson_path_u64(
        doc, (const uint8_t *)"a", 1, 0));
    uint8_t buf[16];
    size_t n = 0;
    if (anjson_path_string(doc, (const uint8_t *)"b", 1, buf, sizeof(buf), &n) == ANJSON_OK)
        printf("b=%.*s\n", (int)n, (char *)buf);
    anjson_free(doc);
    return 0;
}
```

最小 Python `ctypes` 示例：

```python
import ctypes
lib = ctypes.CDLL("build/libanjson.so")
lib.anjson_parse.argtypes = [ctypes.c_void_p, ctypes.c_size_t,
                             ctypes.POINTER(ctypes.c_size_t)]
lib.anjson_parse.restype = ctypes.c_int64
lib.anjson_path_string.argtypes = [ctypes.c_int64, ctypes.c_void_p,
                                   ctypes.c_size_t, ctypes.c_void_p,
                                   ctypes.c_size_t,
                                   ctypes.POINTER(ctypes.c_size_t)]
lib.anjson_path_string.restype = ctypes.c_int64
lib.anjson_free.argtypes = [ctypes.c_int64]

data = b'{"a":42,"b":"hi\n"}'
err = ctypes.c_size_t(0)
doc = lib.anjson_parse(data, len(data), ctypes.byref(err))
assert doc > 0 and err.value == 0
out = (ctypes.c_ubyte * 16)()
n = ctypes.c_size_t(0)
assert lib.anjson_path_string(doc, b"b", 1, out, 16, ctypes.byref(n)) == 0
assert bytes(out[:n.value]) == b"hi\n"
lib.anjson_free(doc)
```

所有权与缓冲语义：`anjson_parse` 返回不透明句柄（`> 0`），同时拥有 DOM 与输入的
私有副本；用 `anjson_free` 释放一次（`<= 0` 无操作）。输入缓冲会被复制，调用返回后
可立即复用。`anjson_path_string` 与 `anjson_minify` 写入调用方缓冲：成功时
`*out_len` 为字节数（不含可选的结尾 NUL）；仅当 `out != NULL` 且 `cap >= len + 1`
时写入 NUL；`ANJSON_ERR_BUFFER_TOO_SMALL`（-5）不修改 `out`，并把 `*out_len` 设为
所需长度；`out == NULL, cap == 0` 用于查询长度。原生 builder（`anjson_builder_new`/
`reset`/`free`、`begin_object`/`end_object`、`begin_array`/`end_array`、`key`、
`add_null/bool/i64/u64/f64/string`、`key_*` 组合便捷调用、`data`/`len`/`complete`/
`error`/`write_into`）向可复用缓冲直接追加紧凑 JSON；builder 错误保持粘性直到 reset，
NaN/Infinity 返回 `ANJSON_ERR_NONFINITE`（-7）。

限制：AnLang `string` 不能出现在 `(export c)` 签名中，因此字符串统一按
`(pointer, length)` 字节缓冲传递；句柄为单线程对象，运行时内部没有锁，多线程同时
调用时需外部同步；当前产物仅支持 Linux ELF x86-64。完整 API 表、错误码/类型码与
示例见 [`docs/C_API.md`](docs/C_API.md)。

### yyjson 兼容子集

[`compat/yyjson/yyjson.h`](compat/yyjson/yyjson.h) 与
`build/libanjson_yyjson.so`（`make yyjson-compat`）提供 yyjson 0.13.0 常用的
读/查询源码级兼容子集：33 个导出 C 符号（`yyjson_read` 仅接受
`YYJSON_READ_NOFLAG`、文档/根、对象/数组查询与长度、类型谓词、标量 getter、字符串
相等）。`yyjson_doc`/`yyjson_val` 为不透明类型；非 0 flag、迭代器、可变文档/写入器/
JSON Pointer、allocator 钩子与直接字段访问均不在 v0 范围内。`yyjson_get_str`
首次访问时为每个值惰性缓存 NUL 结尾副本，节点指针为文档持有的 proxy。

```sh
make yyjson-compat-test
cc -std=c11 -O2 -Icompat/yyjson app.c -Lbuild -lanjson_yyjson \
   -Wl,-rpath,'$ORIGIN' -lm -o app
make bench-yyjson-compat
```

同一份仅使用该子集的 C 程序（`tests/bench/cabi/yyjson_compat_query.c`）分别链接真
yyjson 与兼容库，checksum 完全一致；记录的一次 3 轮 × 5 次运行（`taskset -c 0`，主机
负载 `[4.97, 4.59, 4.55]`/`[5.13, 4.64, 4.57]`）结果为：

| 负载 | yyjson min / med ns/op | 兼容库 min / med ns/op | 兼容库 / yyjson（中位） |
| --- | ---: | ---: | ---: |
| W1 34KB 解析+查询 | 34917.5 / 35987.0 | 30118.5 / 30288.0 | 0.842x |
| W2 5MB 解析+遍历/查询 | 2861553.1 / 2936532.9 | 1567973.6 / 1594206.4 | 0.543x |

本次运行兼容库更快，但这不是纯解析器对比（DOM/查询实现不同、兼容库使用默认
baseline 口径构建、主机存在后台负载）。支持子集、已知差异、归属与限制见
[`docs/YYJSON_COMPAT.md`](docs/YYJSON_COMPAT.md) 与
[`compat/yyjson/README.md`](compat/yyjson/README.md)。

## 基准测试

测量环境：Linux x86_64（Intel Core Ultra 5 125H，clang 18.1.3，`taskset -c 0`
绑核）；输入为 34,297 字节嵌套文档与 5,000,000 字节混合文档；三轮各 5 轮，表中为
每轮中位数的 min / median。主口径：`anlangc build --cpu native`（AVX2）对比 C
yyjson `clang -O3 -march=native`；基线口径：默认 `anlangc build` 对比 `clang -O2`：

| 负载 | 口径 | anjson min / med µs | C 对照 min / med µs | 优势（中位） | C/anjson |
| --- | --- | ---: | ---: | ---: | ---: |
| 34KB DOM 解析+释放+查询 | native | 19.2 / 21.9 | 28.1 / 32.5 | **+32.5%** | 1.48x |
| 34KB DOM 解析+释放+查询 | baseline | 20.6 / 23.4 | 28.6 / 33.0 | +29.3% | 1.41x |
| 5MB DOM 解析+释放+查询 | native | 727.4 / 740.8 | 2533.4 / 2641.2 | **+72.0%** | 3.57x |
| 5MB DOM 解析+释放+查询 | baseline | 760.8 / 789.1 | 2496.6 / 2582.6 | +69.5% | 3.27x |
| 34KB 校验 | native | 80.8 / 90.6 | 61.8 / 62.1（手写 C） | -45.8%（配对 -30.8%） | 0.69x |
| 5MB 校验 | native | 880.2 / 925.9 | 5217.1 / 5411.0（手写 C） | **+82.9%** | 5.84x |

| 维度 | anjson native min / med | C native min / med | C/anjson | anjson baseline min / med | C baseline min / med | baseline C/anjson |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 路径查询（6 混合） | 107.8 / 110.0 ns/mix | 304.5 / 306.4 ns/mix | 2.78x | 104.7 / 105.0 ns/mix | 315.6 / 315.7 ns/mix | 3.01x |
| `minify_or` | 21.3 / 22.2 µs/op | 141.5 / 147.4 µs/op | 6.64x | 23.0 / 23.8 µs/op | 127.2 / 127.9 µs/op | 5.38x |
| `pretty_or(indent=2)` | 116.5 / 120.7 µs/op | 216.2 / 218.2 µs/op | 1.81x | 116.8 / 121.3 µs/op | 203.3 / 213.1 µs/op | 1.76x |
| `escape` | 47.4 / 47.6 µs/op | 89.1 / 91.6 µs/op | 1.92x | 50.0 / 51.6 µs/op | 80.1 / 80.1 µs/op | 1.55x |
| `quote` | 49.4 / 50.0 µs/op | 91.4 / 92.8 µs/op | 1.86x | 51.7 / 52.4 µs/op | 84.2 / 84.2 µs/op | 1.61x |
| `unescape_or` | 45.8 / 46.3 µs/op | 64.2 / 66.4 µs/op | 1.44x | 44.1 / 45.2 µs/op | 59.8 / 68.7 µs/op | 1.52x |
| 峰值 RSS 34KB | 1548 KB | 1804 KB | 更低 | 1548 KB | — | 更低 |
| 峰值 RSS 5MB | 7112 KB | 11696 KB | 更低 | 7112 KB | — | 更低 |

主 native 口径下 **8 个性能维度全部领先 C 对照 ≥30%**（最低 `unescape_or` 中位
+30.3%，配对三轮 +31.2%/+30.3%/+26.3%），且峰值 RSS 低于 C。34KB 稠密解析目标已
达成：native **+32.5%**（配对轮中位 +32.0%）；baseline 口径 34KB 为 +29.3%（受主机
负载影响，配对中位 +27.9%），其余 7 维 ≥30%。测量主机存在后台负载，绝对时间会在轮次
间漂移；三轮原始值、配对比值、callgrind Ir/分支证据（模拟分支预测失败减少 31.5%，
Ir 基本持平：251,720 vs 252,648/次解析）与剩余瓶颈见
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md)。

yyjson C 对照仅在通过 `JSON_LIBS_DIR` 提供外部 yyjson 源码时构建（见
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md)），本仓库不分发 yyjson；缺少源码时 C 列标注
跳过。跨语言校验基准（`tests/bench/bench_json.py`，在 2 GiB 虚拟内存上限下运行）中
AnLang、C（clang/gcc）、C++（clang++/g++）、Python 通过；Rust 在该虚拟内存上限下
链接失败（此前不限内存运行通过），Go 因未安装工具链跳过。

标准语料基准（`make bench-corpora`）在 34KB/5MB 固定夹具之外加入 twitter.json、
citm_catalog.json、canada.json，并给出 parse/free 拆分、随机访问、stringify、峰值
RSS 与公平性配置矩阵（anjson C API baseline/native、AnLang 直连、yyjson native/
LTO/INSITU/pool）。完整结果、方法学与限制见
[`docs/VALIDATION.md`](docs/VALIDATION.md)。最新记录运行（3 轮 x 5 次，主机负载
~6.1-6.6）中位数比值（对比 yyjson native / LTO）：

| 语料 | C API parse native / LTO | C API query native / LTO | C API parse+query+free native |
| --- | ---: | ---: | ---: |
| twitter | 0.756x / 0.768x | 0.522x / 0.549x | 0.716x |
| citm | 0.617x / 0.684x | 0.581x / 0.707x | 0.573x |
| canada | 0.676x / 0.750x | 0.244x / 0.256x | 0.680x |
| 34k | 0.728x / 0.848x | 0.518x / 0.518x | 0.730x |
| 5m | 0.452x / 0.457x | 0.363x / 0.316x | 0.445x |

所有标准语料 C API parse 与 query 对 yyjson native 均 ≤0.769x（parse+free 更低）。
对 yyjson -flto 仅 34KB parse 为 0.848x（仍快约 15%）高于 0.769x；5MB 为 0.452x。
parse+free、AnLang 直连、INSITU/pool、RSS、checksum 与限制详见 VALIDATION.md。

C ABI DOM 访问/迭代/JSON Pointer 基准（`make bench-dom-access`，12 个 manifest 语料、
48 个单元：指针取值、对象/数组遍历、类型化访问）最新 3x15 运行（主机负载 `[6.63, 6.74, 6.92]` 至
`[6.67, 6.71, 6.89]`，固定单个 P-core）记录 **46/48 个单元 ≤0.769x**（相对 yyjson）；未达标单元与真实比值见
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md)。

## 当前状态

Pre-1.0，仍在开发中。在 Linux x86_64 与固定 AnLang 工具链快照下全部套件通过：
113 用例原生/解释器一致性（`deep=2000/10000`、`reuse=1000`、ASan 泄漏检查）、转义/
查询路径/写入/反转义/JSON Pointer smoke、C ABI 的 ctypes/C11 smoke
（`make capi-test`，含内联与 `ANJSON_NO_FAST_INLINE` 纯 ABI 两种 C11 构建）、JSON builder 的 ctypes/C11 smoke（`make builder-test`）、
解析 DOM 写入器 ctypes/C11 smoke 与 42 项语料 parity（`make doc-writer-test`）、
可变 DOM ctypes/C11 smoke 与 C11 yyjson_mut 差分校验（`make mutable-test`、`make mutable-diff-test`）、
INSITU/pool/flags 的 ctypes+C11 测试（`make read-modes-test`）、
DOM 访问/JSON Pointer 的 yyjson 对照（`make dom-access-parity`，234 条路径：195 条语料路径 + 39 条边界路径）、
yyjson 兼容子集 C11 smoke（`make yyjson-compat-test`）、
JSONTestSuite 一致性（318 文件：95 `y_`、188 `n_`、35 `i_`；
`y_`/`n_` 全部通过，318/318 与原生 AnLang 模块一致，记录运行中 `i_` 与 yyjson 默认
差异为 0）、10k/100k 层数组与对象深嵌套、差分 fuzz（2000 用例，seed 20261221，另加
200 用例 ASan 批次；崩溃/一致性/释放失败均为 0）、3,240 对 yyjson flags 差分
（bits 0..14 接受/值差异 0），以及含 `make bench-corpora` 的基准
harness。最新 12 个真实语料的 read/query 证据轮
（3 passes x 15 rounds，主机负载 ~10.3-11.3）记录在
[`docs/EVIDENCE.md`](docs/EVIDENCE.md) 第 12 节：8/12 语料四项 C API native
read/query 指标 ≤0.769x yyjson native；其余未达项（citm/github_openapi query、
natural_earth_places 与 vega_flights parse）按实测记录。基线证据在
`results/evidence_insitu_pool.json/.csv` 与 [`docs/EVIDENCE.md`](docs/EVIDENCE.md) §13，
最新一轮在 `results/evidence_insitu_pool_opt3.json/.csv` 与 §16（3 passes × 15 rounds；
§15 为 cached-window 轮，§14 为 follow-up 轮）。12 个代表语料中 insitu 与 pool 均 0/12 全部指标达到
≤0.769x（部分指标通过 14/60 与 16/60）；parse 与全流程指标仍未达。同口径
探针中 5MB 峰值 RSS：native 12184 KB <= yyjson-default 12188 KB、insitu
11888 <= yyjson-insitu 12168 KB；pool 12140 vs yyjson-pool 11848 KB 本轮
未达（较早探针 11836 vs 12004 KB，存在波动）。34KB 独立 native free 本轮
保存重跑最小值 44 ns（较早探针 37 ns，负载下 37-61 ns；目标 45.9 ns），
pool free 为 O(1) 20-31 ns。已知限制与编译器原语缺口见
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) 与
[`docs/VALIDATION.md`](docs/VALIDATION.md)。

## 文档

- [`docs/API.md`](docs/API.md) — API 参考与完整导出列表。
- [`docs/C_API.md`](docs/C_API.md) — C ABI 头文件、错误码、所有权与 C/Python 示例。
- [`docs/JSON_BUILDER.md`](docs/JSON_BUILDER.md) — 原生 JSON builder/写入器 API、格式规则、限制与 HttpArena `/json` 基准。
- [`docs/YYJSON_COMPAT.md`](docs/YYJSON_COMPAT.md) — yyjson 兼容子集、差异、归属与基准。
- [`compat/yyjson/README.md`](compat/yyjson/README.md) — 兼容头/库用法与支持子集。
- [`docs/EVIDENCE.md`](docs/EVIDENCE.md) — 第三方语料清单、证据 harness、基线结果与 writer/mutable 证据。
- [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) — 基准输入、协议、结果与 C 对照配置。
- [`docs/VALIDATION.md`](docs/VALIDATION.md) — 标准语料公平性基准、JSONTestSuite/深嵌套结果、fuzz 方法学与限制。
- [`CONTRIBUTING.md`](CONTRIBUTING.md)、[`GOVERNANCE.md`](GOVERNANCE.md)、
  [`SECURITY.md`](SECURITY.md)、[`CODE_OF_CONDUCT.md`](CODE_OF_CONDUCT.md)、
  [`DISCLAIMER.md`](DISCLAIMER.md)、[`AGENTS.md`](AGENTS.md)、
  [`CHANGELOG.md`](CHANGELOG.md)、[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)。

## 许可证

[MIT](LICENSE) © 2026 zhuweiye。见 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)：
yyjson 仅作为外部开发对照参考；yyjson 兼容子集为独立实现，本仓库不分发 yyjson 源码。
