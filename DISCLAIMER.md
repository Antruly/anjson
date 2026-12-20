# Disclaimer

## Responsible use

anjson is a JSON validator, DOM parser, writer and JSON Pointer library for
lawful software development: building applications, data pipelines, test
harnesses and tooling you own or are authorised to work on.

The project does not support and will not help with:

- building malware or tooling whose purpose is to attack, deceive, or degrade
  another system;
- bypassing authentication, access controls, or transport security on systems
  you do not control;
- violating the licences of development references (yyjson) or other
  libraries you use.

## User responsibility

You decide what input you parse and what you do with the parsed values. anjson
validates syntax and builds a DOM; it does not enforce JSON Schema, application
limits, authentication, or semantic constraints. Callers should bound untrusted
input and treat validated values as untrusted data.

The project is pre-1.0. It is tested on Linux (`x86_64`) with the toolchains
described in the README, but it is not audited for every platform, ABI, or
workload. Do not rely on it for safety-critical or regulated deployments without
your own review and validation.

## Benchmarks and claims

Benchmark numbers in `docs/BENCHMARKS.md` are measured on one machine with
specific compiler/toolchain versions, input messages, and harness rules. They
describe that measurement, not a guarantee for every workload. Where the
requested performance targets are not reached, the remaining gap and its
instruction-level/microbenchmark evidence are documented rather than hidden by
changing the benchmark methodology.

## No warranty

The software is provided under the [MIT License](LICENSE), without warranty of
any kind. See the licence for the full terms.
