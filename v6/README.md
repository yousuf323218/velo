# Velo v6 — complete internals: native web, fetch, strings

v6 is the current version. Everything from v5, plus the internals that were
still missing: a **native HTTP server**, an **HTTP client**, and **string and
file tools** — all built into Velo itself, no other language needed.

## What is new in v6

### Native web server — `serve!`

```velo
velo
save_text! "index.html", "<h1>Velo Native Web</h1><p>Served by Velo itself, no Express, no Node</p>" -> ok
show "Serving on http://localhost:8080"
serve! 8080, "index.html"
stop
```

`serve! port, file` is a real HTTP server written in C inside `bridge.c`.
It **blocks forever** (that is how servers work), serving the file at `/`
and `/index.html`, any other readable file in the folder at its own path
(`/style.css`, `/app.js`, ...), and a 404 page for the rest. Content-Type
is guessed from the extension: `.html`, `.css`, `.js`, `.json`, `.png`.

Tested live (`examples/native_web.velo`):

```
$ curl http://localhost:8080/
<h1>Velo Native Web</h1><p>Served by Velo itself, no Express, no Node</p>
$ curl http://localhost:8080/nope
<h1>404 - Not Found</h1>
$ curl -I http://localhost:8080/
HTTP/1.1 200 OK
Content-Type: text/html
Content-Length: 73
```

### HTTP client — `fetch!`

```velo
velo
fetch! "https://example.com" -> page
show page
stop
```

Returns the page body as text (empty text on failure). The URL must not
contain a single quote. Tested against `https://example.com` — the output
contains `Example Domain`.

### Strings — `upper!`, `lower!`

```velo
show upper! "velo is fast"   ~~ VELO IS FAST
show lower! "VELO IS FAST"   ~~ velo is fast
```

ASCII case only. Other bytes pass through unchanged. Each call returns new
text.

### Tools — `sleep!`, `exists!`

```velo
show exists! "hello.velo"   ~~ 1 = exists, 0 = not
sleep! 2 -> s               ~~ waits 2 seconds, gives 1
```

### Standard library: `web`

`stdlib/web.velo` wraps the new builtins for reuse:

```velo
velo
bring web
fetch_page! "https://example.com" -> page
show page
stop
```

`serve_page port, file` calls `serve!` (and blocks, like `serve!` itself).

## Everything from v5 still works

- **Universal Bridge** — `js!`, `py!`, `php!`, `cmd!` (see `v5/README.md`)
- **`vil`** — `vil pip install fastapi`, `vil npm install express`,
  `vil php install psr/log`, with bundled runtimes in `v5/runtimes/`
  (Node 24, Python 3.12, PHP 8.4 + Composer, ~406 MB). v6 finds them
  through `v5/runtimes/` first if no `v6/runtimes/` exists — the runtimes
  are kept in one place on purpose, not duplicated.
- **`vil setup` / `vil setup --fix`** — checks node+npm, python3+pip,
  php+composer; `--fix` installs what is missing into `~/.velo/runtimes/`.
  **v6 fixes the old Python gap:** `--fix` now installs Python too, from
  python-build-standalone (the same portable build the bundle uses),
  with a sha256 check — the old "Python has no portable binary" claim
  was wrong. Tested on a bare machine with no node/python/php anywhere:
  one `--fix` later, all six tools are ready (node v24.22.1, npm 11.19.1,
  Python 3.12.7, pip 24.1.2, PHP 8.4.28, Composer 2.11.3), and a bridge
  program runs on those user runtimes alone. Also fixed: tar extraction
  now uses `--no-same-owner`, because the PHP tarball's owner uid cannot
  be chowned on some systems.

## Files

- `velo.c` — the compiler (v5 + `serve!` / `fetch!` / `upper!` / `lower!`
  / `sleep!` / `exists!` builtins). It links `bridge.c` from v6 first,
  then v5 — v6's bridge is required for the new natives.
- `bridge.c` — bridge runtime: `velo_js` / `velo_py` / `velo_php` /
  `velo_cmd` (v5), plus `velo_serve` / `velo_fetch` / `velo_upper` /
  `velo_lower` / `velo_sleep` / `velo_exists` (v6, native C).
- `vil.c` — `vil` (v6-aware: finds the v6 compiler and v6/v5 runtimes).
  `vpm.c` / `vpm` are kept as an alias.
- `stdlib/web.velo` — the `web` module.
- `examples/native_web.velo`, `examples/fetch_test.velo`,
  `examples/fetch_web.velo`, `examples/strings_test.velo`,
  `examples/tools_test.velo`, `examples/website.velo` (Express version,
  from v5).

## Regression (v6, 2026-12-07, plus interpreter 2026-12-08)

hello, funcs (8/15/42), fact (120/1), lists (10/40/99/4/179), stdlib_test,
builtins_test, bridge_test, php_test, strings_test (VELO IS FAST / velo is
fast / HELLO123), fetch_test (Example Domain), tools_test (exists 1/0,
sleep 2.002s), fetch_web (Example Domain via `bring web`), native_web
(200 + 404 + headers, all live), shop_bill (310, bill.txt has 310),
notes_app (HelloVelo, length 9), dice_game — all pass.

Interpreter regression (2026-12-08): the same 14 programs run through the
interpreter give the same answers (hello, funcs, fact, lists, stdlib,
builtins, strings, fetch, tools, shop_bill 310, notes HelloVelo 9, dice,
bridge, php). New-feature test: floats 6 / 2.5 / 3, dict read/write/keys,
split/join/replace/find/trim/slice, sort/push/pop/reverse/has/sum,
foreach total, JSON parse/show, sqrt 4, floor 3, types, date, args.
REPL tested: `2 + 3` gives `5`, a multi-line `work` definition runs,
`double! 21` gives `42`. ARM64 interpreter verified under QEMU.

One fix during v6: the compiler first linked the old v5 `bridge.c`
(undefined `velo_serve` etc.), because its bridge search only knew v5
paths. The search now checks v6 first. Lesson: when a version adds new
bridge functions, the compiler must link that version's bridge.

## Instant mode — the interpreter (added 2026-12-08)

Velo now has two modes. `velo file.velo` (or `velo run file.velo`) runs the
code right away through the interpreter in `interp.c` — no compile step,
no gcc wait, like Python. `velo build file.velo` still compiles to a fast
native binary, like C. `velo` with no file opens a REPL: type Velo, see
the answer right away. `vil run` now uses the interpreter too, so it is
instant as well.

The interpreter is plain C, so it works on x86-64 and ARM64 with no extra
porting — verified under QEMU (hello, fact, lists, shop_bill, floats).

New features that come with the interpreter (the compiled mode does not
have them yet — they are interpreter-only for now):

- **Floats** — `3.5 + 2.5` is `6`, `10.0 / 4` is `2.5`; `sqrt!`, `sin!`,
  `cos!`, `log!`, `exp!`, `floor!`, `ceil!`, `abs!`, `pow!`
- **AI proof: XOR neural net** — `examples/xor_net.velo` trains a small
  neural network in pure Velo (2 inputs, 2 hidden neurons, 1 output,
  sigmoid + backprop, 3000 rounds). It learns XOR from random weights:
  before training every answer is near 0.5; after training `0 xor 0`
  is about 0.05, `0 xor 1` and `1 xor 0` about 0.95, `1 xor 1` about
  0.05, with final loss near 0.002. Run it with `velo xor_net.velo`.
  Large models still need the bridge (`vil pip install torch` + `py!`);
  this proves small training works in pure Velo.
- **Dicts** — `{"name": "Yousuf", "age": 20} -> person`, `person["name"]`,
  `keys!`, `values!`, `has_key!`
- **Text** — `split!`, `join!`, `replace!`, `find!`, `trim!`, `slice!`;
  text + text joins text
- **Lists** — lists hold any values now; `push!`, `pop!`, `sort!`,
  `reverse!`, `has!`, `sum!`, `slice!`; `spin x in list` loops over a list
- **JSON** — `json_parse!` (text to values) and `json_show!` (values to text)
- **System** — `args!` (command-line values after the file), `env!`,
  `date!` ("2026-12-08 01:30:50"), `type!`, `str!`, `num!`, `float!`

Two interpreter rules worth knowing:

- A call still eats the whole expression after it, like the compiler:
  `num! "123" + 1` means `num!("123" + 1)`. Put the result in a value
  first, then do arithmetic.
- Call arguments must be on the same line as the call, like the compiler:
  `show now!` never eats the next line's value.

## ARM64 (AArch64) — added 2026-12-08

The compiler has a second native backend. It detects the host (`uname -m`,
or `VELO_TARGET`, or `--target x86_64|arm64`) and emits AArch64 assembly
on ARM64 machines — phones, Raspberry Pi, Apple Silicon — and x86-64
assembly elsewhere. The parser and lexer are shared; codegen goes through
backend helpers (`em_imm`, `em_call`, `em_label`, ...). ARM locals live
above the frame pointer (positive offsets); x86 locals below it (negative
offsets). The compiler finds `gcc`, `cc` or `clang` (`VELO_CC` overrides),
so Termux (clang only) works.

`bridge.c` and `vil.c` skip the bundled x86-64 runtimes on ARM
(`host_is_arm`), and `vil setup --fix` downloads the ARM64 builds instead:
Node `linux-arm64`, Python `aarch64-unknown-linux-gnu`, PHP
`linux-aarch64` — each sha256-checked. On Termux, glibc binaries cannot
run, so `vil` does not download them at all: it downloads the Termux
`.deb` packages instead (the runtime plus all its `Depends`, resolved
from the live Termux package index — 41 packages, ~48 MB for all three
runtimes) and extracts them into `~/.velo/runtimes/termux/`, with the
binaries symlinked into `~/.velo/runtimes/bin/`. Nothing is ever installed
on the system with `pkg install` — the runtimes live inside Velo, and the
bridge finds their `.so` files through `LD_LIBRARY_PATH`. `vil setup
--fix` on Termux installs Velo's own runtimes even when a system one
exists, so the bridge never depends on the system. Composer (a `.phar`,
pure PHP) is still downloaded once PHP is present. Termux binaries are
ARM aarch64 ELFs with all `NEEDED` libraries present in the extracted
tree (verified statically); running them is verified on a real phone,
not under QEMU, because they need Android's linker and Bionic libc.

Verified on ARM64 under QEMU (cross-compiled compiler + qemu-aarch64,
binfmt registered, ARM64 Node 24.22.1 / Python 3.12.7 / PHP 8.4.28 all
run): **22/22 regression checks pass** — hello, funcs, fact (120/1),
lists, stdlib, builtins, strings, fetch, fetch_web, bridge js/py/php,
shop_bill (310), notes_app, dice_game, tools, native_web (200 + 404 +
path-traversal 404), division-by-zero, list index 99/100, `roll! 0`.
The same 22 pass on x86-64 (plus the shop_bill/dice checks, which need
piped input / the right expected text).

Three real bugs found and fixed while porting: the codegen conversion had
left `em_label`, `em_jmp` and `em_varargs0` calling themselves (infinite
recursion — any program with `when`/`spin` hung the compiler), the x86
label was `.L%d:` while jumps say `L%d` (undefined symbol at link time),
and `halt`/`skip` still emitted raw x86 `jmp`. The bridge also never found
a `vil`-installed PHP (`php/php` path only — `bin/php` was missing), so
`php!` failed on fresh machines; it now checks `<runtimes>/bin/<name>` too.

## Updating — `velo update` (added 2026-12-08)

One command updates Velo on every OS: `velo update` (or `vil update`).
It pulls the latest source from GitHub (`~/.velo/src`, or `$VELO_HOME`),
rebuilds `velo` and `vil` with the local C compiler (`gcc`/`cc`/`clang`),
installs them where `velo` lives (Termux: `$PREFIX/bin`, elsewhere
`~/.local/bin`), and runs `vil setup --fix` so the runtimes are ready.
If the source is already at the latest commit it just says so. If the
local source has changes that block the pull, it prints the
`git reset --hard origin/main` command instead of wiping them.
`velo --version` shows the installed version and commit.

## Security — audited 2026-12-07

Fixed and tested with real attacks (see the main README for the full table):
`serve!` path traversal (`..` → 404) and localhost-only bind, `fetch!` URL
whitelist, `vil` package-name whitelist and path checks, list bounds 0..63,
division-by-zero and `roll! 0` guards, compiler shell-quote check, bridge
temp-file symlink defense. `cmd!` still runs shell by design — never run an
untrusted `.velo` file, just as you would never run an untrusted shell
script.

## Limits (still)

- A call eats the whole expression after it (`roll! 6 + 1` = `roll(7)`) —
  put a call result in a variable first.
- `show` inside a function does not correctly show a string parameter.
- The bridge passes text only (use JSON for lists/objects).
- `fetch!` needs `curl` on the machine; `serve!` serves one folder only,
  no routing, no POST, no TLS yet.
- Floats, dicts, JSON, and the new text/list builtins are interpreter-only
  for now — compiled programs still use integers and number lists only.
- The compiler still uses libc. Next: raw syscalls, then self-hosting
  (the compiler rewritten in Velo).
