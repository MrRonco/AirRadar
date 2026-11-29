#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
#
# policy-check.sh -- repo-policy gate. Run locally before a commit and in CI.
#
#   tools/policy-check.sh [--require-private]
#   tools/policy-check.sh --commits BASE..HEAD [--require-private]
#
# The second form checks the MESSAGES of the commits in the range (git
# rev-list syntax) against the private-ip, host-path and private-id rules,
# instead of the tree; it reports the abbreviated commit id and the rule.
#
# Fails on anything this public repo must never carry. It prints the check,
# file and line of every hit, NEVER the matched text: a gate that echoed what
# it found would publish it in a CI log.
#
#   private-ip      RFC 1918 addresses in tracked text (dotted, and the
#                   IPAddress(a, b, c, d) comma form), outside ALLOW_PRIVATE
#   host-path       /Users/<name>, /home/<name>, C:\Users\<name> in tracked text
#   private-id      any entry of the out-of-repo identifier list (below)
#   flasher-cdn     a third-party origin in a flasher <script>/<link> (a
#                   rel=canonical link is not a load), or a CDN name anywhere
#                   in the flasher's own HTML/JS; the root index.html is
#                   covered too
#   flasher-csp     flasher/index.html or the root index.html without a CSP
#                   meta tag, or a CSP that allows inline or eval'd script
#   pages-scope     what GitHub Pages would publish. Pages serves the repo root
#                   except what _config.yml's exclude list names, so this is an
#                   ALLOWLIST: it accepts only what is known to be good and fails
#                   the rest. (1) _config.yml has one shape: after blank and
#                   comment lines, the first line is `exclude:` and every other
#                   line is `  - plain/path`; a second key, a quoted key, an
#                   inline list, `---`, a tab, an anchor or a quoted item fails,
#                   and so does any byte that is not printable ASCII or a line
#                   feed, comments included (YAML keeps a no-break or wide
#                   space as part of a name).
#                   (2) Every tracked top-level path is excluded or one of the
#                   four served on purpose (flasher/, LICENSE, LICENSES/,
#                   index.html); a served path is never excluded; flasher/README.md
#                   is excluded. (3) .nojekyll, .well-known, .htaccess and
#                   underscore paths other than _config.yml fail; other dot paths
#                   are not published and are skipped. (4) Under a served path
#                   only .html .css .js .json .bin .sha256 .png .txt .map (lower
#                   case) and the names LICENSE and SHA256SUMS are accepted, and
#                   no file may start with `---` (a byte-order mark is skipped).
#                   Under LICENSES/ only .txt is accepted. The only .html
#                   accepted anywhere are index.html and flasher/index.html,
#                   the two pages flasher-csp and flasher-cdn check.
#                   NOT seen: the Pages source or an Actions deploy set in the
#                   repo settings, symlinks, a file that is not tracked or is
#                   generated at build time, what a file's bytes do once served
#                   (an allowed .html or .js is not inspected here; flasher-cdn
#                   and the CSP cover those), and a change to the allowlists in
#                   this function itself, which review holds
#   flasher-vendor  a vendored file missing from, or differing from, SHA256SUMS
#   flasher-hash    flasher/*.bin.sha256 not matching the image beside it
#   bin-strings     a host path (or private identifier) in flasher/*.bin
#   png-meta        a docs/img PNG with any chunk beyond pixels, or bytes after IEND
#   leaked-blob     a tracked file whose blob is a known leaked capture
#   demo-home       the harness or tintpreview.py moved off desktop/demo_home.h,
#                   or a firmware default stopped being neutral
#   internal-docs   a file that .gitignore keeps private is tracked anyway
#   map-reject      a flash operation (remove, rename, write open, wipe, key
#                   write, queued write, flash note) on the map cache's load
#                   and reject path in net/maptiles.cpp: the REJECT branch of
#                   cacheLoad(), cacheHas() and cacheClassify(); or one of
#                   those regions, or the file, gone
#   fatfs-owner     a filesystem or flash operation -- FFat, LittleFS, SPIFFS,
#                   a raw partition or flash write, VFS/FatFs calls, a /ffat
#                   path, an FS header, a second mount, a flash-gate call -- in
#                   firmware/AirRadar code outside net/maptiles.cpp and
#                   net/fscache.{cpp,h}: the map cache is the only FATFS user
#                   (rule 22, v7.3.0). A tripwire with known gaps, listed at
#                   the rule; it does not prove the property
#   wifi-no-deinit  a Wi-Fi deinit, mode OFF/NULL, disconnect(true), enable
#                   STA/AP(false), softAPdisconnect(true), STA.end(), the
#                   useStaticBuffers() setter, or esp_wifi_init() outside
#                   net/wifi_rxbound.cpp, in firmware code (rule 46)
#   core-lock       firmware/AirRadar/build_opt.h without rule 42's two
#                   redirects, or src/net/dns_lock.cpp missing or not
#                   defining their targets. The linked image is proved by
#                   tests/release/dns-clear-locked.sh; this keeps the source
#                   from losing them between releases
#
# The private identifier list
# ---------------------------
# The owner's real values -- coordinates in several forms, addresses, network
# names, the account name -- live in a file OUTSIDE the repo, named by
# $AR_PRIVATE_IDENTIFIERS (default ~/.config/airradar/private-identifiers.txt,
# mode 0600; in CI, a secret written to a temp file). One entry per line;
# "re:<ERE>" is a regular expression, anything else a literal; matching is
# case-insensitive; a tab followed by "#? note" is a comment; '#' lines are
# skipped. Hits are reported by entry NUMBER only.
# Without the file, or with a file that has no entries, the check is skipped
# with a warning, or fails with --require-private (use that in CI, where the
# secret must be present: an unset secret writes an EMPTY file). Set
# AR_PRIVATE_IDENTIFIERS_COUNT to the expected number of entries to also fail
# on a list that is present but is not the right one.
set -uo pipefail

REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$REPO" || exit 2
# Nearly every check reads tracked files through git. Outside a checkout (a
# `git archive` export, a tarball) each one would find nothing and the gate
# would report "clean" over a tree it never looked at (leak review r2).
if [ "$(git rev-parse --show-toplevel 2>/dev/null)" != "$(pwd -P)" ]; then
  echo "FAIL [git] this tree is not the top of a git checkout: nothing could be checked"
  echo "policy-check: 1 failure(s)"
  exit 1
fi

REQUIRE_PRIVATE=0
COMMITS=""
while [ $# -gt 0 ]; do
  case "$1" in
    --require-private) REQUIRE_PRIVATE=1; shift ;;
    --commits)
      [ -n "${2:-}" ] || { echo "policy-check: --commits needs a range (base..head)" >&2; exit 2; }
      COMMITS=$2; shift 2 ;;
    -h|--help) awk 'NR>=5 && !/^#/{exit} NR>=5' "$0"; exit 0 ;;   # the whole header, however long
    *) echo "policy-check: unknown argument $1" >&2; exit 2 ;;
  esac
done

# Private addresses that are allowed because they are documented placeholders.
# Empty on purpose: the docs use RFC 5737 ranges (192.0.2.0/24, 198.51.100.0/24,
# 203.0.113.0/24), which are not private and need no exception. Adding an entry
# here needs a reviewed reason.
ALLOW_PRIVATE=()

# Blob-id prefixes of captures the leak hunt (2026-11-06) found to carry real
# data. If one of these is ever re-added, by a revert or a cherry-pick, fail.
LEAKED_BLOBS=(4a4e0c3e 7d412903 f4458cb0 e005a7f3 c1582b6b 0ec22696 c34f1391
  b494cd2d ab42a00b 5a71e3d3 677c7c0f 72913af2 2b3ef587 fa2f2009 d2c911f3
  47e94946 641e8939 f139f1f8 df000a6c 9478119f 75d33b3b 7aa09c78 179c0d2b
  91bde4a6 4d656c9d 6b3aea6c)

csp_verdict() {
  python3 - "$1" <<'PY'
import re, sys
html = open(sys.argv[1], encoding="utf-8").read()
m = re.search(r'<meta\s+http-equiv=(["\'])Content-Security-Policy\1\s+content=(["\'])(.*?)\2', html, re.I | re.S)
if not m: print("missing"); sys.exit()
d = {}
for part in m.group(3).split(";"):
    w = part.split()
    if w: d[w[0].lower()] = w[1:]
script = d.get("script-src", d.get("default-src"))
if script is None: print("no script-src or default-src")
elif any(t in ("'unsafe-inline'", "'unsafe-eval'", "*", "data:", "http:", "https:") for t in script): print("script-src too loose")
elif any(t.startswith(("http", "//")) for t in script): print("script-src names a remote origin")
elif d.get("default-src") != ["'none'"]: print("default-src is not 'none'")
else: print("ok")
PY
}

# remote_loads FILE -- the line of every <script> or <link> tag that points at
# another origin (a src or href starting http:, https: or //), tags spread over
# several lines included. A link whose rel is exactly "canonical" is a pointer
# for crawlers, not a load, and is not reported.
remote_loads() {
  python3 - "$1" <<'PY'
import re, sys
html = open(sys.argv[1], encoding="utf-8").read()
for m in re.finditer(r"<(script|link)\b[^>]*>", html, re.I):
    tag = m.group(0)
    if not re.search(r"""\b(?:src|href)\s*=\s*["']?\s*(?:https?:)?//""", tag, re.I): continue
    # The exemption is exact: a link whose attributes, read as a browser reads
    # them (quoted values stay whole), hold exactly one attribute NAMED rel and
    # whose whole value is canonical. data-rel, title="rel=..." and a second
    # rel do not count.
    attrs = re.findall(r"""([^\s"'=<>/]+)(?:\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s"'>]+)))?""", tag[len(m.group(1)) + 1:])
    rels = [(a[1] or a[2] or a[3]).strip().lower() for a in attrs if a[0].lower() == "rel"]
    if m.group(1).lower() == "link" and rels == ["canonical"]: continue
    print(html.count("\n", 0, m.start()) + 1)
PY
}

# pages_scope_verdict -- what Pages would publish, judged from _config.yml and
# the tracked paths (it asks git itself: its stdin is the script). Prints
# "<path>: <reason>" per problem. Pages (Jekyll) publishes every file that is
# not dot-prefixed, not underscore-prefixed and not in `exclude`, so an
# exclude list is a denylist: a root path added later is published silently
# unless this fails it. Only a block list is read; any other form is refused
# rather than guessed at.
pages_scope_verdict() {
  python3 - "$1" <<'PY'
import re, subprocess, sys
SERVED = {"flasher", "LICENSE", "LICENSES", "index.html"}
# What may sit under a served path: file types known to be inert when copied
# as they are, and the two extensionless names the vendored bundle carries.
# Anything else fails, which covers every Markdown spelling Jekyll knows or adds.
ALLOWED_EXT = {".html", ".css", ".js", ".json", ".bin", ".sha256", ".png", ".txt", ".map"}
ALLOWED_NAMES = {"LICENSE", "SHA256SUMS"}
# LICENSES/ holds licence texts and nothing else.
LICENSES_EXT = {".txt"}
# The only HTML pages served are the two that flasher-csp and flasher-cdn
# check. Another page would be published with no CSP rule looking at it.
SERVED_HTML = {"index.html", "flasher/index.html"}
cfg = sys.argv[1]
try:
    rawb = open(cfg, "rb").read()
except OSError:
    print("_config.yml: missing (without it Pages publishes the whole repository)"); sys.exit()
# Printable ASCII and line feeds only, comments included. YAML keeps a
# no-break or wide space as part of a name, so "tools" followed by one would
# exclude nothing, and it reads other characters as line breaks that this
# check would not. Refusing every such byte is simpler than modelling YAML.
odd = [n for n, lb in enumerate(rawb.split(b"\n"), 1) if any(c < 0x20 or c > 0x7e for c in lb)]
for n in odd:
    print(f"_config.yml:{n}: a byte outside printable ASCII (a tab, a carriage return, a no-break or wide space, any non-ASCII character)")
if odd: sys.exit()
raw = rawb.decode("ascii").split("\n")
# _config.yml has exactly one shape: after blank and comment lines go, the
# first line is `exclude:` and every other line is a plain list item.
# Anything else (a second key, a quoted key, an inline list, a document
# separator, a tab, an anchor, a quoted item) fails, and nothing more is read.
body = [(n, ln.rstrip(" ")) for n, ln in enumerate(raw, 1) if ln.strip(" ") and not ln.lstrip(" ").startswith("#")]
bad = []
if not body or body[0][1] != "exclude:":
    bad.append((body[0][0] if body else 1, "the first line must be exactly `exclude:`"))
for n, ln in (body[1:] if not bad else []):
    if not re.fullmatch(r"  - [A-Za-z0-9_./-]+", ln):
        bad.append((n, "not a plain list item (`  - path`)"))
for n, why in bad: print(f"_config.yml:{n}: {why}")
if bad: sys.exit()
listed = {ln[4:].rstrip("/") for _, ln in body[1:]}
for e in sorted(listed & (SERVED | {"_config.yml"})):
    print(f"{e}: excluded, but it is what Pages serves")
tracked = subprocess.run(["git", "ls-files"], capture_output=True, text=True, check=True).stdout.splitlines()
if "flasher/README.md" in tracked and "flasher/README.md" not in listed:
    print("flasher/README.md: tracked and not excluded")
# Dot-prefixed paths are skipped by Jekyll, except these, which it publishes
# (.nojekyll also switches Jekyll off, so everything is served raw).
PUBLISHED_DOT = {".nojekyll", ".well-known", ".htaccess"}
for top in sorted({t.split("/", 1)[0] for t in tracked}):
    if top in PUBLISHED_DOT:
        print(f"{top}: a dot path that Pages publishes or that changes what it publishes"); continue
    if top.startswith("."): continue
    if top.startswith("_"):
        if top != "_config.yml": print(f"{top}: an underscore path (layouts, includes, data) that changes how pages are built")
        continue
    if top in SERVED or top in listed: continue
    print(f"{top}: tracked at the root, not in _config.yml's exclude list and not served on purpose")
def excluded(path):
    return any(path == e or path.startswith(e + "/") for e in listed)
for t in tracked:
    if t.split("/", 1)[0] not in SERVED or excluded(t) or t == "flasher/README.md": continue   # the README has its own line above
    name = t.rsplit("/", 1)[-1]
    # Lower-case extensions only: Jekyll's own matching is not something to
    # rely on, so .MD, .Html and the like are not on the list.
    ext = "." + name.rsplit(".", 1)[1] if "." in name.strip(".") else ""
    top = t.split("/", 1)[0]
    if ext == ".html" and t not in SERVED_HTML:
        print(f"{t}: an HTML page other than the two served on purpose (no CSP rule checks it)"); continue
    if top == "LICENSES": ext_ok = ext in LICENSES_EXT
    else: ext_ok = ext in ALLOWED_EXT or name in ALLOWED_NAMES
    if not ext_ok:
        print(f"{t}: file type is not on the served allowlist (Jekyll may render it)"); continue
    try:
        with open(t, "rb") as f: head = f.read(8)
    except OSError: continue
    if head.startswith(b"\xef\xbb\xbf"): head = head[3:]
    if head.startswith(b"---"):
        print(f"{t}: front matter (the first line starts with ---; Jekyll renders it)")
PY
}

png_verdict() {
  python3 - "$@" <<'PY'
import struct, sys
OK = {b"IHDR", b"PLTE", b"tRNS", b"IDAT", b"IEND"}
for path in sys.argv[1:]:
    d = open(path, "rb").read()
    if d[:8] != b"\x89PNG\r\n\x1a\n":
        print(f"{path}: not a PNG"); continue
    i, extra = 8, set()
    while i + 8 <= len(d):
        n, = struct.unpack(">I", d[i:i + 4]); t = d[i + 4:i + 8]; i += 12 + n
        if t not in OK: extra.add(t.decode("latin1"))
        if t == b"IEND": break
    if extra: print(f"{path}: chunks {sorted(extra)} (strip them)")
    if i != len(d): print(f"{path}: {len(d) - i} bytes after IEND")
PY
}

FAILS=0
fail() { echo "FAIL [$1] $2"; FAILS=$((FAILS + 1)); }
note() { echo "     $*"; }

# The identifier check skips the vendored bundle and the lockfile. The bundle
# is third-party code pinned by SHA256SUMS (checked below) and is mostly base64
# stub-flasher images, where a short identifier pattern matches by coincidence;
# the lockfile holds registry URLs only. That coincidence does not exist for
# the private-ip and host-path rules, so those scan everything (leak review
# r2: the exclusion was wider than it needed to be). git grep -I skips
# binaries by itself.
EXCL_ID=(':!flasher/vendor/*' ':!tests/web/package-lock.json')

TMPD=$(mktemp -d) || { echo "policy-check: mktemp failed" >&2; exit 2; }
trap 'rm -rf "$TMPD"' EXIT
GG_OUT="$TMPD/grep"
STR_TMP="$TMPD/strings"

# run_grep CHECK WHAT GITGREP-ARGS... -> matching lines in $GG_OUT. git grep
# exits 1 for "no match" and above 1 for an error -- an invalid pattern, most
# likely. That used to vanish into 2>/dev/null and read as no match, so a
# broken list entry silently checked nothing (leak review r2). WHAT names the
# pattern in the FAIL line, never the pattern itself.
run_grep() {
  local check=$1 what=$2 st; shift 2
  git grep "$@" > "$GG_OUT" 2>/dev/null; st=$?
  if [ $st -gt 1 ]; then
    fail "$check" "$what: git grep failed (status $st; an invalid pattern?)"
    : > "$GG_OUT"
  fi
}

# grep_hits CHECK WHAT GITGREP-ARGS... -> one FAIL per file:line, no matched text
grep_hits() {
  local check=$1 what=$2 hit; shift 2
  run_grep "$check" "$what" -nI "$@"
  while IFS= read -r hit; do
    [ -n "$hit" ] && fail "$check" "$hit"
  done < <(cut -d: -f1,2 "$GG_OUT")
}

# ---- the text rules, shared by the tree scan and --commits -------------------
PRIV='(^|[^0-9.])(10\.[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3}|172\.(1[6-9]|2[0-9]|3[01])\.[0-9]{1,3}\.[0-9]{1,3}|192\.168\.[0-9]{1,3}\.[0-9]{1,3})([^0-9]|$)'
S='[[:space:]]*'   # POSIX ERE has no \s, and git grep -E is POSIX ERE
PRIVC="IPAddress\\($S(10$S,|172$S,$S(1[6-9]|2[0-9]|3[01])$S,|192$S,${S}168$S,)"
# A concrete account name after the prefix. "/Users/" alone, or a "/Users/*"
# glob in documentation, names no one and passes.
HOST_UNIX='(^|[^A-Za-z0-9_.~-])/(Users|home)/[A-Za-z0-9._-]+'
HOST_WIN='[A-Za-z]:\\+Users\\+[A-Za-z0-9._-]+'

# ---- the private identifier list ------------------------------------------------
IDS=${AR_PRIVATE_IDENTIFIERS:-$HOME/.config/airradar/private-identifiers.txt}
# Messages name the list, never print its expanded path: the default path
# carries the account name, and a pasted log would publish it.
if [ -n "${AR_PRIVATE_IDENTIFIERS:-}" ]; then IDS_SHOWN='$AR_PRIVATE_IDENTIFIERS'
else IDS_SHOWN='~/.config/airradar/private-identifiers.txt'; fi
TAB=$(printf '\t')
PATTERNS=()
# Skipped, or under --require-private a failure (leak review r2, L11).
no_list() {
  if [ $REQUIRE_PRIVATE -eq 1 ]; then fail private-id "$1"
  else note "WARNING private-id SKIPPED: $1"; fi
}
if [ -f "$IDS" ] && [ ! -r "$IDS" ]; then
  no_list "the identifier list at $IDS_SHOWN is not readable"
elif [ -f "$IDS" ]; then
  case "$(cd "$(dirname "$IDS")" && pwd)/" in
    "$REPO"/*) fail private-id "the identifier list is inside the repo; move it out before anything else" ;;
  esac
  while IFS= read -r line || [ -n "$line" ]; do
    case "$line" in ''|'#'*) continue ;; esac
    PATTERNS+=("${line%%"$TAB"#\?*}")
  done < "$IDS"
  note "private-id: ${#PATTERNS[@]} entries from the identifier list"
  [ ${#PATTERNS[@]} -gt 0 ] || no_list "the identifier list at $IDS_SHOWN has no entries"
  if [ -n "${AR_PRIVATE_IDENTIFIERS_COUNT:-}" ] &&
     [ "${#PATTERNS[@]}" != "$AR_PRIVATE_IDENTIFIERS_COUNT" ]; then
    fail private-id "the identifier list has ${#PATTERNS[@]} entries, AR_PRIVATE_IDENTIFIERS_COUNT expects $AR_PRIVATE_IDENTIFIERS_COUNT"
  fi
else
  no_list "no identifier list at $IDS_SHOWN"
fi

# grep_file CHECK WHAT FILE GREP-ARGS... -> 0 match, 1 none; an error FAILs.
grep_file() {
  local check=$1 what=$2 file=$3 st; shift 3
  grep -q "$@" "$file" 2>/dev/null; st=$?
  [ $st -gt 1 ] && fail "$check" "$what: grep failed (status $st; an invalid pattern?)"
  return $st
}
# id_args PATTERN -> grep arguments for one list entry, in $ID_ARGS
id_args() {
  if [[ $1 == re:* ]]; then ID_ARGS=(-iE -e "${1#re:}"); else ID_ARGS=(-iF -e "$1"); fi
}

# ---- --commits RANGE: the messages, not the tree --------------------------------
# Round 1 found a location and addresses in commit MESSAGES, which no tree
# scan sees (leak review r2). The same rules, one FAIL per commit and rule,
# by abbreviated id; never the message.
if [ -n "$COMMITS" ]; then
  if ! git rev-list "$COMMITS" -- > "$TMPD/revs" 2>/dev/null; then
    fail commit-msg "cannot list the commits in the given range"
    : > "$TMPD/revs"
  fi
  note "commit-msg: $(wc -l < "$TMPD/revs" | tr -d ' ') commit(s)"
  MSG="$TMPD/msg"
  while IFS= read -r sha; do
    git log -1 --format=%B "$sha" > "$MSG" 2>/dev/null || { fail commit-msg "${sha:0:12}: unreadable"; continue; }
    c=${sha:0:12}
    grep_file commit-msg "$c" "$MSG" -E "$PRIV" && fail commit-msg "$c: private address"
    grep_file commit-msg "$c" "$MSG" -E "$PRIVC" && fail commit-msg "$c: private address (IPAddress form)"
    grep_file commit-msg "$c" "$MSG" -E "$HOST_UNIX" && fail commit-msg "$c: host path"
    grep_file commit-msg "$c" "$MSG" -E "$HOST_WIN" && fail commit-msg "$c: host path"
    n=0
    for p in ${PATTERNS[@]+"${PATTERNS[@]}"}; do
      n=$((n + 1)); id_args "$p"
      grep_file commit-msg "$c: entry #$n" "$MSG" "${ID_ARGS[@]}" &&
        fail commit-msg "$c: private identifier (entry #$n)"
    done
  done < "$TMPD/revs"
  if [ $FAILS -eq 0 ]; then echo "policy-check: commit messages clean"; exit 0; fi
  echo "policy-check: $FAILS failure(s)"
  exit 1
fi

# ---- private-ip ---------------------------------------------------------------
run_grep private-ip "the dotted-address rule" -nIE "$PRIV" -- .
while IFS= read -r hit; do
  [ -z "$hit" ] && continue
  loc=$(echo "$hit" | cut -d: -f1,2); line=$(echo "$hit" | cut -d: -f3-)
  allowed=0
  for a in "${ALLOW_PRIVATE[@]+"${ALLOW_PRIVATE[@]}"}"; do
    stripped=${line//"$a"/}
    if ! grep -qE "$PRIV" <<< "$stripped"; then allowed=1; fi   # no pipe: see bin-strings
  done
  [ $allowed -eq 1 ] || fail private-ip "$loc"
done < "$GG_OUT"
grep_hits private-ip "the IPAddress() rule" -E "$PRIVC" -- .

# ---- host-path ------------------------------------------------------------------
grep_hits host-path "the Unix rule" -E "$HOST_UNIX" -- .
grep_hits host-path "the Windows rule" -E "$HOST_WIN" -- .

# ---- private-id -------------------------------------------------------------------
n=0
for p in ${PATTERNS[@]+"${PATTERNS[@]}"}; do
  n=$((n + 1)); id_args "$p"
  run_grep private-id "entry #$n" -nI "${ID_ARGS[@]}" -- . "${EXCL_ID[@]}"
  while IFS= read -r hit; do
    [ -n "$hit" ] && fail private-id "$hit (entry #$n)"
  done < <(cut -d: -f1,2 "$GG_OUT")
done

# ---- flasher ----------------------------------------------------------------------
FL_OWN=$(git ls-files 'flasher/*.html' 'flasher/*.js' 'flasher/*.css' 'index.html' | grep -v '^flasher/vendor/' || true)
for f in $FL_OWN; do
  while IFS= read -r ln; do
    [ -n "$ln" ] && fail flasher-cdn "$f:$ln"
  done < <(remote_loads "$f")
  while IFS= read -r ln; do
    [ -n "$ln" ] && fail flasher-cdn "$f:$ln"
  done < <(grep -niE 'unpkg|jsdelivr|cdnjs|esm\.sh|skypack|googleapis|cdn\.' "$f" | cut -d: -f1)
done

# The installer and the root page are served from the same origin, and the
# Web Serial grant belongs to it, so both get the same rules.
for page in flasher/index.html index.html; do
  [ -f "$page" ] || continue
  csp=$(csp_verdict "$page")
  [ "$csp" = ok ] || fail flasher-csp "$page: $csp"
done

# ---- pages-scope --------------------------------------------------------------
while IFS= read -r line; do
  [ -n "$line" ] && fail pages-scope "$line"
done < <(pages_scope_verdict _config.yml)

VD=$(ls -d flasher/vendor/*/ 2>/dev/null || true)
for d in $VD; do
  if [ ! -f "$d/SHA256SUMS" ]; then fail flasher-vendor "${d}SHA256SUMS missing"; continue; fi
  ( cd "$d" && shasum -a 256 -c --quiet SHA256SUMS >/dev/null 2>&1 ) || fail flasher-vendor "${d}: files differ from SHA256SUMS"
  for f in $(cd "$d" && git ls-files . | grep -v '^SHA256SUMS$'); do
    grep -q "  $f\$" "$d/SHA256SUMS" || fail flasher-vendor "$d$f is not listed in SHA256SUMS"
  done
done

# `strings | grep -q` cannot be used here: grep -q exits at the first match,
# strings dies of SIGPIPE, and under pipefail the pipeline then reads as "no
# match" -- the check could only fire when there was nothing to find (leak
# review r2, L10). The strings are written to a file once and grepped there.
for b in flasher/*.bin; do
  [ -f "$b" ] || continue
  if [ ! -f "$b.sha256" ]; then
    fail flasher-hash "$b.sha256 missing"
  else
    want=$(awk '{print $1; exit}' "$b.sha256")
    have=$(shasum -a 256 "$b" | awk '{print $1}')
    [ "$want" = "$have" ] || fail flasher-hash "$b.sha256 does not match $b"
  fi
  strings -a -n 4 "$b" > "$STR_TMP" || fail bin-strings "$b: strings failed"
  n=$(awk 'length($0) >= 5' "$STR_TMP" | grep -cE '(^|[^A-Za-z0-9_.~-])/(Users|home)/[A-Za-z0-9._-]+|/private/tmp/' || true)
  [ "$n" -eq 0 ] || fail bin-strings "$b: $n string(s) with a host path (rebuild with tools/release-build.sh)"
  if [ ${#PATTERNS[@]} -gt 0 ]; then
    n=0
    for p in ${PATTERNS[@]+"${PATTERNS[@]}"}; do
      n=$((n + 1)); id_args "$p"
      grep_file bin-strings "$b: entry #$n" "$STR_TMP" "${ID_ARGS[@]}" &&
        fail bin-strings "$b: private identifier (entry #$n)"
    done
  fi
done

# ---- png-meta -----------------------------------------------------------------------
while IFS= read -r msg; do
  [ -n "$msg" ] && fail png-meta "$msg"
done < <(png_verdict $(git ls-files '*.png' | sort -u))

# ---- leaked-blob ----------------------------------------------------------------------
while read -r _ blob _ path; do
  for b in "${LEAKED_BLOBS[@]}"; do
    [ "${blob:0:8}" = "$b" ] && fail leaked-blob "$path is a known leaked capture"
  done
done < <(git ls-files -s)

# ---- demo-home -------------------------------------------------------------------------
DLAT=$(sed -n 's/^#define AR_DEMO_LAT *\([-0-9.]*\).*/\1/p' desktop/demo_home.h 2>/dev/null)
DLON=$(sed -n 's/^#define AR_DEMO_LON *\([-0-9.]*\).*/\1/p' desktop/demo_home.h 2>/dev/null)
if [ -z "$DLAT" ] || [ -z "$DLON" ]; then
  fail demo-home "desktop/demo_home.h does not define AR_DEMO_LAT/LON"
else
  grep -q 'g_set.homeLat = AR_DEMO_LAT; g_set.homeLon = AR_DEMO_LON;' desktop/main.cpp \
    || fail demo-home "desktop/main.cpp does not set home from AR_DEMO_LAT/LON"
  n=$(grep -nE 'homeLat *= *-?[0-9]|homeLon *= *-?[0-9]' desktop/*.cpp | cut -d: -f1,2)
  for h in $n; do fail demo-home "$h sets a literal home"; done
  while IFS= read -r ln; do
    loc=$(echo "$ln" | cut -d: -f1,2)
    lat=$(echo "$ln" | sed -nE 's/.*--lat +(-?[0-9.]+).*/\1/p')
    lon=$(echo "$ln" | sed -nE 's/.*--lon +(-?[0-9.]+).*/\1/p')
    [ "$lat" = "$DLAT" ] && [ "$lon" = "$DLON" ] \
      || fail demo-home "$loc: a --lat/--lon example is not the demo location"
  done < <(grep -nHE -- '--lat +-?[0-9]' firmware/tools/*.py)
fi
CFG=firmware/AirRadar/src/config.h
grep -qE '^#define AR_DEFAULT_LAT +0\.0' "$CFG" || fail demo-home "$CFG: AR_DEFAULT_LAT is not 0.0"
grep -qE '^#define AR_DEFAULT_LON +0\.0' "$CFG" || fail demo-home "$CFG: AR_DEFAULT_LON is not 0.0"
grep -qE '^#define AR_DEFAULT_TZ +"UTC0"' "$CFG" || fail demo-home "$CFG: AR_DEFAULT_TZ is not UTC0"
grep -qE '^#define AR_DEFAULT_FEED +"http://adsb\.local[:/]' "$CFG" || fail demo-home "$CFG: AR_DEFAULT_FEED is not adsb.local"


# ---- map-reject ----------------------------------------------------------------------------
# R2-C1: an upgrade boot writes NOTHING to flash (rule 22), and a rejected map
# file is not shown and not deleted -- the next fetch overwrites it. That path
# is net/maptiles.cpp, which calls FFat directly and which no host test
# compiles, so the property is held here (map credit review M3). Each region is
# read from its first line to the brace that closes it, comments stripped; a
# region that cannot be found fails, so a rename cannot switch the rule off.
# The one remove cacheLoad() may make is for a VERIFIED file whose pixel read
# failed, which is outside the REJECT branch.
MT=firmware/AirRadar/src/net/maptiles.cpp
MAP_FLASH_OP='FFat\.(remove|rename|rmdir|mkdir|format)|FILE_(WRITE|APPEND)|cacheWipe|cacheWriteKey|cacheQueueWrite|fsFlashNote|\.write\('
region() {  # file, ERE of the region's first line -> "line<TAB>code" per line
  # The ERE goes through the environment: awk -v would treat its backslashes
  # as string escapes first.
  REGION_RE=$2 awk '
    !on && $0 ~ ENVIRON["REGION_RE"] { on = 1 }
    on {
      line = $0; sub(/\/\/.*/, "", line)
      printf "%d\t%s\n", NR, line
      o = gsub(/\{/, "{", line); c = gsub(/\}/, "}", line); depth += o - c
      if (o > 0) seen = 1
      if (seen && depth <= 0) exit
    }' "$1"
}
if [ ! -f "$MT" ]; then
  fail map-reject "$MT is missing"
else
  for spec in 'the REJECT branch of cacheLoad|if \(use == MAPC_REJECT\) \{' \
              'cacheHas|^static bool cacheHas\(' \
              'cacheClassify|^static MapCacheUse cacheClassify\('; do
    what=${spec%%|*}; re=${spec#*|}
    region "$MT" "$re" > "$TMPD/region"
    if [ ! -s "$TMPD/region" ]; then
      fail map-reject "$MT: $what not found (the rule cannot see it)"
      continue
    fi
    while IFS= read -r ln; do
      [ -n "$ln" ] && fail map-reject "$MT:$ln: a flash operation in $what"
    done < <(grep -E "$MAP_FLASH_OP" "$TMPD/region" | cut -f1)
  done
fi

# ---- fatfs-owner ---------------------------------------------------------------------------
# Rule 22: every FATFS write blocks the MSPI bus for 150-330 ms and the whole
# screen shakes. v7.3.0 took the logo tier and the route table off flash, so
# the map cache (net/maptiles.cpp) is the only FATFS user and net/fscache.*
# the only place the partition is mounted. Neither logos.cpp nor enrich.cpp is
# compiled by a host test, so this rule is the tripwire that makes a tier
# coming back show up in review. Reads count too: a read-only tier with no
# writer only rots, and the next change adds the writer.
#
# What it catches, in code outside the owners (comments and the CONTENTS of
# string and character literals removed first, by a small lexer, so a URL's
# `//` hides nothing and a log message naming FFat is not an operation):
#   FFat / LittleFS / SPIFFS as a whole identifier; fsFlash*( and
#   fsCacheMount( (the flash gate and a second mount); esp_partition_,
#   esp_flash_ and spi_flash_ write/erase; esp_vfs_fat_*; fopen/freopen; the
#   FatFs f_*( calls; a string literal that starts "/ffat" (any VFS path:
#   open, stat, unlink, rename all take one); and #include of FS.h, FFat.h,
#   SD.h, SD_MMC.h, SPIFFS.h, LittleFS.h, ff.h, diskio.h, esp_vfs_fat.h or
#   wear_levelling.h. Every C/C++ extension git tracks under firmware/AirRadar.
#
# What it does NOT catch -- it is a tripwire, not a proof: a name built by
# token pasting or a macro, a call through a function pointer or a wrapper
# defined in an owner (the owners are trusted wholesale), a C++ raw string
# R"(...)" (lexed as an ordinary string, so it may hide or invent a hit),
# code under #if 0, a path assembled at run time, and any file git does not
# track. Code review is still what holds the property.
FS_OWNERS=" firmware/AirRadar/src/net/maptiles.cpp firmware/AirRadar/src/net/fscache.cpp firmware/AirRadar/src/net/fscache.h "
FS_W='(^|[^A-Za-z0-9_])'
FS_OP="${FS_W}(FFat|LittleFS|SPIFFS)([^A-Za-z0-9_]|\$)"
FS_OP="$FS_OP|${FS_W}(fsFlash[A-Za-z]*|fsCacheMount|fopen|freopen)[[:space:]]*\\("
FS_OP="$FS_OP|${FS_W}f_(open|close|read|write|lseek|truncate|sync|forward|expand|opendir|readdir|stat|unlink|rename|chmod|utime|mkdir|mount|mkfs|fdisk|setlabel|putc|puts|printf)[[:space:]]*\\("
FS_OP="$FS_OP|(esp_partition|esp_flash|spi_flash)_(write|erase)|${FS_W}esp_vfs_fat_"
FS_INC='^([^>"]*/)?(FS|FFat|SD|SD_MMC|SPIFFS|LittleFS|ff|diskio|esp_vfs_fat|wear_levelling)[.]h$'
# One state machine per file: in a block comment or not; a literal runs to
# its closing quote (backslash escapes honoured) or the end of the line. A
# quote after a digit is a C++14 digit separator, not a character literal.
# Prints the number of every line with a hit.
FS_LEX='
BEGIN { blk = 0; re = ENVIRON["FS_RE"]; inc = ENVIRON["FS_INC"] }
{
  s = $0; n = length(s); code = ""; hit = 0; first = ""; nlit = 0; i = 1
  while (i <= n) {
    c = substr(s, i, 1); d = substr(s, i, 2)
    if (blk) { if (d == "*/") { blk = 0; code = code " "; i += 2 } else i++; continue }
    if (d == "/*") { blk = 1; i += 2; continue }
    if (d == "//") break
    if (c == "\"" || (c == "\047" && !(i > 1 && substr(s, i - 1, 1) ~ /[0-9]/))) {
      q = c; lit = ""; i++
      while (i <= n) {
        e = substr(s, i, 1)
        if (e == "\\") { lit = lit substr(s, i, 2); i += 2; continue }
        i++
        if (e == q) break
        lit = lit e
      }
      if (q == "\"") {
        if (substr(lit, 1, 5) == "/ffat") hit = 1
        if (nlit++ == 0) first = lit
      }
      code = code q q
      continue
    }
    code = code c; i++
  }
  if (code ~ re) hit = 1
  if (code ~ /^[ \t]*#[ \t]*include[ \t]*</) {
    p = code; sub(/^[ \t]*#[ \t]*include[ \t]*</, "", p); sub(/>.*/, "", p)
    if (p ~ inc) hit = 1
  }
  if (code ~ /^[ \t]*#[ \t]*include[ \t]*""/ && first ~ inc) hit = 1
  if (hit) print NR
}'
while IFS= read -r f; do
  case "$FS_OWNERS" in *" $f "*) continue ;; esac
  [ -f "$f" ] || continue
  while IFS= read -r ln; do
    [ -n "$ln" ] && fail fatfs-owner "$f:$ln"
  done < <(FS_RE=$FS_OP FS_INC=$FS_INC awk "$FS_LEX" "$f")
done < <(git ls-files -- 'firmware/AirRadar/*.ino' 'firmware/AirRadar/*.c' 'firmware/AirRadar/*.cc' \
           'firmware/AirRadar/*.cpp' 'firmware/AirRadar/*.cxx' 'firmware/AirRadar/*.h' \
           'firmware/AirRadar/*.hh' 'firmware/AirRadar/*.hpp' 'firmware/AirRadar/*.hxx' \
           'firmware/AirRadar/*.inc' 'firmware/AirRadar/*.ipp' 'firmware/AirRadar/*.tpp')

# ---- net-task-owner --------------------------------------------------------------------------
# Rule 45 (code review round 1, M4): every network task is created by
# netSpawn() with an internal stack and reaped by netReapLoop(), both in
# net/net_tasks.cpp. A task that calls vTaskDelete(NULL) again skips the reap
# (and IDF would spawn a helper task to free a WithCaps stack); a second
# creator escapes the cap and the release-ELF closure check. So nothing else
# under net/ names xTaskCreate* or vTaskDelete*, in code (the same lexer as
# fatfs-owner: comments and string contents do not count). svc/heaptrap.cpp
# creates its own task and is outside net/ on purpose.
NT_RE="${FS_W}(xTaskCreate[A-Za-z]*|vTaskDelete[A-Za-z]*)[[:space:]]*\\("
while IFS= read -r f; do
  [ "$f" = firmware/AirRadar/src/net/net_tasks.cpp ] && continue
  [ -f "$f" ] || continue
  while IFS= read -r ln; do
    [ -n "$ln" ] && fail net-task-owner "$f:$ln"
  done < <(FS_RE=$NT_RE FS_INC='^[[:cntrl:]]$' awk "$FS_LEX" "$f")
done < <(git ls-files -- 'firmware/AirRadar/src/net/*')

# ---- stdio-redirect --------------------------------------------------------------------------
# Rule 45 (security review round 3, R3-2): the release-ELF check allows a
# network task's fd-based writes (esp_vfs_write and its siblings are newlib's
# _write_r under a second name, reached by every log line), which is safe only
# while no stream or log sink points at a file. One call anywhere would do it,
# in setup() as easily as in a task, and the ELF check would still pass,
# because the tasks only call esp_log. So no firmware source names a stream
# redirection or a log-sink swap, in code. SR_ALLOW lists files reviewed to do
# one (space-separated, each with its reason here); there are none.
SR_ALLOW=" "
SR_RE="${FS_W}(_?freopen(_r)?|esp_log_set_vprintf|dup2|_?fdopen(_r)?)[[:space:]]*\\("
while IFS= read -r f; do
  case "$SR_ALLOW" in *" $f "*) continue ;; esac
  [ -f "$f" ] || continue
  while IFS= read -r ln; do
    [ -n "$ln" ] && fail stdio-redirect "$f:$ln"
  done < <(FS_RE=$SR_RE FS_INC='^[[:cntrl:]]$' awk "$FS_LEX" "$f")
done < <(git ls-files -- 'firmware/AirRadar/*.ino' 'firmware/AirRadar/*.c' 'firmware/AirRadar/*.cc' \
           'firmware/AirRadar/*.cpp' 'firmware/AirRadar/*.cxx' 'firmware/AirRadar/*.h' \
           'firmware/AirRadar/*.hh' 'firmware/AirRadar/*.hpp' 'firmware/AirRadar/*.hxx' \
           'firmware/AirRadar/*.inc' 'firmware/AirRadar/*.ipp' 'firmware/AirRadar/*.tpp')

# ---- wifi-no-deinit --------------------------------------------------------------------------
# Rule 46 (security review I-2): the Wi-Fi RX pool is bounded by initialising
# the driver before the core does, and anything that deinitialises it undoes
# that silently: the core's re-init uses 32 buffers and CSI on. So no
# firmware source, in code, calls esp_wifi_deinit() or esp_wifi_init() (the
# second outside net/wifi_rxbound.cpp, its one caller), sets the mode to
# WIFI_OFF or WIFI_MODE_NULL, disconnects with wifioff true, turns the
# station or the AP off with enableSTA/enableAP(false), softAPdisconnect(true)
# or STA.end(), or calls useStaticBuffers() with an argument (the setter; the
# getter takes none). /metrics shows a re-init as airradar_wifi_rx_bound 0;
# this keeps one from being written. A tripwire, as above: a wrapper, a
# macro or a variable argument gets past it.
WD_ALLOW=" firmware/AirRadar/src/net/wifi_rxbound.cpp "
WD_RE="${FS_W}(esp_wifi_deinit[[:space:]]*\\(|mode[[:space:]]*\\([[:space:]]*WIFI_(OFF|MODE_NULL)[^A-Za-z0-9_]"
WD_RE="$WD_RE|disconnect[[:space:]]*\\([[:space:]]*(true|1)[^A-Za-z0-9_]|enable(STA|AP)[[:space:]]*\\([[:space:]]*(false|0)[^A-Za-z0-9_]"
WD_RE="$WD_RE|softAPdisconnect[[:space:]]*\\([[:space:]]*(true|1)[^A-Za-z0-9_]|STA[[:space:]]*\\.[[:space:]]*end[[:space:]]*\\("
WD_RE="$WD_RE|useStaticBuffers[[:space:]]*\\([[:space:]]*[^)[:space:]])"
WD_INIT="${FS_W}esp_wifi_init[[:space:]]*\\("
while IFS= read -r f; do
  [ -f "$f" ] || continue
  re=$WD_RE
  case "$WD_ALLOW" in *" $f "*) ;; *) re="$WD_RE|$WD_INIT" ;; esac
  while IFS= read -r ln; do
    [ -n "$ln" ] && fail wifi-no-deinit "$f:$ln"
  done < <(FS_RE=$re FS_INC='^[[:cntrl:]]$' awk "$FS_LEX" "$f")
done < <(git ls-files -- 'firmware/AirRadar/*.ino' 'firmware/AirRadar/*.c' 'firmware/AirRadar/*.cc' \
           'firmware/AirRadar/*.cpp' 'firmware/AirRadar/*.cxx' 'firmware/AirRadar/*.h' \
           'firmware/AirRadar/*.hh' 'firmware/AirRadar/*.hpp' 'firmware/AirRadar/*.hxx' \
           'firmware/AirRadar/*.inc' 'firmware/AirRadar/*.ipp' 'firmware/AirRadar/*.tpp')

# ---- net-tls-bounds --------------------------------------------------------------------------
# Security review round 1, M3: one network task that never finishes used to
# block only its kind; with the two-task cap it held the optional slot. So a
# TLS client under net/ is a DeadlineClient<> (its headers get a deadline,
# net/deadline_client.h) and sets its handshake timeout -- the core's default
# is 120 s -- within three lines of its declaration. A tripwire, as above: it
# sees declarations, not every path a client could take.
NB_BARE="${FS_W}(WiFiClientSecure|NetworkClientSecure)[[:space:]]+[A-Za-z_][A-Za-z0-9_]*[[:space:]]*(;|\\(|\\{|=)"
while IFS= read -r f; do
  [ -f "$f" ] || continue
  while IFS= read -r ln; do
    [ -n "$ln" ] && fail net-tls-bounds "$f:$ln a bare TLS client: use DeadlineClient<>"
  done < <(FS_RE=$NB_BARE FS_INC='^[[:cntrl:]]$' awk "$FS_LEX" "$f")
  while IFS= read -r ln; do
    [ -n "$ln" ] && fail net-tls-bounds "$f:$ln no setHandshakeTimeout() within three lines"
  done < <(awk '
    { line[NR] = $0 }
    match($0, /DeadlineClient<(WiFiClientSecure|NetworkClientSecure)>[ \t]+[A-Za-z_][A-Za-z0-9_]*[ \t]*;/) {
      d = substr($0, RSTART, RLENGTH); sub(/^[^>]*>[ \t]+/, "", d); sub(/[ \t]*;$/, "", d)
      pend[NR] = d
    }
    END {
      for (n in pend) {
        ok = 0
        for (k = n + 1; k <= n + 3 && k <= NR; k++)
          if (index(line[k], pend[n] ".setHandshakeTimeout(")) ok = 1
        if (!ok) print n
      }
    }' "$f" | sort -n)
done < <(git ls-files -- 'firmware/AirRadar/src/net/*.cpp' 'firmware/AirRadar/src/net/*.h')

# ---- core-lock -------------------------------------------------------------------------------
# Rule 42: the core's hostByName() clears lwIP's DNS cache without the TCPIP
# core lock unless build_opt.h redirects it into src/net/dns_lock.cpp.
OPT=firmware/AirRadar/build_opt.h
DL=firmware/AirRadar/src/net/dns_lock.cpp
if [ -z "$(git ls-files -- "$OPT")" ]; then
  fail core-lock "$OPT is missing"
else
  for d in 'dns_clear_cache=ar_dns_clear_cache_locked' 'lwip_getaddrinfo=ar_lwip_getaddrinfo_counted'; do
    grep -qxF -- "-D$d" "$OPT" || fail core-lock "$OPT does not carry -D$d"
  done
fi
if [ -z "$(git ls-files -- "$DL")" ]; then
  fail core-lock "$DL is missing"
else
  for f in ar_dns_clear_cache_locked ar_lwip_getaddrinfo_counted; do
    grep -qE "^extern \"C\" [a-z]+ $f\(" "$DL" || fail core-lock "$DL does not define $f()"
  done
fi

# ---- internal-docs -----------------------------------------------------------------------
for p in UI_UX_REVIEW.md docs/mockups docs/V6_PLAN.md docs/V6_1_PLAN.md .playwright-mcp; do
  [ -n "$(git ls-files -- "$p")" ] && fail internal-docs "$p is tracked"
done

# ---------------------------------------------------------------------------------------------
if [ $FAILS -eq 0 ]; then echo "policy-check: clean"; exit 0; fi
echo "policy-check: $FAILS failure(s)"
exit 1
