# Security Policy

## Supported versions

Security fixes are provided for the latest state of `master` (and the default
branch of the repository's upstream). anjson is pre-1.0; until the first tagged
release, fixes land on the default branch. Upgrade before reporting a problem
that may already have been resolved.

## Reporting a vulnerability

Do not disclose vulnerabilities in a public issue.

Use **Report a vulnerability** in the repository's **Security** tab to submit a
report privately, or contact the maintainer through the repository's listed
security contact. Include:

- the affected revision;
- operating system and architecture;
- the affected component (`src/anjson.anl`: validator, DOM parser, writer,
  JSON Pointer, or a test harness);
- impact, the exact JSON/input bytes that reproduce it, and any suggested
  mitigation;
- whether the issue is a crash/hang, memory-safety bug, incorrect validation or
  fallback decision, or a deviation from RFC 8259 / RFC 6901.

Remove credentials, tokens, private paths, and unintended personal data from
logs and sample inputs.

The maintainer will acknowledge the report, assess its scope, and coordinate
remediation and disclosure timing with the reporter.

## Security boundary

anjson is a JSON parser/validator library, not a sandbox or data store.

- **Inputs are untrusted bytes.** Validation and DOM parsing must be
  memory-safe and terminate on adversarial, truncated or malformed input. The
  parity suite covers invalid UTF-8, escapes, surrogates, number ranges, deep
  nesting (2000/10000 levels) and repeated parse/free cycles under ASan.
- **The library does not perform I/O.** It does not open files, sockets or
  network connections. `parse_result` allocates an opaque DOM handle that must
  be released with `free_handle`; callers are responsible for freeing handles
  on every path.
- **Caller-owned input lifetime.** Parsed strings and numbers may reference the
  input string, which is pinned with `str.pin` for the lifetime of the handle.
  Reuse after `free_handle` is invalid.
- **Limits are the caller's responsibility.** AnLang strings are bounded by the
  host; callers should bound untrusted input size according to their
  application. Validation does not have a nesting-depth limit.
- **Strictness is intentional.** `validate` implements strict RFC 8259
  validation (UTF-8, surrogates, control bytes, number ranges); `unescape_or`,
  `pointer_unescape_or` and `pointer_join_or` return their `fallback` on invalid
  input rather than raising errors.
- **Development references are not runtime dependencies.** yyjson is used only
  as an external development-time benchmark comparison and is not distributed
  with this repository. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Generated binaries

A native binary built from these sources with `anlangc build` is an ordinary
executable linked against libc and whatever runtime libraries the AnLang
toolchain uses. Treat it like any other compiled program: review the source it
came from, and do not run binaries from untrusted sources. The test harnesses are for
validation and benchmarking, not hardened services.

## Cryptography notice

anjson does not provide cryptography or authentication. It is a parser and
formatter for untrusted textual data; do not treat successful validation as
proof that a document is safe for a downstream consumer.
