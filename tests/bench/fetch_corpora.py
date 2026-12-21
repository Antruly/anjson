#!/usr/bin/env python3
"""Fetch and verify third-party JSON corpora and test suites for anjson evidence.

Reads tests/bench/evidence/manifest.json (the single source of truth for URLs,
pinned commits, expected sizes and SHA-256 hashes). Large files are never
committed to the repository.

Behaviour:
  * existing files/directories are never overwritten; they are verified and
    reported (a mismatch is an error, not a silent replacement)
  * missing corpora are downloaded to a temporary .part file, SHA-256/size
    verified, and only then moved into place
  * missing test suites are fetched from pinned archives or per-file URLs and
    verified by file count, byte count and aggregate SHA-256
  * --verify-only performs verification and prints fetch hints without network

Default locations (override with --corpora-dir / --suites-root):
  corpora:           $JSON_CORPORA_DIR or ~/projects/anjson-refs/corpora
  suites root:       $JSON_EVIDENCE_SUITES_ROOT or ~/projects/anjson-refs

Usage:
  python3 tests/bench/fetch_corpora.py [--verify-only] [--only ID[,ID...]]
"""
import argparse
import hashlib
import io
import json
import os
import shutil
import sys
import tarfile
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MANIFEST = ROOT / "tests" / "bench" / "evidence" / "manifest.json"
PAUSE = 0.5


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def tree_inventory(root: Path):
    files = sorted(p for p in root.rglob("*") if p.is_file())
    h = hashlib.sha256()
    total = 0
    for p in files:
        data = p.read_bytes()
        total += len(data)
        rel = p.relative_to(root).as_posix()
        h.update(rel.encode("utf-8"))
        h.update(b"\0")
        h.update(hashlib.sha256(data).hexdigest().encode("ascii"))
        h.update(b"\n")
    return len(files), total, h.hexdigest()


def default_corpora_dir() -> Path:
    env = os.environ.get("JSON_CORPORA_DIR")
    if env:
        return Path(env).expanduser()
    return Path.home() / "projects" / "anjson-refs" / "corpora"


def default_suites_root() -> Path:
    env = os.environ.get("JSON_EVIDENCE_SUITES_ROOT")
    if env:
        return Path(env).expanduser()
    return Path.home() / "projects" / "anjson-refs"


def urlopen_bytes(url: str, timeout: int = 300) -> bytes:
    headers = {"User-Agent": "anjson-corpora-fetch/1.0"}
    if url.startswith("https://api.github.com/"):
        headers["Accept"] = "application/vnd.github.raw+json"
    req = urllib.request.Request(url, headers=headers)
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        data = resp.read()
    return data


def download_verified(urls, expected_sha: str, expected_bytes=None,
                      label="", timeout=300, retries=2):
    """Download from the first URL that yields matching content.

    Returns (path/temp_bytes, used_url, error_messages). The caller decides
    where to write; this function never touches an existing destination.
    """
    errors = []
    for url in urls:
        if not url:
            continue
        for attempt in range(1, retries + 1):
            try:
                data = urlopen_bytes(url, timeout=timeout)
                got = hashlib.sha256(data).hexdigest()
                if expected_sha and got != expected_sha:
                    errors.append(
                        f"{url}: sha256 mismatch got {got} expected {expected_sha} "
                        f"({len(data)} bytes)")
                elif expected_bytes is not None and len(data) != expected_bytes:
                    errors.append(
                        f"{url}: byte size mismatch got {len(data)} expected "
                        f"{expected_bytes}")
                else:
                    return data, url, errors
            except Exception as exc:  # noqa: BLE001 - report network failures
                errors.append(f"{url} attempt {attempt}: {exc}")
            if attempt < retries:
                time.sleep(PAUSE)
    return None, None, errors


class Verifier:
    def __init__(self, verify_only: bool, only=None):
        self.verify_only = verify_only
        self.only = set(only) if only else None
        self.ok = 0
        self.missing = 0
        self.failed = 0
        self.skipped = 0
        self.log = []

    def say(self, msg):
        print(msg, flush=True)
        self.log.append(msg)

    def wanted(self, sid):
        return self.only is None or sid in self.only

    def verify_tree(self, spec, target: Path):
        if not target.is_dir():
            return False, f"missing directory {target}"
        n, total, agg = tree_inventory(target)
        want_n = spec["file_count"]
        want_b = spec["bytes"]
        want_h = spec["aggregate_sha256"]
        if spec.get("files"):
            # per-file suite: verify each listed file and the aggregate.
            problems = []
            for f in spec["files"]:
                p = target / f["path"]
                if not p.is_file():
                    problems.append(f"missing {f['path']}")
                    continue
                if p.stat().st_size != f["bytes"]:
                    problems.append(f"{f['path']}: size {p.stat().st_size} != {f['bytes']}")
                elif sha256_file(p) != f["sha256"]:
                    problems.append(f"{f['path']}: sha256 mismatch")
            if problems:
                return False, "; ".join(problems[:5]) + (
                    f" (+{len(problems)-5} more)" if len(problems) > 5 else "")
        if n != want_n or total != want_b or agg != want_h:
            return False, (
                f"tree mismatch: files {n}/{want_n}, bytes {total}/{want_b}, "
                f"aggregate {agg}/{want_h}")
        return True, f"{n} files, {total} bytes, aggregate sha256 {agg}"

    def fetch_archive(self, spec, target: Path):
        fetch = spec["fetch"]
        url = fetch["url"]
        self.say(f"  fetch archive {url}")
        data, used, errors = download_verified(
            [url], fetch.get("archive_sha256"), None,
            label=spec["id"], timeout=300)
        if data is None:
            # archive_sha256 may be unknown; retry without strict archive hash,
            # relying on extracted-tree verification (archive bytes trusted only
            # as transport; extracted content must match manifest).
            if fetch.get("archive_sha256") is None:
                data, used, errors = download_verified(
                    [url], "", None, label=spec["id"], timeout=300)
        if data is None:
            for e in errors:
                self.say(f"    error: {e}")
            return False
        archive_sha = hashlib.sha256(data).hexdigest()
        if fetch.get("archive_sha256") and archive_sha != fetch["archive_sha256"]:
            self.say(f"    archive sha256 mismatch: {archive_sha}")
            return False
        paths = fetch.get("extract_paths") or []
        target.parent.mkdir(parents=True, exist_ok=True)
        tmp = Path(tempfile.mkdtemp(prefix=f"fetch-{spec['id']}-", dir=str(target.parent)))
        try:
            with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as tf:
                for m in tf.getmembers():
                    if not m.isfile():
                        continue
                    parts = m.name.split("/", 1)
                    if len(parts) < 2:
                        continue
                    rel = parts[1]
                    keep = not paths
                    rel_out = rel
                    if paths:
                        for pref in paths:
                            if rel == pref or rel.startswith(pref + "/"):
                                keep = True
                                if rel.startswith(pref + "/") and (
                                        target.as_posix().endswith("/" + pref)
                                        or target.name == pref):
                                    rel_out = rel[len(pref) + 1:]
                                else:
                                    rel_out = rel
                                break
                    if not keep or not rel_out:
                        continue
                    out = tmp / rel_out
                    out.parent.mkdir(parents=True, exist_ok=True)
                    src = tf.extractfile(m)
                    if src is None:
                        continue
                    out.write_bytes(src.read())
            ok, detail = self.verify_tree(spec, tmp)
            if not ok:
                self.say(f"    extracted tree verification failed: {detail}")
                return False
            if target.exists():
                self.say(f"    target appeared during download; not overwriting {target}")
                return False
            os.replace(tmp, target)
            tmp = None
            self.say(f"  OK {spec['id']} -> {target} ({detail}; archive sha256 {archive_sha})")
            return True
        finally:
            if tmp is not None:
                shutil.rmtree(tmp, ignore_errors=True)

    def fetch_files(self, spec, target: Path):
        target.mkdir(parents=True, exist_ok=True)
        all_ok = True
        for f in spec["files"]:
            dst = target / f["path"]
            if dst.exists():
                if dst.stat().st_size == f["bytes"] and sha256_file(dst) == f["sha256"]:
                    continue
                self.say(f"  MISMATCH existing file not overwritten: {dst}")
                self.failed += 1
                all_ok = False
                continue
            if self.verify_only:
                self.say(f"  MISSING {spec['id']}/{f['path']} ({f['bytes']} bytes, "
                         f"sha256 {f['sha256']})")
                self.missing += 1
                all_ok = False
                continue
            urls = [f.get("url"), f.get("fallback_url")]
            data, used, errors = download_verified(
                urls, f["sha256"], f["bytes"], label=f"{spec['id']}/{f['path']}")
            if data is None:
                self.say(f"  FAILED {spec['id']}/{f['path']}: {'; '.join(errors)}")
                self.failed += 1
                all_ok = False
                continue
            dst.parent.mkdir(parents=True, exist_ok=True)
            tmp = dst.with_name(dst.name + ".part")
            tmp.write_bytes(data)
            os.replace(tmp, dst)
            self.say(f"  fetched {spec['id']}/{f['path']} via {used} "
                     f"({len(data)} bytes, sha256 {f['sha256']})")
        if all_ok:
            ok, detail = self.verify_tree(spec, target)
            if ok:
                self.ok += 1
                self.say(f"  OK {spec['id']} ({detail})")
                return True
            self.say(f"  FAILED {spec['id']}: {detail}")
            self.failed += 1
        return False

    def process_corpora(self, manifest, corpora_dir: Path):
        self.say(f"== corpora dir: {corpora_dir}")
        for spec in manifest["corpora"]:
            if not self.wanted(spec["id"]):
                continue
            if spec.get("file") is None:
                self.say(f"  {spec['id']}: generated stress fixture "
                         f"({spec['bytes']} bytes, sha256 {spec['sha256']}); "
                         f"generated at benchmark time, not downloaded")
                self.skipped += 1
                continue
            dst = corpora_dir / spec["file"]
            if dst.exists():
                got = sha256_file(dst)
                if got != spec["sha256"] or dst.stat().st_size != spec["bytes"]:
                    self.say(f"  MISMATCH {spec['id']} {dst}: "
                             f"bytes {dst.stat().st_size}/{spec['bytes']}, "
                             f"sha256 {got}/{spec['sha256']} (not overwritten)")
                    self.failed += 1
                else:
                    self.ok += 1
                    self.say(f"  OK {spec['id']} {spec['file']} "
                             f"({spec['bytes']} bytes, sha256 {got})")
                continue
            if self.verify_only:
                src = spec.get("source", {})
                hint = src.get("download_url") or src.get("url") or src.get("original_url")
                self.say(f"  MISSING {spec['id']} {dst} "
                         f"(expected {spec['bytes']} bytes, sha256 {spec['sha256']}; "
                         f"source {hint})")
                self.missing += 1
                continue
            source = spec.get("source", {})
            urls = []
            for key in ("download_url", "original_url", "url"):
                if source.get(key):
                    urls.append(source[key])
            self.say(f"  fetch {spec['id']} -> {dst}")
            data, used, errors = download_verified(
                urls, spec["sha256"], spec["bytes"], label=spec["id"],
                timeout=300)
            if data is None:
                for e in errors:
                    self.say(f"    error: {e}")
                self.say(f"  FAILED {spec['id']}: could not download/verify; "
                         f"urls tried: {urls}")
                self.failed += 1
                continue
            dst.parent.mkdir(parents=True, exist_ok=True)
            tmp = dst.with_name(dst.name + ".part")
            tmp.write_bytes(data)
            os.replace(tmp, dst)
            self.ok += 1
            self.say(f"  fetched {spec['id']} via {used} "
                     f"({len(data)} bytes, sha256 {spec['sha256']})")

    def process_suites(self, manifest, suites_root: Path):
        self.say(f"== suites root: {suites_root}")
        for spec in manifest["test_suites"]:
            if not self.wanted(spec["id"]):
                continue
            target = suites_root / spec["path"]
            ok, detail = self.verify_tree(spec, target)
            if ok:
                self.ok += 1
                self.say(f"  OK {spec['id']} {spec['path']} ({detail})")
                continue
            fetch = spec.get("fetch", {})
            if fetch.get("method") == "included_in":
                self.say(f"  MISSING {spec['id']} {target}: included in suite "
                         f"'{fetch.get('suite')}' ({detail})")
                self.missing += 1
                continue
            if self.verify_only:
                self.missing += 1
                hint = fetch.get("url") or fetch.get("note", "")
                self.say(f"  MISSING {spec['id']} {target}: {detail}; {hint}")
                continue
            if target.exists():
                self.say(f"  MISMATCH {spec['id']} {target}: {detail} "
                         f"(not overwriting existing path)")
                self.failed += 1
                continue
            self.say(f"  fetch suite {spec['id']} -> {target}")
            if fetch.get("method") == "files":
                if self.fetch_files(spec, target):
                    pass
                continue
            if self.fetch_archive(spec, target):
                self.ok += 1
            else:
                self.failed += 1

    def summary(self):
        self.say(f"summary: ok={self.ok} missing={self.missing} "
                 f"failed={self.failed} skipped_generated={self.skipped}")
        return self.failed == 0 and self.missing == 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--manifest", default=str(MANIFEST))
    ap.add_argument("--corpora-dir", default=str(default_corpora_dir()))
    ap.add_argument("--suites-root", default=str(default_suites_root()))
    ap.add_argument("--verify-only", action="store_true",
                    help="verify what exists and report missing without downloading")
    ap.add_argument("--only", default="",
                    help="comma-separated corpus/suite ids to process")
    ap.add_argument("--no-suites", action="store_true")
    args = ap.parse_args()
    manifest = json.loads(Path(args.manifest).read_text())
    only = [x.strip() for x in args.only.split(",") if x.strip()]
    v = Verifier(args.verify_only, only)
    v.process_corpora(manifest, Path(args.corpora_dir).expanduser())
    if not args.no_suites:
        v.process_suites(manifest, Path(args.suites_root).expanduser())
    ok = v.summary()
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
