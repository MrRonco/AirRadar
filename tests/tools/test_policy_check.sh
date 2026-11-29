#!/usr/bin/env bash
# Tests for tools/policy-check.sh (leak review r2: L10, L11 and the LOW notes).
#
# Every case runs the gate against a FIXTURE repo built in a temp dir, with a
# copy of the script under test in its tools/. Every identifier, address and
# path is synthetic, and is assembled at run time so this file does not itself
# trip the gate. AR_PRIVATE_IDENTIFIERS is ALWAYS pointed at a fixture list:
# the owner's real list is never read.
#
# Each case runs under every bash found (macOS /bin/bash 3.2, Homebrew bash 5,
# or BASHES="..." to choose), because the two fail differently (L11).
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
fails=0
ok()  { echo "ok   $1"; }
bad() { echo "FAIL $1"; fails=$((fails + 1)); }

if [ -z "${BASHES:-}" ]; then
  BASHES=""; seen=""
  for b in /bin/bash /opt/homebrew/bin/bash /usr/local/bin/bash "$(command -v bash)"; do
    [ -x "$b" ] || continue
    v=$("$b" -c 'echo ${BASH_VERSINFO[0]}')
    case " $seen " in *" $v "*) continue ;; esac
    seen="$seen $v"; BASHES="$BASHES $b"
  done
fi

# Synthetic values, assembled so that no line of this file matches a rule.
ID1="zebra-quokka-$((7000 + 731))"            # a "private identifier"
ID2_RE="re:okapi-[a-z]+-[0-9]{4}"
ID2="okapi-tapir-$((4000 + 242))"
PRIV_IP="10.$((1 + 0)).2.3"                     # RFC 1918, synthetic
HOST_PATH="/Us""ers/fixture-account/project"

# fixdir PREFIX -- sets F to a fixture path no earlier case has used. A counter,
# not $RANDOM: two equal draws reused a tree that still held the last case's
# injected file.
FIXN=0
fixdir() { FIXN=$((FIXN + 1)); F="$T/$1-$FIXN"; }
# mkfixture DIR -- a tree the gate passes as clean, committed to a new repo.
# DIR must not exist yet: a reused directory carries the previous case's files,
# so a collision stops the whole run instead of passing or failing a case.
mkfixture() {
  local d=$1
  if [ -e "$d" ] || [ -L "$d" ]; then
    echo "FAIL mkfixture: $d already exists; every fixture needs a directory of its own"
    exit 1
  fi
  mkdir -p "$d/tools" "$d/desktop" "$d/firmware/AirRadar/src" "$d/flasher"
  cp "$ROOT/tools/policy-check.sh" "$d/tools/"
  printf '#define AR_DEMO_LAT 0.0\n#define AR_DEMO_LON 0.0\n' > "$d/desktop/demo_home.h"
  printf 'void f() { g_set.homeLat = AR_DEMO_LAT; g_set.homeLon = AR_DEMO_LON; }\n' > "$d/desktop/main.cpp"
  {
    echo '#define AR_DEFAULT_LAT 0.0'
    echo '#define AR_DEFAULT_LON 0.0'
    echo '#define AR_DEFAULT_TZ "UTC0"'
    echo '#define AR_DEFAULT_FEED "http://adsb.local:8080/data/aircraft.json"'
  } > "$d/firmware/AirRadar/src/config.h"
  echo "fixture" > "$d/README.md"
  mkpagesconfig "$d/_config.yml"
  mkdir -p "$d/firmware/AirRadar/src/net"; mkmaptiles "$d/firmware/AirRadar/src/net/maptiles.cpp"
  mkcorelock "$d"
  mkdir -p "$d/firmware/tools"; echo "# fixture" > "$d/firmware/tools/fixture.py"
  git -C "$d" init -q
  git -C "$d" add -A
  git -C "$d" -c user.name=fixture -c user.email=fixture@example.invalid commit -qm "fixture"
}
# What Pages publishes: the fixture's root holds README.md, tools, desktop and
# firmware, so the exclude list names them and flasher/README.md; flasher/ is
# served. Extra entries on the command line are added to the list.
mkpagesconfig() {  # path [extra exclude entries...]
  local f=$1; shift
  { echo '# fixture'; echo 'exclude:'
    for e in README.md tools desktop firmware flasher/README.md "$@"; do echo "  - $e"; done
  } > "$f"
}
# The map cache's load and reject path, shaped like net/maptiles.cpp: the
# three regions map-reject reads, a comment that names a delete, and the one
# legitimate remove (a corrupt read of a VERIFIED file), outside the REJECT
# branch. Each variant injects one flash operation where the rule forbids it.
mkmaptiles() {  # path [variant]
  local rej="" has="" cls=""
  case "${2:-}" in
    reject-remove) rej='    FFat.remove(path);' ;;
    reject-rename) rej='    FFat.rename(path, "/mp/old");' ;;
    reject-wipe)   rej='    cacheWipe("stale");' ;;
    has-write)     has='  File w = FFat.open(path, FILE_WRITE);' ;;
    classify-note) cls='  fsFlashNote(millis());' ;;
  esac
  {
    echo 'static MapCacheUse cacheClassify(File& f, int km) {'
    [ -n "$cls" ] && echo "$cls"
    echo '  return mapCacheClassify(f.size(), 1, nullptr, 5, km, 0.0, 0.0);'
    echo '}'
    echo 'static bool cacheHas(int km) {'
    echo '  File f = FFat.open(path, FILE_READ);'
    [ -n "$has" ] && echo "$has"
    echo '  bool ok = cacheClassify(f, km) == MAPC_USE;'
    echo '  f.close();'
    echo '  return ok;'
    echo '}'
    echo 'static MapLoad cacheLoad(int km, uint16_t* dst) {'
    echo '  File f = FFat.open(path, FILE_READ);'
    echo '  const MapCacheUse use = cacheClassify(f, km);'
    echo '  if (use == MAPC_REJECT) {'
    echo '    // Not removed (no FFat.remove here): a delete is a flash write.'
    [ -n "$rej" ] && echo "$rej"
    echo '    f.close();'
    echo '    return MAPL_MISS;'
    echo '  }'
    echo '  if (!ok) {'
    echo '    FFat.remove(path);'
    echo '    return MAPL_MISS;'
    echo '  }'
    echo '  return MAPL_OK;'
    echo '}'
  } > "$1"
}
# Rule 42: build_opt.h's two redirects and the file that defines both targets.
mkcorelock() {  # dir [variant]
  local opt="$1/firmware/AirRadar/build_opt.h" src="$1/firmware/AirRadar/src/net/dns_lock.cpp"
  {
    echo '-DUPDATE_SIGN'
    [ "${2:-}" = no-dns ] || echo '-Ddns_clear_cache=ar_dns_clear_cache_locked'
    [ "${2:-}" = no-gai ] || echo '-Dlwip_getaddrinfo=ar_lwip_getaddrinfo_counted'
  } > "$opt"
  {
    echo 'extern "C" void ar_dns_clear_cache_locked(void) { coreLockRun(ar_core_lock_ops, ar_dns_clear_cache_bare); }'
    [ "${2:-}" = no-gai-def ] ||
      echo 'extern "C" int ar_lwip_getaddrinfo_counted(const char* n, const char* s, const struct addrinfo* h, struct addrinfo** r) { return 0; }'
  } > "$src"
}
commit_all() {  # dir, message
  git -C "$1" add -A
  git -C "$1" -c user.name=fixture -c user.email=fixture@example.invalid commit -qm "$2"
}
# A binary with the identifier near the start and >256 KB of other strings
# after it, so a reader that stops at the first match closes the pipe early.
mkbin() {  # path, identifier
  python3 - "$1" "$2" <<'PY'
import os, sys
path, ident = sys.argv[1], sys.argv[2].encode()
out = bytearray(b"\xe9\x00\x00\x00" + os.urandom(64) + b"\x00" + ident + b"\x00")
for i in range(40000):
    out += b"filler-string-%06d\x00" % i
open(path, "wb").write(out)
PY
  shasum -a 256 "$1" | awk -v f="$(basename "$1")" '{print $1"  "f}' > "$1.sha256"
}
# gate SHELL DIR [args...] -- output in $T/out, status in $rc
gate() {
  local sh=$1 d=$2; shift 2
  "$sh" "$d/tools/policy-check.sh" "$@" >"$T/out" 2>&1; rc=$?
}
leaks() {  # true if the last output printed any synthetic value
  grep -qF -e "$ID1" -e "$ID2" -e "$PRIV_IP" -e "$HOST_PATH" "$T/out"
}

printf '%s\n%s\n' "$ID1" "$ID2_RE" > "$T/ids.txt"
chmod 600 "$T/ids.txt"

# mkfixture must refuse a directory that already exists. Fixtures were named
# $T/<prefix>-$RANDOM, and a repeated $RANDOM reused the previous case's tree
# with its injected file still in it: fatfs-owner then saw two hits where the
# case expected one. With 42 fso draws a run that is ~2.6% (the round-5
# flake), and a same-variant reuse passed silently. A collision must stop the
# run, never pass or fail a case silently.
mkdir -p "$T/pre-existing"
if ( mkfixture "$T/pre-existing" ) >/dev/null 2>&1; then
  bad "mkfixture accepted a directory that already exists"
elif [ -n "$(ls -A "$T/pre-existing")" ]; then
  bad "mkfixture refused an existing directory, but wrote into it first"
else
  ok "mkfixture refuses a directory that already exists"
fi
rm -rf "$T/pre-existing"

for SH in $BASHES; do
  V=$("$SH" -c 'echo $BASH_VERSION')
  tag="[bash $V]"

  # -- the fixture is clean -------------------------------------------------------
  fixdir "clean"; mkfixture "$F"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F" --require-private
  [ $rc -eq 0 ] && grep -q "policy-check: clean" "$T/out" && ok "$tag clean fixture passes" ||
    bad "$tag clean fixture: $(grep FAIL "$T/out" | head -3)"

  # -- map-reject: no flash operation on the map cache's load/reject path ----------
  # Review M3 (map credit): R2-C1's "an upgrade boot writes nothing" lives in
  # net/maptiles.cpp, which no host test compiles, so the gate holds it.
  MT=firmware/AirRadar/src/net/maptiles.cpp
  for v in reject-remove reject-rename reject-wipe has-write classify-note; do
    fixdir "mapr-$v"; mkfixture "$F"
    mkmaptiles "$F/$MT" "$v"; commit_all "$F" "$v"
    AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
    if [ $rc -ne 0 ] && grep -q "FAIL \[map-reject\] $MT:[0-9]*: a flash operation in" "$T/out" &&
       [ "$(grep -c "FAIL \[map-reject\]" "$T/out")" -eq 1 ]; then
      ok "$tag map-reject fails on $v"
    else
      bad "$tag map-reject on $v (rc $rc): $(grep FAIL "$T/out" | head -2)"
    fi
  done
  fixdir "mapr-gone"; mkfixture "$F"
  sed 's/if (use == MAPC_REJECT) {/if (use != MAPC_USE) {/' "$F/$MT" > "$F/x" && mv "$F/x" "$F/$MT"
  commit_all "$F" "renamed branch"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
  [ $rc -ne 0 ] && grep -q "FAIL \[map-reject\] $MT: the REJECT branch of cacheLoad not found" "$T/out" &&
    ok "$tag map-reject fails when a region it reads is gone" ||
    bad "$tag map-reject with the REJECT branch renamed (rc $rc): $(grep FAIL "$T/out" | head -2)"
  fixdir "mapr-none"; mkfixture "$F"; git -C "$F" rm -q "$MT"; commit_all "$F" "no maptiles"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
  [ $rc -ne 0 ] && grep -q "FAIL \[map-reject\] $MT is missing" "$T/out" &&
    ok "$tag map-reject fails when maptiles.cpp is missing" ||
    bad "$tag map-reject with no maptiles.cpp (rc $rc)"

  # -- core-lock: rule 42's redirects stay in build_opt.h, with their targets --------
  # Security review LOW-2: without this, a change that drops the build_opt.h
  # line and dns_lock.cpp together is stopped only at release time.
  for v in no-dns no-gai no-gai-def; do
    fixdir "cl-$v"; mkfixture "$F"; mkcorelock "$F" "$v"; commit_all "$F" "$v"
    AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
    [ $rc -ne 0 ] && [ "$(grep -c "FAIL \[core-lock\]" "$T/out")" -eq 1 ] &&
      ok "$tag core-lock fails on $v" || bad "$tag core-lock on $v (rc $rc): $(grep FAIL "$T/out" | head -2)"
  done
  for gone in firmware/AirRadar/build_opt.h firmware/AirRadar/src/net/dns_lock.cpp; do
    fixdir "cl-gone"; mkfixture "$F"; git -C "$F" rm -q "$gone"; commit_all "$F" "no $gone"
    AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
    [ $rc -ne 0 ] && grep -q "FAIL \[core-lock\] $gone is missing" "$T/out" &&
      ok "$tag core-lock fails when $(basename "$gone") is missing" || bad "$tag core-lock with no $gone (rc $rc)"
  done

  # -- fatfs-owner: the map cache is the only thing that touches FATFS ---------------
  # Rule 22, v7.3.0 option B: every FATFS write is a whole-screen shake, so the
  # logo and route tiers were taken off flash. Nothing compiles logos.cpp or
  # enrich.cpp on the host, so the gate holds the property: FFat, the other
  # flash filesystems, raw partition/flash writes and the flash gate's calls
  # appear in code only in net/maptiles.cpp and net/fscache.{cpp,h}.
  # Review round 1 (SEC-M2, CODE-L1) added the cases from the URL line down:
  # a `//` inside a string no longer hides the rest of the line, the other
  # ways into the partition (a /ffat path, the VFS and FatFs calls, the FS
  # headers, a second mount) count, and so do .hpp/.inc/.tpp files.
  SRC=firmware/AirRadar/src
  for v in "net/logos.cpp|#include <FFat.h>" \
           "net/enrich.cpp|  File f = FFat.open(kRouteFile, FILE_WRITE);" \
           "net/logos.cpp|  if (FFat.exists(p)) FFat.remove(p);" \
           "ui/ui_settings.cpp|  fsFlashNote(millis());" \
           "net/logos.cpp|  if (fsFlashQuiet(now)) save();" \
           "svc/web.cpp|  LittleFS.begin(true);" \
           "core/state.cpp|  esp_partition_erase_range(p, 0, 4096);" \
           "../AirRadar.ino|  SPIFFS.remove(\"/x\");" \
           "svc/web.cpp|  Serial.println(\"http://x\"); FFat.remove(\"/a\");" \
           "net/logos.cpp|  FILE* f = fopen(\"/ffat/lg/AAA\", \"wb\");" \
           "net/enrich.cpp|  const char* k = \"/ffat/rt/tbl\";" \
           "net/logos.cpp|  esp_vfs_fat_spiflash_mount_rw_wl(\"/x\", \"ffat\", &cfg, &wl);" \
           "net/enrich.cpp|  f_open(&fil, \"0:/rt/tbl\", FA_WRITE | FA_CREATE_ALWAYS);" \
           "net/logos.cpp|#include <FS.h>" \
           "net/enrich.cpp|#include \"FFat.h\"" \
           "net/logos.cpp|  if (!fsCacheMount()) return;" \
           "net/logos.cpp|  /* a block comment */ FFat.remove(p);" \
           "net/logos.cpp|  char q = '\"'; FFat.end();" \
           "net/logo_cache.hpp|  FFat.remove(p);" \
           "net/logo_cache.inc|  FFat.remove(p);" \
           "net/logo_cache.tpp|  FFat.remove(p);"; do
    file=${v%%|*}; code=${v#*|}
    fixdir "fso"; mkfixture "$F"
    mkdir -p "$(dirname "$F/$SRC/$file")"
    { echo '// fixture'; echo "$code"; } > "$F/$SRC/$file"; commit_all "$F" "fatfs $file"
    AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
    want=$(cd "$F" && python3 -c 'import os,sys; print(os.path.normpath(sys.argv[1]))' "$SRC/$file")
    if [ $rc -ne 0 ] && grep -q "FAIL \[fatfs-owner\] $want:2" "$T/out" &&
       [ "$(grep -c "FAIL \[fatfs-owner\]" "$T/out")" -eq 1 ]; then
      ok "$tag fatfs-owner fails on $file: ${code:0:28}"
    else
      bad "$tag fatfs-owner on $file (rc $rc): $(grep FAIL "$T/out" | head -2)"
    fi
  done
  # Allowed: the owners themselves, a comment naming an operation, an include
  # of fscache.h (web.cpp reads fsCacheState() for /metrics) and a lookalike.
  fixdir "fso-ok"; mkfixture "$F"
  printf '%s\n' '#include <FFat.h>' 'bool fsCacheMount() { return FFat.begin(false); }' \
    'void fsFlashNote(uint32_t nowMs) { flashGateNote(s_gate, nowMs); }' > "$F/$SRC/net/fscache.cpp"
  printf '%s\n' 'void fsFlashNote(uint32_t nowMs);' > "$F/$SRC/net/fscache.h"
  printf '%s\n' '// v7.2.6 called FFat.remove(path) here; a delete is a flash write.' \
    '#include "../net/fscache.h"' 'const char* s = fsCacheState();' \
    'int myFFatCount = 0;   // an identifier that merely contains the name' \
    '/* FFat.remove(p) in a one-line block comment */ int a = 0;' \
    '/* a block comment over three lines:' '   FFat.remove(p); f_unlink("0:/x"); fopen("/ffat/x", "w");' \
    '   end of it */ int b = 0;' \
    'Serial.println("FFat mount failed: http://x // not a comment");' \
    'Serial.println("http://x"); int c = 1;   // a URL, then ordinary code' \
    'const char* d = "a \" FFat.remove(p) \" b";   // escaped quotes stay inside' \
    'const char* e = "/lg/AAA";   // a path that is not on the VFS' > "$F/$SRC/net/logos.cpp"
  commit_all "$F" "owners"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
  [ $rc -eq 0 ] && ok "$tag fatfs-owner allows the owners, comments, strings and lookalikes" ||
    bad "$tag fatfs-owner allowed cases (rc $rc): $(grep FAIL "$T/out" | head -3)"
  # A block comment that closes mid-line: the code after it counts, on its line.
  fixdir "fso-blk"; mkfixture "$F"
  printf '%s\n' '// fixture' '/* opened here,' '   closed here */ FFat.remove(p);' 'int z = 0;' \
    > "$F/$SRC/net/logos.cpp"
  commit_all "$F" "block close"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
  [ $rc -ne 0 ] && grep -q "FAIL \[fatfs-owner\] $SRC/net/logos.cpp:3" "$T/out" &&
    [ "$(grep -c "FAIL \[fatfs-owner\]" "$T/out")" -eq 1 ] &&
    ok "$tag fatfs-owner sees code after a block comment closes" ||
    bad "$tag fatfs-owner after a block comment (rc $rc): $(grep FAIL "$T/out" | head -2)"

  # -- net-task-owner (code review round 1, M4): only net/net_tasks.cpp creates
  # or deletes a task under net/, so every network task goes through
  # netSpawn() and is reaped, never self-deleted (rule 45).
  for v in "net/enrich.cpp|  vTaskDelete(NULL);" \
           "net/logos.cpp|  xTaskCreatePinnedToCore(logoTask, \"logo\", 12288, NULL, 1, NULL, 0);" \
           "net/tile_task.cpp|  xTaskCreatePinnedToCoreWithCaps(f, \"m\", 1, 0, 1, &h, 0, caps);" \
           "net/feeder.cpp|  vTaskDeleteWithCaps(h);" \
           "net/enrich.h|  inline void bye() { vTaskDelete (NULL); }"; do
    file=${v%%|*}; code=${v#*|}
    fixdir "nto"; mkfixture "$F"
    mkdir -p "$(dirname "$F/$SRC/$file")"
    # An include first: an awk that cannot compile the include test aborts
    # there, before the hit, and this case fails instead of passing quietly.
    { echo '#include <Arduino.h>'; echo "$code"; } > "$F/$SRC/$file"; commit_all "$F" "task $file"
    AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
    if [ $rc -ne 0 ] && grep -q "FAIL \[net-task-owner\] $SRC/$file:2" "$T/out" &&
       [ "$(grep -c "FAIL \[net-task-owner\]" "$T/out")" -eq 1 ]; then
      ok "$tag net-task-owner fails on $file: ${code:0:28}"
    else
      bad "$tag net-task-owner on $file (rc $rc): $(grep FAIL "$T/out" | head -2)"
    fi
  done
  fixdir "nto-ok"; mkfixture "$F"
  printf '%s\n' '// fixture' 'void a() { xTaskCreatePinnedToCoreWithCaps(f, "n", 1, 0, 1, &h, 0, c); }' \
    'void b() { vTaskDeleteWithCaps(h); }' > "$F/$SRC/net/net_tasks.cpp"
  printf '%s\n' '// v7.2 ended with vTaskDelete(NULL); netTaskPark() now' \
    'Serial.println("xTaskCreate failed");' 'int myxTaskCreateCount = 0;' \
    > "$F/$SRC/net/enrich.cpp"
  mkdir -p "$F/$SRC/core"
  printf '%s\n' 'void t() { xTaskCreatePinnedToCore(trapTask, "trap", 4096, 0, 1, 0, 1); }' \
    > "$F/$SRC/core/heaptrap.cpp"
  commit_all "$F" "task owners"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
  [ $rc -eq 0 ] && ok "$tag net-task-owner allows net_tasks.cpp, comments, strings and core/" ||
    bad "$tag net-task-owner allowed cases (rc $rc): $(grep FAIL "$T/out" | head -3)"

  # -- net-tls-bounds (security round 1, M3): a TLS client under net/ is a
  # DeadlineClient (the header deadline) and sets its handshake timeout (the
  # core's default is 120 s) within three lines of its declaration.
  for v in "net/logos.cpp|  WiFiClientSecure client;|2" \
           "net/enrich.cpp|  NetworkClientSecure c;|2" \
           "net/tile_fetch.cpp|  DeadlineClient<WiFiClientSecure> client;|2"; do
    file=${v%%|*}; rest=${v#*|}; code=${rest%|*}; line=${rest##*|}
    fixdir "ntb"; mkfixture "$F"
    mkdir -p "$(dirname "$F/$SRC/$file")"
    { echo '#include <Arduino.h>'; echo "$code"; echo '  client.setInsecure();'; } > "$F/$SRC/$file"
    commit_all "$F" "tls $file"
    AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
    if [ $rc -ne 0 ] && grep -q "FAIL \[net-tls-bounds\] $SRC/$file:$line" "$T/out" &&
       [ "$(grep -c "FAIL \[net-tls-bounds\]" "$T/out")" -eq 1 ]; then
      ok "$tag net-tls-bounds fails on $file: ${code:0:36}"
    else
      bad "$tag net-tls-bounds on $file (rc $rc): $(grep FAIL "$T/out" | head -2)"
    fi
  done
  fixdir "ntb-ok"; mkfixture "$F"
  printf '%s\n' '// fixture' '  DeadlineClient<WiFiClientSecure> client;' '  client.setInsecure();' \
    '  client.setHandshakeTimeout(AR_TLS_HANDSHAKE_S);' \
    'static bool y(WiFiClientSecure& client, bool& held);   // a reference, not a client' \
    '// WiFiClientSecure client; in a comment' > "$F/$SRC/net/logos.cpp"
  commit_all "$F" "tls ok"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
  [ $rc -eq 0 ] && ok "$tag net-tls-bounds allows a bounded client, a reference and a comment" ||
    bad "$tag net-tls-bounds allowed cases (rc $rc): $(grep FAIL "$T/out" | head -3)"

  # -- stdio-redirect (security round 3, R3-2): the release ELF check allows a
  # task's fd-based console writes, which are safe only while no stream points
  # at a file. Pointing one there is a single call anywhere in the firmware,
  # in setup() as easily as in a task, so the rule is repo-wide.
  for v in "AirRadar.ino|  freopen(\"/ffat/log\", \"w\", stdout);" \
           "src/svc/web.cpp|  esp_log_set_vprintf(fileLog);" \
           "src/core/state.cpp|  dup2(fd, 1);" \
           "src/net/logos.h|  FILE* f = fdopen(fd, \"w\");" \
           "src/ui/ui_main.cpp|  _freopen_r(r, p, \"a\", stderr);"; do
    file=${v%%|*}; code=${v#*|}
    fixdir "sr"; mkfixture "$F"
    mkdir -p "$(dirname "$F/firmware/AirRadar/$file")"
    # An include first, as for net-task-owner: a broken include test aborts the
    # awk before the hit, and this case fails instead of passing quietly.
    { echo '#include <Arduino.h>'; echo "$code"; } > "$F/firmware/AirRadar/$file"
    commit_all "$F" "redirect $file"
    AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
    if [ $rc -ne 0 ] && grep -q "FAIL \[stdio-redirect\] firmware/AirRadar/$file:2" "$T/out" &&
       [ "$(grep -c "FAIL \[stdio-redirect\]" "$T/out")" -eq 1 ]; then
      ok "$tag stdio-redirect fails on $file: ${code:0:28}"
    else
      bad "$tag stdio-redirect on $file (rc $rc): $(grep FAIL "$T/out" | head -2)"
    fi
  done
  fixdir "sr-ok"; mkfixture "$F"
  mkdir -p "$F/$SRC/svc"
  printf '%s\n' '// never freopen(stdout) or esp_log_set_vprintf() here' \
    'Serial.println("dup2 failed");' 'int myfdopenCount = 0;' 'void x() { Serial.flush(); }' \
    > "$F/$SRC/svc/web.cpp"
  commit_all "$F" "redirect ok"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
  [ $rc -eq 0 ] && ok "$tag stdio-redirect allows comments, strings and longer names" ||
    bad "$tag stdio-redirect allowed cases (rc $rc): $(grep FAIL "$T/out" | head -3)"

  # -- wifi-no-deinit (rule 46, security review I-2): anything that
  # deinitialises Wi-Fi lets the core re-init it with 32 buffers and CSI on,
  # undoing the RX pool bound. Only net/wifi_rxbound.cpp calls esp_wifi_init.
  for v in "AirRadar.ino|  WiFi.mode(WIFI_OFF);" \
           "src/ui/ui_wifi.cpp|  WiFi.mode( WIFI_MODE_NULL );" \
           "src/net/wifi_link.cpp|  WiFi.disconnect(true);" \
           "src/net/wifi_link.h|  WiFi.disconnect(1, false);" \
           "src/svc/web.cpp|  esp_wifi_deinit();" \
           "src/net/feeder.cpp|  esp_wifi_init(&cfg);" \
           "src/ui/ui_main.cpp|  WiFi.enableSTA(false);" \
           "src/core/state.cpp|  WiFi.enableAP(0);" \
           "src/svc/mqtt.cpp|  WiFi.softAPdisconnect(true);" \
           "src/net/enrich.cpp|  WiFi.STA.end();" \
           "src/svc/ota.cpp|  WiFi.useStaticBuffers(true);"; do
    file=${v%%|*}; code=${v#*|}
    fixdir "wd"; mkfixture "$F"
    mkdir -p "$(dirname "$F/firmware/AirRadar/$file")"
    # An include first, as for net-task-owner.
    { echo '#include <Arduino.h>'; echo "$code"; } > "$F/firmware/AirRadar/$file"
    commit_all "$F" "deinit $file"
    AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
    if [ $rc -ne 0 ] && grep -q "FAIL \[wifi-no-deinit\] firmware/AirRadar/$file:2" "$T/out" &&
       [ "$(grep -c "FAIL \[wifi-no-deinit\]" "$T/out")" -eq 1 ]; then
      ok "$tag wifi-no-deinit fails on $file: ${code:0:32}"
    else
      bad "$tag wifi-no-deinit on $file (rc $rc): $(grep FAIL "$T/out" | head -2)"
    fi
  done
  fixdir "wd-ok"; mkfixture "$F"
  mkdir -p "$F/$SRC/net" "$F/$SRC/ui"
  printf '%s\n' '// the core calls esp_wifi_init() after us' \
    'void i() { esp_wifi_init(&cfg); if (!WiFiGenericClass::useStaticBuffers()) {} }' \
    > "$F/$SRC/net/wifi_rxbound.cpp"
  printf '%s\n' '// never WiFi.mode(WIFI_OFF) or disconnect(true) here' \
    'void u() { if (WiFi.getMode() != WIFI_OFF) WiFi.disconnect(false, false); }' \
    'void v() { WiFi.disconnect(); WiFi.mode(WIFI_STA); WiFi.enableSTA(true); }' \
    'void w() { Serial.println("esp_wifi_deinit() would undo rule 46"); int mode = 0; (void)mode; }' \
    'void x() { WiFi.disconnect(true_ish); WiFi.mode(WIFI_OFFLINE_X); }' \
    > "$F/$SRC/ui/ui_wifi.cpp"
  commit_all "$F" "deinit ok"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
  [ $rc -eq 0 ] && ok "$tag wifi-no-deinit allows the owner, getters, comments, strings, STA mode and longer names" ||
    bad "$tag wifi-no-deinit allowed cases (rc $rc): $(grep FAIL "$T/out" | head -3)"

  # -- pages-scope: Pages publishes the repo root minus _config.yml's exclude list,
  # so a file added at the root later would go live unless this notices. --------
  pscase() {  # label  expected-FAIL-text-or-"ok"  then the setup command words
    local label=$1 want=$2; shift 2
    fixdir "pgs"; mkfixture "$F"; (cd "$F" && "$@") || { bad "$tag pages-scope setup for $label"; return; }
    commit_all "$F" "$label"
    AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
    if [ "$want" = ok ]; then
      [ $rc -eq 0 ] && ok "$tag pages-scope passes: $label" || bad "$tag pages-scope $label (rc $rc): $(grep FAIL "$T/out" | head -2)"
    elif [ $rc -ne 0 ] && grep -q "FAIL \[pages-scope\] $want" "$T/out" && [ "$(grep -c "FAIL \[pages-scope\]" "$T/out")" -eq 1 ]; then
      ok "$tag pages-scope fails: $label"
    else
      bad "$tag pages-scope $label (rc $rc): $(grep FAIL "$T/out" | head -2)"
    fi
  }
  printf '%s\n' '<!doctype html>' '<meta http-equiv="Content-Security-Policy" content="default-src '"'none'"'">' > "$T/rootpage.html"
  pscase "a new root file" "NOTES.md: tracked at the root" sh -c 'echo x > NOTES.md'
  pscase "a new root directory" "extras: tracked at the root" sh -c 'mkdir extras && echo x > extras/a.txt'
  pscase "a new file under docs/ when docs is not listed" "docs: tracked at the root" sh -c 'mkdir docs && echo x > docs/a.md'
  pscase "no _config.yml" "_config.yml: missing" git rm -q _config.yml
  pscase "an exclude that hides the installer" "flasher: excluded, but it is what Pages serves" \
    sh -c 'printf "  - flasher\n" >> _config.yml'
  pscase "an exclude that hides the root page" "index.html: excluded, but it is what Pages serves" \
    sh -c "cp $T/rootpage.html index.html; printf '  - index.html\\n' >> _config.yml"
  pscase "flasher/README.md left out of the list" "flasher/README.md: tracked and not excluded" \
    sh -c 'echo x > flasher/README.md; grep -v "flasher/README.md" _config.yml > c && mv c _config.yml'
  pscase "an exclude written as a flow list" "_config.yml:[0-9]*: " \
    sh -c 'printf "exclude: [README.md, tools, desktop, firmware]\n" > _config.yml'
  # The ways round the exclude list (security review M-2).
  pscase "a tracked .nojekyll" ".nojekyll: " sh -c 'touch .nojekyll'
  pscase "a tracked .well-known directory" ".well-known: " sh -c 'mkdir .well-known && echo x > .well-known/security.txt'
  pscase "a tracked .htaccess" ".htaccess: " sh -c 'echo x > .htaccess'
  pscase "an include key" "_config.yml:[0-9]*: " sh -c 'printf "include:\n  - docs\n" >> _config.yml'
  pscase "an include key written inline" "_config.yml:[0-9]*: " sh -c 'printf "include: [docs]\n" >> _config.yml'
  pscase "any other key" "_config.yml:[0-9]*: " sh -c 'printf "title: x\n" >> _config.yml'
  pscase "Markdown under flasher/" "flasher/NOTES.md: " sh -c 'echo x > flasher/NOTES.md'
  pscase "Markdown deeper under flasher/" "flasher/vendor/x/NOTES.markdown: " sh -c 'mkdir -p flasher/vendor/x && echo x > flasher/vendor/x/NOTES.markdown'
  pscase "Markdown under LICENSES/" "LICENSES/a.md: " sh -c 'mkdir LICENSES && echo x > LICENSES/a.md'
  pscase "front matter in a script under flasher/" "flasher/page.js: front matter" sh -c 'printf -- "---\nlayout: default\n---\nx\n" > flasher/page.js'
  pscase "front matter in a text file under LICENSES/" "LICENSES/a.txt: front matter" sh -c 'mkdir LICENSES && printf -- "---\ntitle: x\n---\nx\n" > LICENSES/a.txt'
  pscase "front matter in the root page" "index.html: front matter" sh -c 'printf -- "---\n---\n<p>x</p>\n" > index.html'
  pscase "an underscore directory" "_layouts: " sh -c 'mkdir _layouts && echo x > _layouts/default.html'
  pscase "plain files under the served directories" ok \
    sh -c 'echo x > flasher/extra.css; mkdir LICENSES && echo x > LICENSES/a.txt; echo x > flasher/data.json; echo x > .gitattributes'
  # Round 3 (M-2b): accept only what is known to be good. Served directories
  # hold only allowlisted file types and nothing that starts with front matter;
  # _config.yml has exactly one shape.
  for ext in mkd mkdn mkdown MD markdown textile rst adoc; do
    pscase "a .$ext file under flasher/" "flasher/n.$ext: " sh -c "echo x > flasher/n.$ext"
  done
  pscase "an unknown extension under LICENSES/" "LICENSES/a.md.txt.erb: " sh -c 'mkdir LICENSES && echo x > LICENSES/a.md.txt.erb'
  pscase "an extensionless file that is not named" "flasher/vendor/x/README: " sh -c 'mkdir -p flasher/vendor/x && echo x > flasher/vendor/x/README'
  pscase "front matter, trailing spaces" "flasher/p.json: front matter" sh -c 'printf -- "---  \nlayout: x\n---\n" > flasher/p.json'
  pscase "front matter, trailing tab" "flasher/p.txt: front matter" sh -c 'printf -- "---\t\nlayout: x\n---\n" > flasher/p.txt'
  pscase "front matter, text after the dashes" "flasher/p.css: front matter" sh -c 'printf -- "--- # x\n---\n" > flasher/p.css'
  pscase "front matter after a byte-order mark" "flasher/p.js: front matter" sh -c 'printf -- "\357\273\277---\nlayout: x\n---\n" > flasher/p.js'
  pscase "front matter, CRLF" "flasher/p.map: front matter" sh -c 'printf -- "---\r\nx: y\r\n---\r\n" > flasher/p.map'
  pscase "a quoted key" "_config.yml:[0-9]*: " sh -c 'printf "\"include\": [docs]\n" >> _config.yml'
  pscase "a single-quoted key" "_config.yml:[0-9]*: " sh -c "printf \"'include': [docs]\\n\" >> _config.yml"
  pscase "a second exclude key" "_config.yml:[0-9]*: " sh -c 'printf "exclude: []\n" >> _config.yml'
  pscase "an inline list" "_config.yml:[0-9]*: " sh -c 'printf "exclude: [README.md, tools, desktop, firmware]\n" > _config.yml'
  pscase "a YAML anchor" "_config.yml:[0-9]*: " sh -c 'printf "  - &a docs\n" >> _config.yml'
  pscase "a YAML alias" "_config.yml:[0-9]*: " sh -c 'printf "  - *a\n" >> _config.yml'
  pscase "a document separator" "_config.yml:[0-9]*: " sh -c 'printf -- "---\n" >> _config.yml'
  pscase "a tab-indented item" "_config.yml:[0-9]*: " sh -c 'printf "\t- docs\n" >> _config.yml'
  pscase "a quoted item" "_config.yml:[0-9]*: " sh -c 'printf "  - \"docs\"\n" >> _config.yml'
  pscase "a trailing comment on an item" "_config.yml:[0-9]*: " sh -c 'printf "  - docs # why\n" >> _config.yml'
  pscase "a config that does not start with exclude" "_config.yml:[0-9]*: " sh -c 'printf "plugins: []\nexclude:\n  - README.md\n" > _config.yml'
  # Round 4 (M-2c, L-3). _config.yml is printable ASCII and line feeds only:
  # YAML keeps a non-breaking or wide space as part of a name, so an item that
  # looks like "tools" would exclude nothing. Under LICENSES/ only .txt is
  # served, and the only HTML pages served are the two the CSP rules check.
  pscase "an item ending in a wide space (U+3000)" "_config.yml:[0-9]*: " sh -c 'printf "  - docs\343\200\200\n" >> _config.yml'
  pscase "an item ending in a no-break space (U+00A0)" "_config.yml:[0-9]*: " sh -c 'printf "  - docs\302\240\n" >> _config.yml'
  pscase "an item with a no-break space inside" "_config.yml:[0-9]*: " sh -c 'printf "  -\302\240docs\n" >> _config.yml'
  pscase "a CRLF line ending" "_config.yml:[0-9]*: " sh -c 'printf "  - docs\r\n" >> _config.yml'
  pscase "a non-ASCII character in a comment" "_config.yml:[0-9]*: " sh -c 'printf "# caf\303\251\n" >> _config.yml'
  pscase "a form feed" "_config.yml:[0-9]*: " sh -c 'printf "  - docs\014\n" >> _config.yml'
  pscase "an HTML file under LICENSES/" "LICENSES/a.html: " sh -c 'mkdir LICENSES && printf "<p>x</p>\n" > LICENSES/a.html'
  pscase "a script under LICENSES/" "LICENSES/a.js: " sh -c 'mkdir LICENSES && echo x > LICENSES/a.js'
  pscase "a named extensionless file under LICENSES/" "LICENSES/SHA256SUMS: " sh -c 'mkdir LICENSES && echo x > LICENSES/SHA256SUMS'
  pscase "a second page under flasher/" "flasher/other.html: " sh -c 'printf "<p>x</p>\n" > flasher/other.html'
  pscase "a page deeper under flasher/" "flasher/sub/index.html: " sh -c 'mkdir -p flasher/sub && printf "<p>x</p>\n" > flasher/sub/index.html'
  ps_allowed_ok() {   # runs inside the fixture
    mkdir -p flasher/sub LICENSES
    for e in css js json txt map; do echo x > "flasher/f.$e"; done
    echo x > flasher/f.bin; shasum -a 256 flasher/f.bin > flasher/f.bin.sha256
    python3 -c "import base64;open('flasher/f.png','wb').write(base64.b64decode('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR4nGP4//8/AwAI/AL+XJ/P2QAAAABJRU5ErkJggg=='))"
    echo x > flasher/sub/LICENSE; echo x > flasher/sub/SHA256SUMS; echo x > LICENSES/a.txt
    printf '\n# a comment\n\n   # an indented one\n  - CHANGELOG.md\n' >> _config.yml
  }
  pscase "every allowed type, the named extensionless files, comments and blanks" ok ps_allowed_ok
  pscase "a root file that is listed" ok sh -c 'echo x > NOTES.md; printf "  - NOTES.md\n" >> _config.yml'
  pscase "a listed directory with a trailing slash" ok sh -c 'mkdir docs && echo x > docs/a.md; printf "  - docs/\n" >> _config.yml'
  pscase "the served paths, a dotfile and a path listed ahead of time" ok \
    sh -c "cp $T/rootpage.html index.html; echo x > LICENSE; mkdir LICENSES && echo x > LICENSES/a.txt; echo x > .editorconfig; printf \"  - CHANGELOG.md\\n\" >> _config.yml"

  # -- flasher-cdn: a canonical link is a pointer, not a load; every other remote
  # script or link, on one line or across several, still fails. -------------------
  CSPM='<meta http-equiv="Content-Security-Policy" content="default-src '"'none'"'; script-src '"'self'"'">'
  fixdir "cdn-ok"; mkfixture "$F"
  printf '%s\n' '<!doctype html>' "$CSPM" '<link rel="canonical" href="https://example.invalid/flasher/">' \
    '<link href="https://example.invalid/flasher/" rel=canonical>' "<LINK REL='Canonical' HREF='https://example.invalid/'>" '<script type="module" src="./hashes.js"></script>' \
    > "$F/flasher/index.html"
  commit_all "$F" "canonical"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
  [ $rc -eq 0 ] && ok "$tag flasher-cdn allows a canonical link" ||
    bad "$tag flasher-cdn on a canonical link (rc $rc): $(grep FAIL "$T/out" | head -2)"
  for v in '<link rel="stylesheet" href="https://example.invalid/a.css">' \
           '<link rel="canonical" href="https://example.invalid/"><script src="https://example.invalid/a.js"></script>' \
           '<link rel="canonical stylesheet" href="https://example.invalid/a.css">' \
           '<script type="module"
  src="//example.invalid/a.js"></script>' \
           '<link rel="preload" href="http://example.invalid/a.js" as="script">' \
           '<link data-rel="canonical" rel="stylesheet" href="https://example.invalid/x.css">' \
           '<LINK DATA-REL="canonical" REL="stylesheet" HREF="https://example.invalid/x.css">' \
           "<link data-rel='canonical' rel='stylesheet' href='https://example.invalid/x.css'>" \
           '<link data-rel=canonical rel=stylesheet href=https://example.invalid/x.css>' \
           '<link title="rel=canonical" rel="stylesheet" href="https://example.invalid/x.css">' \
           '<link rel="canonical" rel="stylesheet" href="https://example.invalid/x.css">' \
           '<link rel="stylesheet" rel="canonical" href="https://example.invalid/x.css">' \
           '<link rel="canonical" data-x="rel=stylesheet" href="https://example.invalid/x.css"><link href="https://example.invalid/y.css" rel="stylesheet">' \
           '<link rel="" href="https://example.invalid/x.css">'; do
    fixdir "cdn"; mkfixture "$F"
    printf '%s\n' '<!doctype html>' "$CSPM" "$v" > "$F/flasher/index.html"; commit_all "$F" "remote"
    AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
    if [ $rc -ne 0 ] && grep -q "FAIL \[flasher-cdn\] flasher/index.html:3" "$T/out"; then
      ok "$tag flasher-cdn fails on: $(printf %s "$v" | head -1 | cut -c1-48)"
    else
      bad "$tag flasher-cdn on '$(printf %s "$v" | head -1 | cut -c1-48)' (rc $rc): $(grep FAIL "$T/out" | head -2)"
    fi
  done

  # -- the root page (index.html) is held to the flasher's page rules: it is served
  # from the same origin. ----------------------------------------------------
  ROOTCSP='<meta http-equiv="Content-Security-Policy" content="default-src '"'none'"'; style-src '"'self'"'">'
  fixdir "rootpg-ok"; mkfixture "$F"
  printf '%s\n' '<!doctype html>' "$ROOTCSP" '<link rel="stylesheet" href="./flasher/style.css">' > "$F/index.html"
  commit_all "$F" "root page"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
  [ $rc -eq 0 ] && ok "$tag a clean root index.html passes" ||
    bad "$tag a clean root index.html (rc $rc): $(grep FAIL "$T/out" | head -2)"
  fixdir "rootpg-cdn"; mkfixture "$F"
  printf '%s\n' '<!doctype html>' "$ROOTCSP" '<script src="https://example.invalid/a.js"></script>' > "$F/index.html"
  commit_all "$F" "root page script"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
  [ $rc -ne 0 ] && grep -q "FAIL \[flasher-cdn\] index.html:3" "$T/out" && ok "$tag flasher-cdn covers the root index.html" ||
    bad "$tag flasher-cdn on a root index.html (rc $rc): $(grep FAIL "$T/out" | head -2)"
  for v in "missing:" "loose:<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; script-src 'unsafe-inline'\">" \
           "open:<meta http-equiv=\"Content-Security-Policy\" content=\"default-src *\">"; do
    fixdir "rootpg-csp"; mkfixture "$F"
    printf '%s\n' '<!doctype html>' "${v#*:}" > "$F/index.html"; commit_all "$F" "root page csp"
    AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
    [ $rc -ne 0 ] && grep -q "FAIL \[flasher-csp\] index.html:" "$T/out" && ok "$tag flasher-csp covers the root index.html (${v%%:*})" ||
      bad "$tag flasher-csp on a ${v%%:*} root CSP (rc $rc): $(grep FAIL "$T/out" | head -2)"
  done

  # -- L10: an identifier inside a flasher binary must fail the gate ----------------
  fixdir "l10"; mkfixture "$F"
  mkbin "$F/flasher/fw.bin" "$ID1"
  git -C "$F" add -f flasher/fw.bin flasher/fw.bin.sha256; commit_all "$F" "bin"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
  [ $rc -ne 0 ] && grep -q "FAIL \[bin-strings\] flasher/fw.bin: private identifier (entry #1)" "$T/out" &&
    ok "$tag L10 identifier in a binary fails" || bad "$tag L10 identifier in a binary passed"
  mkbin "$F/flasher/fw.bin" "$ID2"; commit_all "$F" "bin2"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
  grep -q "FAIL \[bin-strings\] flasher/fw.bin: private identifier (entry #2)" "$T/out" &&
    ok "$tag L10 regex entry in a binary fails" || bad "$tag L10 regex entry in a binary passed"
  leaks && bad "$tag L10 printed a matched value"

  # -- L11: --require-private fails closed on a missing, empty or comment-only list
  fixdir "l11"; mkfixture "$F"
  : > "$T/empty.txt"
  printf '# only a comment\n\n#another\n' > "$T/comments.txt"
  for case in "missing:$T/none.txt" "empty:$T/empty.txt" "comment-only:$T/comments.txt"; do
    what=${case%%:*}; list=${case#*:}
    AR_PRIVATE_IDENTIFIERS="$list" gate "$SH" "$F" --require-private
    if [ $rc -ne 0 ] && grep -q "FAIL \[private-id\]" "$T/out" && ! grep -q "unbound variable" "$T/out"; then
      ok "$tag L11 --require-private fails when the list is $what"
    else
      bad "$tag L11 --require-private when the list is $what (rc $rc): $(tail -2 "$T/out")"
    fi
    grep -qF "$T/" "$T/out" && bad "$tag L11 printed the list's path"
  done
  # Without --require-private an empty list is a warning, not a crash (bash 3.2).
  AR_PRIVATE_IDENTIFIERS="$T/empty.txt" gate "$SH" "$F"
  [ $rc -eq 0 ] && grep -q "WARNING private-id" "$T/out" && ok "$tag L11 an empty list without --require-private warns" ||
    bad "$tag L11 empty list without --require-private (rc $rc): $(tail -2 "$T/out")"
  # A pinned entry count catches a list that is present but not the right one.
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" AR_PRIVATE_IDENTIFIERS_COUNT=3 gate "$SH" "$F" --require-private
  [ $rc -ne 0 ] && grep -q "FAIL \[private-id\]" "$T/out" && ok "$tag L11 a wrong entry count fails" ||
    bad "$tag L11 a wrong entry count passed"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" AR_PRIVATE_IDENTIFIERS_COUNT=2 gate "$SH" "$F" --require-private
  [ $rc -eq 0 ] && ok "$tag L11 the right entry count passes" || bad "$tag L11 the right entry count failed"

  # -- outside a git checkout every git grep fails: that must not read as clean
  fixdir "export"; mkfixture "$F"; rm -rf "$F/.git"
  echo "feeder at $PRIV_IP" >> "$F/README.md"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
  if [ $rc -ne 0 ] && grep -q "FAIL \[git\]" "$T/out" && ! grep -q "policy-check: clean" "$T/out"; then
    ok "$tag an export that is not a git checkout fails"
  else
    bad "$tag an export that is not a git checkout (rc $rc): $(tail -1 "$T/out")"
  fi
  leaks && bad "$tag the export case printed a matched value"
  grep -qF "$F" "$T/out" && bad "$tag the export case printed the tree's path"

  # -- an invalid regex entry is an error, not "no match" -------------------------
  fixdir "badre"; mkfixture "$F"
  mkbin "$F/flasher/fw.bin" "nothing-listed"
  git -C "$F" add -f flasher/fw.bin flasher/fw.bin.sha256; commit_all "$F" "bin"
  printf '%s\n%s\n' "$ID1" 're:okapi-([a-z' > "$T/badre.txt"
  AR_PRIVATE_IDENTIFIERS="$T/badre.txt" gate "$SH" "$F" --require-private
  if [ $rc -ne 0 ] && grep -q "FAIL \[private-id\].*entry #2" "$T/out" &&
     grep -q "FAIL \[bin-strings\].*entry #2" "$T/out"; then
    ok "$tag an invalid regex entry fails, in text and in binaries"
  else
    bad "$tag an invalid regex entry (rc $rc): $(grep FAIL "$T/out" | head -2)"
  fi
  grep -qF "okapi-([a-z" "$T/out" && bad "$tag the invalid entry was printed"

  # -- the vendor bundle is excluded from the identifier check only ----------------
  fixdir "vendor"; mkfixture "$F"
  mkdir -p "$F/flasher/vendor/pkg"
  printf 'var a="%s";\nvar b="%s";\nvar c="%s";\n' "$PRIV_IP" "$HOST_PATH" "$ID1" > "$F/flasher/vendor/pkg/x.js"
  (cd "$F/flasher/vendor/pkg" && shasum -a 256 x.js > SHA256SUMS)
  commit_all "$F" "vendor"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F"
  grep -q "FAIL \[private-ip\] flasher/vendor/pkg/x.js:1" "$T/out" &&
    ok "$tag a private address in the vendor bundle fails" || bad "$tag a private address in vendor passed"
  grep -q "FAIL \[host-path\] flasher/vendor/pkg/x.js:2" "$T/out" &&
    ok "$tag a host path in the vendor bundle fails" || bad "$tag a host path in vendor passed"
  grep -q "FAIL \[private-id\] flasher/vendor" "$T/out" &&
    bad "$tag the identifier check scanned the vendor bundle" ||
    ok "$tag the identifier check still skips the vendor bundle"
  leaks && bad "$tag the vendor case printed a matched value"

  # -- --commits RANGE scans commit messages ------------------------------------------
  fixdir "msgs"; mkfixture "$F"
  base=$(git -C "$F" rev-parse HEAD)
  echo a >> "$F/README.md"; commit_all "$F" "docs: tidy

feeder lives at $PRIV_IP"
  c1=$(git -C "$F" rev-parse --short=12 HEAD)
  echo b >> "$F/README.md"; commit_all "$F" "fix: built in $HOST_PATH near $ID2"
  c2=$(git -C "$F" rev-parse --short=12 HEAD)
  echo c >> "$F/README.md"; commit_all "$F" "chore: nothing to see"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F" --commits "$base..HEAD"
  if [ $rc -ne 0 ] && grep -q "FAIL \[commit-msg\] $c1: private address" "$T/out" &&
     grep -q "FAIL \[commit-msg\] $c2: host path" "$T/out" &&
     grep -q "FAIL \[commit-msg\] $c2: private identifier (entry #2)" "$T/out" &&
     [ "$(grep -c "FAIL" "$T/out")" -eq 3 ]; then
    ok "$tag --commits reports each message hit by commit and rule"
  else
    bad "$tag --commits (rc $rc): $(grep -c FAIL "$T/out") FAIL line(s): $(head -3 "$T/out")"
  fi
  leaks && bad "$tag --commits printed a matched value"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F" --commits "HEAD~1..HEAD"
  [ $rc -eq 0 ] && grep -q "commit messages clean" "$T/out" && ok "$tag --commits passes clean messages" ||
    bad "$tag --commits on a clean message (rc $rc): $(tail -1 "$T/out")"
  AR_PRIVATE_IDENTIFIERS="$T/ids.txt" gate "$SH" "$F" --commits "no-such-ref..HEAD"
  [ $rc -ne 0 ] && grep -q "FAIL \[commit-msg\]" "$T/out" && ok "$tag --commits fails on a bad range" ||
    bad "$tag --commits on a bad range (rc $rc)"
  AR_PRIVATE_IDENTIFIERS="$T/empty.txt" gate "$SH" "$F" --commits "HEAD~1..HEAD" --require-private
  [ $rc -ne 0 ] && ok "$tag --commits --require-private fails on an empty list" ||
    bad "$tag --commits --require-private on an empty list passed"
done

# Review N6: -h printed a fixed line range and cut the header mid-paragraph.
# It must print the whole leading comment block: its last line is the one
# just before the first line of code.
helptest() {  # script path, label
  local want got
  want=$(awk 'NR>=5 && /^#/{l=$0} NR>=5 && !/^#/{print l; exit}' "$1" | sed 's/^# \{0,1\}//')
  got=$(bash "$1" -h 2>&1 | tail -1 | sed 's/^# \{0,1\}//')
  [ -n "$want" ] && [ "$got" = "$want" ] && ok "$2 -h prints its whole header" ||
    bad "$2 -h stops at '$got', the header ends at '$want'"
}
helptest "$ROOT/tools/policy-check.sh" policy-check.sh

[ $fails -eq 0 ] && echo "policy-check tests: all passed" || echo "policy-check tests: $fails failed"
exit $((fails > 0))
