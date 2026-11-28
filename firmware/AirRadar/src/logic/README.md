# logic/: the host-testable layer

Plain C++17 that builds on the Mac with no Arduino, FreeRTOS, LVGL or ArduinoJson
include: `const char*`, fixed buffers, `stdint` and `cmath` in, plain types out.
Firmware modules call these functions. `tests/host/` tests them under ASan and
UBSan, with at least 80% line coverage per file (CLAUDE.md "Testing and review",
rule 2). The Arduino build compiles this directory too, because `src/` is
compiled recursively.
