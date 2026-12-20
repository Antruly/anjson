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
- **JSON Pointer**：`pointer_escape`、`pointer_unescape_or`、`pointer_join_or`
  实现 RFC 6901 令牌处理与严格 fallback 语义。
- **语义一致性门禁**：`tests/json_native_parity.py` 对完整 113 用例、2000/10000 层
  嵌套、1000 次 parse/free 复用（含 ASan 泄漏检查）逐字节比较原生二进制与参考解释器。

## 快速开始

要求：AnLang 工具链（`anlangc` 与标准库）。Makefile 默认使用本机工作区快照，
可覆盖：

```sh
make check                 # 静态检查库与基准 harness
make build                 # 构建 smoke 程序
make test                  # check/build + parity（113 用例）+ 全部 smoke
make bench                 # DOM/校验/查询/写入基准（yyjson 可选）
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
  `path_len`、`path_u64/i64/f64/bool/string`。
- **JSON Pointer（RFC 6901）**：`pointer_escape`、`pointer_unescape_or`、
  `pointer_join_or`。

`doc_result` 是包含 `ok(handle i64)` 与 `err(offset i64)` 的枚举。原 `std.json` 模块
导出的全部 90 个声明均以相同名称和签名保留；完整导出列表与语义见
[`docs/API.md`](docs/API.md)，可执行示例见 `tests/`。

## 基准测试

测量环境：Linux x86_64（Intel Core Ultra 5 125H，clang 18.1.3，`anlangc build` 使用
clang `-O2`，`taskset -c 0` 绑核）；输入为 34,297 字节嵌套文档与 5,000,000 字节混合
文档；三轮各 5 轮取中位数的中位/最小值，计时包含 `parse_result + free_handle +
/count + /items` 长度：

| 负载 | anjson native min / med µs | C yyjson min / med µs | native 相对 C（中位） |
| --- | ---: | ---: | ---: |
| 34KB DOM 解析 | 30.3 / 30.4 | 33.1 / 33.5 | **+9.3%** |
| 5MB DOM 解析 | 834.6 / 853.7 | 2792.7 / 2844.6 | **+70.0%** |
| 34KB 校验 | 89.4 / 90.2 | 70.6 / 71.3（手写 C） | -26.5% |
| 5MB 校验 | 995.1 / 1006.6 | 5753.8 / 5848.2（手写 C） | **+82.8%** |

| 维度 | anjson native min / med | C 对照 min / med | 倍数（C / anjson med） |
| --- | ---: | ---: | ---: |
| 路径查询（6 混合） | 117.8 / 118.7 ns/mix | 352.2 / 364.5 ns/mix | 3.07x |
| `minify_or` | 33.3 / 33.7 µs/op | 141.4 / 148.7 µs/op | 4.41x |
| `pretty_or(indent=2)` | 139.3 / 140.8 µs/op | 226.1 / 227.8 µs/op | 1.62x |
| `escape` | 49.3 / 51.0 µs/op | 81.5 / 84.1 µs/op | 1.65x |
| `quote` | 53.3 / 53.6 µs/op | 84.0 / 86.5 µs/op | 1.61x |
| `unescape_or` | 43.8 / 45.6 µs/op | 70.1 / 71.9 µs/op | 1.58x |
| 峰值 RSS 34KB | 1548 KB | 1720 KB | 更低 |
| 峰值 RSS 5MB | 7172 KB | 11696 KB | 更低 |

8 个性能维度中有 7 个领先 C 对照 ≥30%，且 RSS 更低；34KB 稠密解析仍只有 +9.3%
（≤19.0 µs / +30% 目标未达成；callgrind Ir 分解与缺失的 shuffle/arena 原语见
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md)）。测量主机存在后台负载，绝对时间会在
不同轮次间漂移。

yyjson C 对照仅在通过 `JSON_LIBS_DIR` 提供外部 yyjson 源码时构建（见
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md)），本仓库不分发 yyjson；缺少源码时 C 列标注
跳过。跨语言校验基准（`tests/bench/bench_json.py`）中 AnLang、C（clang/gcc）、
C++（clang++/g++）、Rust、Python 均通过；本机未安装 Go 工具链，Go 列跳过。

## 当前状态

Pre-1.0，仍在开发中。在 Linux x86_64 与固定 AnLang 工具链快照下全部套件通过：
113 用例原生/解释器一致性（`deep=2000/10000`、`reuse=1000`、ASan 泄漏检查）、转义/
查询路径/写入/反转义/JSON Pointer smoke，以及基准 harness。已知限制与编译器原语缺口见
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md)。

## 文档

- [`docs/API.md`](docs/API.md) — API 参考与完整导出列表。
- [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) — 基准输入、协议、结果与 C 对照配置。
- [`CONTRIBUTING.md`](CONTRIBUTING.md)、[`GOVERNANCE.md`](GOVERNANCE.md)、
  [`SECURITY.md`](SECURITY.md)、[`CODE_OF_CONDUCT.md`](CODE_OF_CONDUCT.md)、
  [`DISCLAIMER.md`](DISCLAIMER.md)、[`AGENTS.md`](AGENTS.md)、
  [`CHANGELOG.md`](CHANGELOG.md)、[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)。

## 许可证

[MIT](LICENSE) © 2026 zhuweiye。见 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)：
yyjson 仅作为外部开发对照参考，不随本仓库分发。
