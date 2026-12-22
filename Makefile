ANLANGC ?= /home/zwy/projects/anjson-refs/toolchain/anlangc
ANLANG_STD ?= /home/zwy/projects/anjson-refs/toolchain/std
ANLANG_INCLUDE_PATH := $(ANLANG_STD)
CC ?= clang
JSON_LIBS_DIR ?= /home/zwy/projects/anjson-refs
export ANLANG_INCLUDE_PATH ANLANGC ANLANG_STD JSON_LIBS_DIR

BUILD := build
BENCH_ANL := tests/bench/json/bench.anl \
             tests/bench/json/bench_dom.anl \
             tests/bench/json/bench_dom_inproc.anl \
             tests/bench/json/bench_ops_inproc.anl \
             tests/bench/json/bench_query_inproc.anl \
             tests/bench/json/bench_valid_inproc.anl \
             tests/bench/corpora/bench_anl_direct.anl \
             tests/bench/corpora/anl_mem_probe.anl \
             tests/bench/evidence/bench_evidence_anl_writer.anl \
             tests/correctness/anl_eval.anl

.PHONY: all check build test parity smoke bench bench-cabi bench-corpora \
        bench-evidence json-testsuite-test fuzz-json lib capi-test builder-test \
        doc-writer-test mutable-test mutable-diff-test yyjson-compat yyjson-compat-test \
        bench-yyjson-compat bench-json-builder fetch-corpora evidence-suites \
        bench-dom-access dom-access-parity read-modes-test clean

all: build

prepare:
	@mkdir -p $(BUILD)

check:
	$(ANLANGC) check src/anjson.anl
	$(ANLANGC) check src/builder.anl
	$(ANLANGC) check src/writer.anl
	$(ANLANGC) check src/mutable.anl
	$(ANLANGC) check src/capi.anl
	$(ANLANGC) check compat/yyjson/src/compat.anl
	$(ANLANGC) check tests/build_smoke.anl
	@for f in $(BENCH_ANL); do $(ANLANGC) check "$$f" || exit 1; done

build: prepare
	$(ANLANGC) build tests/build_smoke.anl -o $(BUILD)/anjson_smoke

lib: $(BUILD)/libanjson.so

$(BUILD)/libanjson.so: src/capi.anl src/anjson.anl src/builder.anl src/writer.anl src/mutable.anl src/f64tables.anl include/anjson.h | prepare
	$(ANLANGC) build --shared src/capi.anl -o $@

capi-test: lib
	python3 tests/capi_smoke.py
	@if command -v $(CC) >/dev/null 2>&1; then \
		$(CC) -std=c11 -O2 -Iinclude tests/capi_c_smoke.c -L$(BUILD) -lanjson \
			-Wl,-rpath,'$$ORIGIN' -lm -o $(BUILD)/capi_c_smoke && \
		./$(BUILD)/capi_c_smoke && \
		$(CC) -std=c11 -O2 -DANJSON_NO_FAST_INLINE -Iinclude tests/capi_c_smoke.c \
			-L$(BUILD) -lanjson -Wl,-rpath,'$$ORIGIN' -lm -o $(BUILD)/capi_c_smoke_abi && \
		./$(BUILD)/capi_c_smoke_abi; \
	else \
		echo "capi-test: C compiler '$(CC)' not found; skipped C smoke"; \
	fi

read-modes-test: lib
	python3 tests/json_read_modes_smoke.py
	@if command -v $(CC) >/dev/null 2>&1; then \
		$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Iinclude tests/read_modes_c_smoke.c \
			-L$(BUILD) -lanjson -Wl,-rpath,'$$ORIGIN' -lm -o $(BUILD)/read_modes_c_smoke && \
		./$(BUILD)/read_modes_c_smoke; \
	else \
		echo "read-modes-test: C compiler '$(CC)' not found; skipped C smoke"; \
	fi

builder-test: lib
	python3 tests/builder_smoke.py
	@if command -v $(CC) >/dev/null 2>&1; then \
		$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Iinclude tests/builder_c_smoke.c \
			-L$(BUILD) -lanjson -Wl,-rpath,'$$ORIGIN' -lm -o $(BUILD)/builder_c_smoke && \
		./$(BUILD)/builder_c_smoke; \
	else \
		echo "builder-test: C compiler '$(CC)' not found; skipped C smoke"; \
	fi

doc-writer-test: lib
	python3 tests/doc_write_smoke.py
	@if command -v $(CC) >/dev/null 2>&1; then \
		$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Iinclude tests/doc_write_c_smoke.c \
			-L$(BUILD) -lanjson -Wl,-rpath,'$$ORIGIN' -o $(BUILD)/doc_write_c_smoke && \
		./$(BUILD)/doc_write_c_smoke; \
	else \
		echo "doc-writer-test: C compiler '$(CC)' not found; skipped C smoke"; \
	fi

mutable-test: lib
	python3 tests/mutable_smoke.py
	@if command -v $(CC) >/dev/null 2>&1; then \
		$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Iinclude tests/mutable_c_smoke.c \
			-L$(BUILD) -lanjson -Wl,-rpath,'$$ORIGIN' -lm -o $(BUILD)/mutable_c_smoke && \
		./$(BUILD)/mutable_c_smoke; \
	else \
		echo "mutable-test: C compiler '$(CC)' not found; skipped C smoke"; \
	fi

mutable-diff-test: lib
	@if [ -f "$(JSON_LIBS_DIR)/yyjson/src/yyjson.c" ]; then \
		$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Iinclude \
			-I"$(JSON_LIBS_DIR)/yyjson/src" tests/mutable_diff_c_smoke.c \
			"$(JSON_LIBS_DIR)/yyjson/src/yyjson.c" -L$(BUILD) -lanjson \
			-Wl,-rpath,'$$ORIGIN' -lm -o $(BUILD)/mutable_diff_c_smoke && \
		./$(BUILD)/mutable_diff_c_smoke; \
	else \
		echo "mutable-diff-test: yyjson source not found; skipped"; \
	fi

yyjson-compat: $(BUILD)/libanjson_yyjson.so

$(BUILD)/libanjson_yyjson.so: compat/yyjson/src/compat.anl src/anjson.anl | prepare
	$(ANLANGC) build --shared compat/yyjson/src/compat.anl -o $@

yyjson-compat-test: yyjson-compat
	python3 tests/yyjson_compat_smoke.py


test: check build parity smoke capi-test builder-test doc-writer-test mutable-test mutable-diff-test read-modes-test json-testsuite-test fuzz-json

parity:
	python3 tests/json_native_parity.py

smoke: build
	python3 tests/json_smoke.py
	python3 tests/json_corpus.py
	python3 tests/json_query_smoke.py
	python3 tests/json_writer_smoke.py
	python3 tests/json_unescape_smoke.py
	python3 tests/json_pointer_smoke.py
	./$(BUILD)/anjson_smoke

bench: prepare
	python3 tests/bench/bench_dom_parity.py
	python3 tests/bench/bench_json_dimensions.py
	python3 tests/bench/bench_json.py

bench-cabi: lib prepare
	python3 tests/bench/bench_cabi_ffi.py

bench-dom-access: lib prepare
	python3 tests/bench/bench_dom_access.py \
		--json-out results/dom_access_evidence.json \
		--csv-out results/dom_access_evidence_samples.csv

dom-access-parity: lib prepare
	python3 tests/dom_access_yyjson_parity.py

bench-yyjson-compat: yyjson-compat prepare
	python3 tests/bench/bench_yyjson_compat.py
bench-corpora: lib prepare
	python3 tests/bench/bench_corpora.py

fetch-corpora:
	python3 tests/bench/fetch_corpora.py

evidence-suites: lib prepare
	python3 tests/evidence_suites.py --json-out results/suites_baseline.json

bench-evidence: lib prepare
	python3 tests/bench/bench_evidence.py --json-out results/evidence_baseline.json \
		--csv-out results/evidence_baseline_samples.csv

bench-json-builder: lib prepare
	python3 tests/bench/bench_json_builder.py

json-testsuite-test: lib prepare
	python3 tests/json_testsuite_smoke.py

fuzz-json: lib prepare
	python3 tests/fuzz_json_capi.py

clean:
	rm -rf $(BUILD)
