# Host tests for the logic layer: firmware/AirRadar/src/logic/*.cpp must build
# with no Arduino, FreeRTOS or LVGL includes (CLAUDE.md "Testing and review",
# rule 2). `make` runs them under ASan + UBSan; `make coverage` prints per-file
# line coverage over both binaries and fails below 80% (cov_floor.sh).
CXX      ?= clang++
SRC      := ../../firmware/AirRadar/src
LOGIC    := $(wildcard $(SRC)/logic/*.cpp)
# run_core: tests that link REAL firmware modules (core/*.cpp, net/feed_stream.h)
# rather than logic/ alone -- the review's mutants survived in exactly the glue
# the logic suite never compiled (R2-C2). Separate binary, separate include
# path: desktop/shim must never become visible to the pure logic tests.
CORE_TESTS := test_tracks_apply.cpp test_feed_stream_json.cpp test_deadline_reader.cpp \
              test_stall_report.cpp test_http_body_client.cpp test_deadline_client.cpp
CORE_SRC := $(SRC)/core/tracks.cpp $(SRC)/core/state.cpp $(SRC)/core/units.cpp \
            $(SRC)/logic/geo.cpp $(SRC)/logic/tls_policy.cpp $(SRC)/logic/track_evict.cpp \
            $(SRC)/logic/json_walk.cpp $(SRC)/logic/fetch_budget.cpp $(SRC)/core/stall.cpp \
            $(SRC)/logic/http_body.cpp $(SRC)/logic/req_deadline.cpp
# ArduinoJson from the library folder the firmware itself builds with (6.21.6,
# MIT, header-only): nothing vendored, so the tests cannot drift from the pin.
ARDUINOJSON ?= $(HOME)/Documents/Arduino/libraries/ArduinoJson/src
# net_shim: the core's Stream/Client interface, for net/deadline_stream.h.
CORE_INC := -I../../desktop/shim -Inet_shim -I$(ARDUINOJSON)
TESTS    := $(filter-out $(CORE_TESTS),$(wildcard test_*.cpp))
# The tile JPEG decoder is vendored C (third_party/tjpgd, TJpgDec as LovyanGFX
# 1.2.25 ships it, patched). It is built by the C compiler, under the same
# sanitizers, and linked into the logic suite: logic/tile_decode calls it.
CC       ?= clang
TJPGD    := $(SRC)/third_party/tjpgd/ar_tjpgd.c
TJPGD_H  := $(SRC)/third_party/tjpgd/ar_tjpgd.h
CCOMMON  := -std=c11 -g -Wall -Wextra -Werror -I$(SRC)
COMMON   := -std=c++17 -g -Wall -Wextra -Werror -I$(SRC)
SAN      := -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all
COV      := -O0 -fprofile-instr-generate -fcoverage-mapping
LLVM     := xcrun
# OpenSSL is the test oracle for the signed-OTA framing (test_ota_frame.cpp);
# the firmware itself verifies with the esp32 core's mbedTLS-based verifier.
OPENSSL  ?= $(shell brew --prefix openssl@3 2>/dev/null)
CRYPTO_I := $(if $(OPENSSL),-I$(OPENSSL)/include)
CRYPTO_L := $(if $(OPENSSL),-L$(OPENSSL)/lib) -lcrypto

.PHONY: test coverage clean fuzz-tile fuzz-tile-redzone-check fuzz-chunked
test: build/run_tests build/run_core
	./build/run_tests
	./build/run_core

# config.h too: the logic and the tests read its constants, and without it a
# changed constant left a stale binary passing (or failing) the old value.
build/tjpgd_san.o: $(TJPGD) $(TJPGD_H)
	@mkdir -p build
	$(CC) $(CCOMMON) $(SAN) -c -o $@ $(TJPGD)

build/run_tests: main.cpp minitest.h jpeg_builder.h $(TESTS) $(LOGIC) $(wildcard $(SRC)/logic/*.h) \
                 $(SRC)/config.h build/tjpgd_san.o
	@mkdir -p build
	$(CXX) $(COMMON) $(CRYPTO_I) $(SAN) -o $@ main.cpp $(TESTS) $(LOGIC) build/tjpgd_san.o $(CRYPTO_L)

build/run_core: main.cpp minitest.h core_shim.cpp core_shim.h $(CORE_TESTS) $(CORE_SRC) \
                $(wildcard $(SRC)/core/*.h) $(wildcard $(SRC)/logic/*.h) ../../desktop/shim/Arduino.h \
                $(SRC)/net/feed_stream.h $(SRC)/net/deadline_stream.h net_shim/Client.h \
                $(SRC)/net/http_body_client.h $(SRC)/net/deadline_client.h \
                $(SRC)/config.h
	@mkdir -p build
	$(CXX) $(COMMON) $(CORE_INC) $(SAN) -o $@ main.cpp core_shim.cpp $(CORE_TESTS) $(CORE_SRC)

# Both binaries, one figure (R3-C5): logic/ files are reported from the
# merged profile of run_tests and run_core, and the firmware modules run_core
# links are reported beside them. cov_floor.sh then holds every listed file,
# and tracksApplyPending, to 80% of lines.
CORE_COV_FILES := $(SRC)/net/feed_stream.h $(SRC)/net/deadline_stream.h $(SRC)/net/http_body_client.h \
                  $(SRC)/net/deadline_client.h
coverage: main.cpp minitest.h $(TESTS) $(LOGIC) core_shim.cpp $(CORE_TESTS) $(CORE_SRC) cov_floor.sh \
          $(TJPGD) $(TJPGD_H)
	@mkdir -p build
	$(CC) $(CCOMMON) $(COV) -c -o build/tjpgd_cov.o $(TJPGD)
	$(CXX) $(COMMON) $(CRYPTO_I) $(COV) -o build/run_cov main.cpp $(TESTS) $(LOGIC) build/tjpgd_cov.o $(CRYPTO_L)
	$(CXX) $(COMMON) $(CORE_INC) $(COV) -o build/core_cov main.cpp core_shim.cpp $(CORE_TESTS) $(CORE_SRC)
	LLVM_PROFILE_FILE=build/cov.profraw ./build/run_cov >/dev/null
	LLVM_PROFILE_FILE=build/core.profraw ./build/core_cov >/dev/null
	$(LLVM) llvm-profdata merge -sparse build/cov.profraw build/core.profraw -o build/cov.profdata
	$(LLVM) llvm-cov report build/run_cov -object build/core_cov -instr-profile=build/cov.profdata \
	  $(LOGIC) $(CORE_COV_FILES) | tee build/cov_files.txt
	$(LLVM) llvm-cov report build/core_cov -instr-profile=build/cov.profdata -show-functions \
	  $(SRC)/core/tracks.cpp | tee build/cov_tracks.txt
	./cov_floor.sh build/cov_files.txt build/cov_tracks.txt

clean:
	rm -rf build

# Coverage-guided fuzz of the JPEG tile path (docs/TESTING.md 4.8). Apple
# clang ships no libFuzzer runtime, so fuzz_tile.cpp is a driver of our own on
# SanitizerCoverage's trace-pc-guard, calling the same LLVMFuzzerTestOneInput
# libFuzzer would (test_tile_fuzz.cpp under -DAR_LIBFUZZER). The decoder is
# built with AR_JD_REDZONES: a poisoned gap after every allocation inside its
# pool, which plain ASan cannot see into. Seeds are synthetic (jpeg_builder.h)
# and written to FUZZ_CORPUS, which also collects every input that reached a
# new edge; it is under build/ and never committed.
#   make fuzz-tile [FUZZ_SECS=60] [FUZZ_SEED=1] [FUZZ_CORPUS=build/fuzz/corpus]
# `make fuzz-tile-redzone-check` checks the redzones themselves: with no slack
# ASan must report huffext's known one-past read (ar_tjpgd.c, "Reviewed and
# left alone") on the first seed. If it does not, the hook is not live and a
# clean fuzz-tile run proves nothing about the pool.
FUZZ_SECS   ?= 60
FUZZ_SEED   ?= 1
FUZZ_CORPUS ?= build/fuzz/corpus
FUZZ_COV    := -fsanitize-coverage=trace-pc-guard
FUZZ_UNDER  := test_tile_fuzz.cpp $(SRC)/logic/jpeg_check.cpp $(SRC)/logic/tile_decode.cpp
build/fuzz_tile: fuzz_tile.cpp jpeg_builder.h $(FUZZ_UNDER) $(TJPGD) $(TJPGD_H) \
                 $(wildcard $(SRC)/logic/*.h) Makefile
	@mkdir -p build/fuzz
	$(CC) $(CCOMMON) $(SAN) $(FUZZ_COV) -DAR_JD_REDZONES -c -o build/fuzz/tjpgd.o $(TJPGD)
	$(CXX) $(COMMON) $(SAN) $(FUZZ_COV) -DAR_LIBFUZZER -DAR_JD_REDZONES -c -o build/fuzz/oracle.o test_tile_fuzz.cpp
	$(CXX) $(COMMON) $(SAN) $(FUZZ_COV) -c -o build/fuzz/jpeg_check.o $(SRC)/logic/jpeg_check.cpp
	$(CXX) $(COMMON) $(SAN) $(FUZZ_COV) -c -o build/fuzz/tile_decode.o $(SRC)/logic/tile_decode.cpp
	$(CXX) $(COMMON) $(SAN) -o $@ fuzz_tile.cpp build/fuzz/oracle.o build/fuzz/jpeg_check.o \
	  build/fuzz/tile_decode.o build/fuzz/tjpgd.o

fuzz-tile: build/fuzz_tile
	@mkdir -p $(FUZZ_CORPUS)
	./build/fuzz_tile -write-seeds $(FUZZ_CORPUS)
	./build/fuzz_tile -seed $(FUZZ_SEED) -secs $(FUZZ_SECS) -corpus $(FUZZ_CORPUS)

fuzz-tile-redzone-check: build/fuzz_tile
	@mkdir -p build/fuzz/rzcheck
	$(CC) $(CCOMMON) $(SAN) $(FUZZ_COV) -DAR_JD_REDZONES -DAR_JD_RZ_SLACK=0 -c \
	  -o build/fuzz/rzcheck/tjpgd.o $(TJPGD)
	$(CXX) $(COMMON) $(SAN) -o build/fuzz/rzcheck/fuzz_tile fuzz_tile.cpp build/fuzz/oracle.o \
	  build/fuzz/jpeg_check.o build/fuzz/tile_decode.o build/fuzz/rzcheck/tjpgd.o
	@if ./build/fuzz/rzcheck/fuzz_tile -secs 1 > build/fuzz/rzcheck/log 2>&1; then \
	  echo "redzone check FAILED: no report with the slack removed"; exit 1; \
	elif grep -q "use-after-poison" build/fuzz/rzcheck/log; then \
	  echo "redzone check ok: $$(grep -m1 'SUMMARY' build/fuzz/rzcheck/log)"; \
	else cat build/fuzz/rzcheck/log; echo "redzone check FAILED: wrong report"; exit 1; fi

# Coverage-guided fuzz of the chunked decoder the cloud fallback reads
# through (logic/http_body, rule 41). Same driver pattern as fuzz-tile; the
# oracle is test_http_body_fuzz.cpp's differential check against a plain
# reference decoder, built with -DAR_LIBFUZZER. Seeds are synthetic.
#   make fuzz-chunked [FUZZ_SECS=60] [FUZZ_SEED=1] [FUZZ_CHUNK_CORPUS=build/fuzz/chunked]
FUZZ_CHUNK_CORPUS ?= build/fuzz/chunked
build/fuzz_chunked: fuzz_chunked.cpp test_http_body_fuzz.cpp $(SRC)/logic/http_body.cpp \
                    $(SRC)/logic/http_body.h $(SRC)/config.h Makefile
	@mkdir -p build/fuzz
	$(CXX) $(COMMON) $(SAN) $(FUZZ_COV) -DAR_LIBFUZZER -c -o build/fuzz/chunk_oracle.o test_http_body_fuzz.cpp
	$(CXX) $(COMMON) $(SAN) $(FUZZ_COV) -c -o build/fuzz/http_body.o $(SRC)/logic/http_body.cpp
	$(CXX) $(COMMON) $(SAN) -o $@ fuzz_chunked.cpp build/fuzz/chunk_oracle.o build/fuzz/http_body.o

fuzz-chunked: build/fuzz_chunked
	@mkdir -p $(FUZZ_CHUNK_CORPUS)
	./build/fuzz_chunked -seed $(FUZZ_SEED) -secs $(FUZZ_SECS) -corpus $(FUZZ_CHUNK_CORPUS)
