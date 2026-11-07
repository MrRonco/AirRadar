# Host tests for the logic layer: firmware/AirRadar/src/logic/*.cpp must build
# with no Arduino, FreeRTOS or LVGL includes (CLAUDE.md "Testing and review",
# rule 2). `make` runs them under ASan + UBSan; `make coverage` prints per-file
# line coverage (the gate is 80% per file).
CXX      ?= clang++
SRC      := ../../firmware/AirRadar/src
LOGIC    := $(wildcard $(SRC)/logic/*.cpp)
TESTS    := $(wildcard test_*.cpp)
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
test: build/run_tests
	./build/run_tests

build/run_tests: main.cpp minitest.h $(TESTS) $(LOGIC) $(wildcard $(SRC)/logic/*.h)
	@mkdir -p build
	$(CXX) $(COMMON) $(CRYPTO_I) $(SAN) -o $@ main.cpp $(TESTS) $(LOGIC) $(CRYPTO_L)

coverage: main.cpp minitest.h $(TESTS) $(LOGIC)
	@mkdir -p build
	$(CXX) $(COMMON) $(CRYPTO_I) $(COV) -o build/run_cov main.cpp $(TESTS) $(LOGIC) $(CRYPTO_L)
	LLVM_PROFILE_FILE=build/cov.profraw ./build/run_cov >/dev/null
	$(LLVM) llvm-profdata merge -sparse build/cov.profraw -o build/cov.profdata
	$(LLVM) llvm-cov report build/run_cov -instr-profile=build/cov.profdata $(LOGIC)

clean:
	rm -rf build
