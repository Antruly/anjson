# Governance

anjson is a small project with a deliberately simple decision process. This
document says who decides what, and what evidence a decision needs.

## Roles

**Maintainer.** Merges to the default branch, publishes releases, and holds the
final say on JSON semantics, the exported API and benchmark scope.
The maintainer is the only role that can approve a change to the llhttp
whitelist, the error classification, or a new external dependency.

**Contributor.** Anyone who opens an issue, a design discussion, or a pull
request. Contributors do not need permission to propose; the proposal gate is on
integration, not on discussion.

There is currently one maintainer (Antruly). As the project grows, contributors
who have landed several substantive changes and demonstrated the judgment
described under [Decision standards](#decision-standards) may be invited to
become maintainers.

## Where a change belongs

| Kind of change | Repository |
| --- | --- |
| anjson JSON implementation, API, tests, benchmarks and repository rules | This repository |
| AnLang language syntax/semantics, standard library, compiler (`anlangc`), LLVM backend | [Antruly/AnLangCode](https://github.com/Antruly/AnLangCode) / [Antruly/AnLang](https://github.com/Antruly/AnLang) |

The AnLang compiler and standard library are external inputs consumed as a
toolchain snapshot or checkout. anjson must not modify the compiler to make a
test or benchmark pass; missing primitives are documented as limitations.

## Decision process

| Decision | Process |
| --- | --- |
| Bug fix, documentation, test | A pull request. The maintainer reviews and merges. |
| New parser/writer feature or API change | A pull request with parity and smoke-test evidence. |
| JSON / JSON Pointer semantics change | A design discussion with RFC 8259 / RFC 6901 citations and updated parity or smoke tests. |
| New external dependency or benchmark tool | A design discussion and an explicit maintainer scope decision; development-only references must not be vendored. |
| Change to `doc_result` or error offsets | A design discussion, tests updated, and migration notes in `CHANGELOG.md`. |
| Breaking change | The same as above, plus a `!` marker and migration notes in the changelog. |

## Decision standards

A decision — approval, rejection, or deferral — is expected to rest on:

- **Evidence.** Which claims were observed by a real run, which were derived
  from the source, and which remain unknown. "Should work" is not a result.
  Parity and smoke tests must pass, and benchmark claims must cite the measured
  conditions and inputs where applicable.
- **Strictness and scope fit.** Whether the change preserves strict RFC 8259
  validation, RFC 6901 token semantics, the documented fallbacks, and the
  historical `std.json` export surface.
- **Honesty about gaps.** Missing compiler primitives, sub-2× performance
  targets, or unsupported edge cases must be documented instead of hidden by
  changing the benchmark or deleting a message.

A change that passes tests but claims coverage of an untested path is not
approvable.

## Disagreement

Disagreement is welcome and should be specific: name the claim, the evidence
against it, and what would change your mind. If a decision is disputed and the
maintainer is the deciding party, the maintainer states the reasoning in the
thread. A disagreement that cannot be resolved on evidence is resolved by the
maintainer, and the reasoning is recorded either way.

## Fail-closed default

When a scope, security, or compliance question is unresolved, the answer is
**no** — do not merge, do not whitelist, do not ship. Narrow the change or leave
it pending. Unresolved questions are recorded as unknowns rather than converted
into assumptions.

## Releases

The project follows semantic versioning. During the pre-1.0 period each
published release increments the minor version. Release notes are recorded in
[CHANGELOG.md](CHANGELOG.md) following Keep a Changelog and conventional commit
subjects.

## AI agents in this process

Agents may propose changes to their operator, draft code, and run verification.
They do not own a pull request, do not attest to human review, and do not claim
checks ran that were skipped. See
[CONTRIBUTING.md](CONTRIBUTING.md#ai-contribution-policy) and
[AGENTS.md](AGENTS.md).
