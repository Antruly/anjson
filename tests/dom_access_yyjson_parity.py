#!/usr/bin/env python3
"""Compare anjson_ptr_get with reference yyjson_ptr_getx on corpora and edges.

Builds tests/yyjson_ptr_probe.c against the yyjson sources, generates a
deterministic path set for twitter/citm/canada/34k/5m (20-50 paths per corpus,
100+ total, including misses and escaped-syntax paths) plus a handcrafted edge
document, and asserts that both libraries agree on found/type/length/digest.
"""
import ctypes
import hashlib
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
LIB = BUILD / "libanjson.so"
ANLANG = Path(os.environ.get("ANLANGC", "/home/zwy/projects/anjson-refs/toolchain/anlangc"))
STD = Path(os.environ.get("ANLANG_STD", "/home/zwy/projects/anjson-refs/toolchain/std"))
CLANG = os.environ.get("ANLANG_CLANG", "clang")
ENV = dict(os.environ)
ENV.setdefault("ANLANG_INCLUDE_PATH", str(STD))
sys.path.insert(0, str(ROOT / "tests" / "bench"))
import bench_dom_parity as bdp  # noqa: E402
import bench_corpora as bc  # noqa: E402

MASK64 = (1 << 64) - 1
FNV_OFFSET = 14695981039346656037
FNV_PRIME = 1099511628211


def mix64(h, v):
    h ^= v
    h = (h * FNV_PRIME) & MASK64
    return h


def check_toolchain():
    if not LIB.is_file():
        r = subprocess.run(["make", "lib"], cwd=str(ROOT), env=ENV)
        if r.returncode != 0 or not LIB.is_file():
            raise SystemExit("missing build/libanjson.so; run make lib")


def build_probe(tmp):
    yy = bdp.find_yyjson_src() or bc.find_yyjson_src()
    if not yy:
        raise SystemExit("yyjson source not found; cannot run pointer parity")
    exe = tmp / "yyjson_ptr_probe"
    r = subprocess.run([
        CLANG, "-std=c11", "-O2", f"-I{yy}",
        str(ROOT / "tests" / "yyjson_ptr_probe.c"),
        str(yy / "yyjson.c"), "-o", str(exe),
    ], cwd=str(ROOT), stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=ENV)
    if r.returncode != 0:
        sys.stderr.write((r.stdout + r.stderr).decode("utf-8", "replace"))
        raise SystemExit("failed to build yyjson_ptr_probe")
    return exe


def ptr_escape(token: bytes) -> bytes:
    return token.replace(b"~", b"~0").replace(b"/", b"~1")


def gen_paths(obj, limit_resolving=34):
    """Deterministically collect resolving pointer paths from a Python value."""
    paths = []
    seen = set()

    def add(p):
        if p not in seen and len(paths) < limit_resolving:
            seen.add(p)
            paths.append(p)

    def walk(v, prefix, depth):
        if len(paths) >= limit_resolving or depth > 10:
            return
        if isinstance(v, dict):
            items = list(v.items())
            if not items:
                return
            # visit all keys at shallow levels, then keep expanding
            for k, val in items:
                kb = k.encode("utf-8") if isinstance(k, str) else str(k).encode()
                p = prefix + b"/" + ptr_escape(kb)
                if len(p) > 160:
                    continue
                add(p)
                if len(paths) >= limit_resolving:
                    return
                walk(val, p, depth + 1)
        elif isinstance(v, list):
            if not v:
                return
            idxs = []
            for i in (0, 1, len(v) // 2, len(v) - 1):
                if 0 <= i < len(v) and i not in idxs:
                    idxs.append(i)
            for i in idxs:
                p = prefix + b"/" + str(i).encode()
                add(p)
                if len(paths) >= limit_resolving:
                    return
                walk(v[i], p, depth + 1)

    walk(obj, b"", 0)
    return paths


def corpus_specs(tmp):
    corpora_dir = bc.find_corpora_dir()
    specs = []
    for item in bc.STANDARD_CORPORA:
        p = corpora_dir / item["file"]
        if not p.is_file():
            raise SystemExit(f"missing standard corpus {p}; set JSON_CORPORA_DIR")
        specs.append((item["id"], p))
    p34 = tmp / "doc_34k.json"
    p34.write_bytes(bdp.make_doc_34k())
    p5 = tmp / "doc_5m.json"
    p5.write_bytes(bdp.make_doc_5mb())
    specs.append(("34k", p34))
    specs.append(("5m", p5))
    return specs


def paths_for_corpus(cid, path, tmp):
    raw = path.read_bytes()
    obj = json.loads(raw.decode("utf-8"))
    resolving = gen_paths(obj)
    misses = [
        b"/__missing__",
        b"/__missing__/nested",
        b"/statuses/999999/id" if cid == "twitter" else b"/0/__missing__",
        b"/__missing~1key",
        b"/__missing~0key",
    ]
    if cid == "canada":
        misses[2] = b"/features/999999/properties/name"
    elif cid == "citm":
        misses[2] = b"/events/999999/name"
    elif cid in ("34k", "5m"):
        misses[2] = b"/items/999999/id"
    # keep 20-50 total paths, preserving resolving paths plus misses
    paths = resolving + misses
    if len(paths) > 50:
        paths = paths[:44] + misses
    assert 20 <= len(paths) <= 50, (cid, len(paths))
    pf = tmp / f"paths_{cid}.hex"
    pf.write_text("\n".join(p.hex() for p in paths) + "\n", encoding="ascii")
    return paths, pf


class Anjson:
    def __init__(self):
        L = ctypes.CDLL(str(LIB))
        self.L = L
        ci = ctypes.c_int64
        cu = ctypes.c_uint64
        cs = ctypes.c_size_t
        cv = ctypes.c_void_p
        L.anjson_parse.argtypes = [cv, cs, ctypes.POINTER(cs)]
        L.anjson_parse.restype = ci
        L.anjson_free.argtypes = [ci]
        L.anjson_free.restype = None
        L.anjson_ptr_get.argtypes = [ci, cv, cs]
        L.anjson_ptr_get.restype = cv
        L.anjson_val_type.argtypes = [cv]
        L.anjson_val_type.restype = ctypes.c_uint32
        L.anjson_str_len.argtypes = [cv]
        L.anjson_str_len.restype = ci
        L.anjson_str_data.argtypes = [cv, ctypes.POINTER(cs)]
        L.anjson_str_data.restype = cv
        L.anjson_arr_len.argtypes = [cv]
        L.anjson_arr_len.restype = ci
        L.anjson_obj_len.argtypes = [cv]
        L.anjson_obj_len.restype = ci
        L.anjson_val_raw.argtypes = [cv, cu]
        L.anjson_val_raw.restype = cu

    def parse(self, raw):
        buf = ctypes.create_string_buffer(raw)
        off = ctypes.c_size_t()
        d = self.L.anjson_parse(buf, len(raw), ctypes.byref(off))
        if d <= 0:
            raise AssertionError(f"anjson parse failed offset={off.value}")
        return d

    def describe(self, doc, path):
        buf = ctypes.create_string_buffer(path + b"\x00")
        v = self.L.anjson_ptr_get(doc, ctypes.cast(buf, ctypes.c_void_p), len(path))
        if not v:
            return (0, 0, 0, 0)
        t = int(self.L.anjson_val_type(v))
        ln = 0
        dig = 0
        if t == 5:
            n = ctypes.c_size_t()
            p = self.L.anjson_str_data(v, ctypes.byref(n))
            ln = n.value
            if p:
                dig = self.sample_digest(p, ln)
            else:
                dig = 0
        elif t == 6:
            ln = self.L.anjson_arr_len(v)
        elif t == 7:
            ln = self.L.anjson_obj_len(v)
        elif t in (1, 2, 3, 4):
            dig = int(self.L.anjson_val_raw(v, MASK64))
        return (1, t, ln, dig)

    @staticmethod
    def sample_digest(addr, n):
        h = mix64(FNV_OFFSET, n)
        def take(off, count):
            nonlocal h
            data = ctypes.string_at(addr + off, count)
            for b in data:
                h = mix64(h, b)
        if n <= 48:
            take(0, n)
        else:
            take(0, 16)
            take(n // 2 - 8, 16)
            take(n - 16, 16)
        return h


def run_probe(probe, corpus_file, paths_file):
    r = subprocess.run([str(probe), str(corpus_file), str(paths_file)],
                       cwd=str(ROOT), stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, env=ENV)
    if r.returncode != 0:
        sys.stderr.write(r.stderr.decode("utf-8", "replace"))
        raise SystemExit("yyjson_ptr_probe failed")
    lines = [x for x in r.stdout.decode().splitlines() if x.strip()]
    out = []
    for ln in lines:
        parts = [int(x) for x in ln.split()]
        if len(parts) != 4:
            raise SystemExit(f"bad probe line: {ln}")
        out.append(tuple(parts))
    return out


def main():
    check_toolchain()
    tmp = Path(tempfile.mkdtemp(prefix="anjsonptrparity-"))
    probe = build_probe(tmp)
    aj = Anjson()
    total = 0
    aligned = 0
    per_corpus = {}
    for cid, cpath in corpus_specs(tmp):
        raw = cpath.read_bytes()
        paths, pf = paths_for_corpus(cid, cpath, tmp)
        yy = run_probe(probe, cpath, pf)
        doc = aj.parse(raw)
        aj_out = [aj.describe(doc, p) for p in paths]
        aj.L.anjson_free(doc)
        assert len(yy) == len(paths), (cid, len(yy), len(paths))
        for p, a, b in zip(paths, aj_out, yy):
            total += 1
            if a == b:
                aligned += 1
            else:
                raise AssertionError(
                    f"pointer mismatch {cid} path={p!r}: anjson={a} yyjson={b}")
        per_corpus[cid] = (len(paths), len(aj_out))
    assert total >= 100, total

    # Handcrafted edge document: duplicate keys, escaped/unicode/NUL keys,
    # empty key, array indices, null/scalar values.
    edge = {
        "": {"x": 42},
        "a": 1,
        "arr": [10, 20, {"k": "v"}, [30, 40]],
        "a/b": 2,
        "m~n": 3,
        "~1": 4,
        "~0": 5,
        "quote\"key": 6,
        "back\\key": 7,
        "空 键": "中文",
        "nul\u0000key": 8,
        "nullv": None,
        "u": "a\u0000b",
        "t": True,
        "f": False,
        "real": 1.5,
    }
    edge_bytes = b'{"": {"x": 42}, "a": 99, "a": 1, "arr": [10,20,{"k":"v"},[30,40]],' \
                 b' "a/b": 2, "m~n": 3, "~1": 4, "~0": 5, "quote\\"key": 6,' \
                 b' "back\\\\key": 7, "\xe7\xa9\xba \xe9\x94\xae": "\xe4\xb8\xad\xe6\x96\x87",' \
                 b' "nul\\u0000key": 8, "nullv": null, "u": "a\\u0000b",' \
                 b' "t": true, "f": false, "real": 1.5}'
    edge_paths = [
        b"", b"/", b"//x", b"/a", b"/arr", b"/arr/0", b"/arr/1",
        b"/arr/2", b"/arr/2/k", b"/arr/3/1", b"/a~1b", b"/m~0n",
        b"/~01", b"/~00", b"/quote\"key", b"/back\\key",
        "/空 键".encode(), b"/nul\x00key", b"/nullv", b"/u",
        b"/t", b"/f", b"/real", b"/missing", b"/arr/00", b"/arr/01",
        b"/arr/-", b"/arr/-1", b"/arr/+1", b"/arr/", b"/arr/4",
        b"/arr/a", b"/arr/999999999999999999999999", b"/a/x",
        b"/a~2b", b"/a~", b"noslash", b"/missing~1key", b"/missing~0key",
    ]
    epf = tmp / "paths_edge.hex"
    epf.write_text("\n".join(p.hex() for p in edge_paths) + "\n", encoding="ascii")
    ef = tmp / "edge.json"
    ef.write_bytes(edge_bytes)
    yy = run_probe(probe, ef, epf)
    doc = aj.parse(edge_bytes)
    aj_out = [aj.describe(doc, p) for p in edge_paths]
    aj.L.anjson_free(doc)
    for p, a, b in zip(edge_paths, aj_out, yy):
        total += 1
        if a == b:
            aligned += 1
        else:
            raise AssertionError(
                f"edge pointer mismatch path={p!r}: anjson={a} yyjson={b}")

    # Known documented argument difference: anjson treats (NULL, 0) as root
    # (matching the rest of its C ABI); yyjson_ptr_getn rejects NULL pointer.
    doc = aj.parse(edge_bytes)
    buf = ctypes.create_string_buffer(edge_bytes)
    off = ctypes.c_size_t()
    d = aj.L.anjson_parse(buf, len(edge_bytes), ctypes.byref(off))
    ajnull = aj.L.anjson_ptr_get(d, None, 0)
    assert ajnull is not None and aj.L.anjson_val_type(ajnull) == 7
    aj.L.anjson_free(d)
    aj.L.anjson_free(doc)

    print(f"dom_access_yyjson_parity ok: {total} paths ({aligned} aligned), "
          f"per-corpus paths={ {k: v[0] for k, v in per_corpus.items()} }, "
          "argument-note: anjson_ptr_get(NULL,0)=root vs yyjson NULL ptr rejected")


if __name__ == "__main__":
    main()
