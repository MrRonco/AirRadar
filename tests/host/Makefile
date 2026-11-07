# Host tests for the logic layer: firmware/AirRadar/src/logic/*.cpp must build
# with no Arduino, FreeRTOS or LVGL includes (CLAUDE.md "Testing and review",
# rule 2). `make` runs them under ASan + UBSan; `make coverage` prints per-file
# line coverage (the gate is 80% per file).
CXX      ?= clang++
SRC      := ../../firmware/AirRadar/src
LOGIC    := $(wildcard $(SRC)/logic/*.cpp)
# run_core: tests that link REAL firmware modules (core/*.cpp, net/feed_stream.h)
# rather than logic/ alone -- the review's mutants survived in exactly the glue
# the logic suite never compiled (R2-C2). Separate binary, separate include
# path: desktop/shim must never become visible to the pure logic tests.
CORE_TESTS := test_tracks_apply.cpp test_feed_stream_json.cpp test_deadline_reader.cpp
CORE_SRC := $(SRC)/core/tracks.cpp $(SRC)/core/state.cpp $(SRC)/core/units.cpp \
            $(SRC)/logic/geo.cpp $(SRC)/logic/tls_policy.cpp $(SRC)/logic/track_evict.cpp \
            $(SRC)/logic/json_walk.cpp $(SRC)/logic/fetch_budget.cpp
# ArduinoJson from the library folder the firmware itself builds with (6.21.6,
# MIT, header-only): nothing vendored, so the tests cannot drift from the pin.
ARDUINOJSON ?= $(HOME)/Documents/Arduino/libraries/ArduinoJson/src
# net_shim: the core's Stream/Client interface, for net/deadline_stream.h.
CORE_INC := -I../../desktop/shim -Inet_shim -I$(ARDUINOJSON)
TESTS    := $(filter-out $(CORE_TESTS),$(wildcard test_*.cpp))
COMMON   := -std=c++17 -g -Wall -Wextra -Werror -I$(SRC)
SAN      := -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all
COV      := -O0 -fprofile-instr-generate -fcoverage-mapping
LLVM     := xcrun
# OpenSSL is the test oracle for the signed-OTA framing (test_ota_frame.cpp);
# the firmware itself verifies with the esp32 core's mbedTLS-based verifier.
OPENSSL  ?= $(shell brew --prefix openssl@3 2>/dev/null)
CRYPTO_I := $(if $(OPENSSL),-I$(OPENSSL)/include)
CRYPTO_L := $(if $(OPENSSL),-L$(OPENSSL)/lib) -lcrypto

.PHONY: test coverage clean
test: build/run_tests build/run_core
	./build/run_tests
	./build/run_core

# config.h too: the logic and the tests read its constants, and without it a
# changed constant left a stale binary passing (or failing) the old value.
build/run_tests: main.cpp minitest.h $(TESTS) $(LOGIC) $(wildcard $(SRC)/logic/*.h) $(SRC)/config.h
	@mkdir -p build
	$(CXX) $(COMMON) $(CRYPTO_I) $(SAN) -o $@ main.cpp $(TESTS) $(LOGIC) $(CRYPTO_L)

build/run_core: main.cpp minitest.h core_shim.cpp core_shim.h $(CORE_TESTS) $(CORE_SRC) \
                $(wildcard $(SRC)/core/*.h) $(wildcard $(SRC)/logic/*.h) ../../desktop/shim/Arduino.h \
                $(SRC)/net/feed_stream.h $(SRC)/net/deadline_stream.h net_shim/Client.h \
                $(SRC)/config.h
	@mkdir -p build
	$(CXX) $(COMMON) $(CORE_INC) $(SAN) -o $@ main.cpp core_shim.cpp $(CORE_TESTS) $(CORE_SRC)

coverage: main.cpp minitest.h $(TESTS) $(LOGIC)
	@mkdir -p build
	$(CXX) $(COMMON) $(CRYPTO_I) $(COV) -o build/run_cov main.cpp $(TESTS) $(LOGIC) $(CRYPTO_L)
	LLVM_PROFILE_FILE=build/cov.profraw ./build/run_cov >/dev/null
	$(LLVM) llvm-profdata merge -sparse build/cov.profraw -o build/cov.profdata
	$(LLVM) llvm-cov report build/run_cov -instr-profile=build/cov.profdata $(LOGIC)

clean:
	rm -rf build
