# Velo — a programming language built from scratch

![Version](https://img.shields.io/badge/version-v6-blue)
![License](https://img.shields.io/badge/license-MIT-green)
![Platform](https://img.shields.io/badge/platform-Linux%20x86--64%20%7C%20ARM64-lightgrey)
![Language](https://img.shields.io/badge/language-English%20only-orange)

**Fast like C. Easy like Python. Friendly to AI. One language for everything.**

Velo is a real, native programming language. It reads `.velo` source and emits
real native assembly — x86-64 on Intel/AMD, AArch64 on ARM64 — then assembles
and links it into a native Linux executable (ELF). A Velo program runs
directly on the CPU — no Python runtime, no interpreter, no other language
running underneath it.

```velo
velo
20 -> age
when age >= 18 >>>
  show "adult"
<<< otherwise >>>
  show "child"
<<<
spin i 1 to 5 >>>
  show i
<<<
stop
```

## Why Velo looks like no other language

| Thing | C / Python / JS | Velo |
|---|---|---|
| Condition | `if` | `when` / `otherwise` |
| Loop | `for` / `while` | `spin` |
| Print | `print` | `show` |
| Function | `def` / `func` | `work` / `give` |
| Assignment | `x = 20` | `20 -> age` |
| Block | `{ }` | `>>>` ... `<<<` |
| Call | `f(x)` | `f! x` |
| True / false | `true` / `false` | `yes` / `no` |
| And / or | `&&` / `||` | `also` / `either` |
| Comment | `//` / `#` | `~~` |

No `=`, no `;`, no `{ }`, no `if`, `for`, `while`, `print`, `def`, `return`,
`let` or `var`. A `spin i 1 to 5` loop is inclusive: 1, 2, 3, 4, 5.

That is not a gimmick. No `=` means the classic `if (x = 5)` bug cannot
happen. No `;` means no empty-statement bugs. An inclusive loop means no
off-by-one errors. One way to write each thing means an AI writes Velo with
far fewer mistakes than it writes Python or C.

## Install — only Velo, nothing else

One command, on Ubuntu, Debian, Arch, Fedora, Alpine, Termux and macOS —
x86-64 **and ARM64 (AArch64)**. That includes phones: run it in Termux and
`velo` works there too. It installs build tools, clones this repo, builds
`velo` and `vil`, fetches the runtimes, and puts `velo` on your PATH:

```bash
curl -fsSL https://raw.githubusercontent.com/yousuf323218/velo/main/install.sh | bash
```

Then `velo` works from anywhere:

```bash
velo hello.velo
./hello
```

**Updating.** When a new Velo comes out, one command updates it on every OS
— Linux (x86-64 and ARM64), Termux and macOS. It pulls the latest source,
rebuilds `velo` and `vil`, installs them where `velo` lives, and makes sure
the runtimes are ready:

```bash
velo update
```

`velo --version` shows the installed version and commit.

**ARM64 is supported.** The compiler has two native backends: it emits
x86-64 assembly on Intel/AMD machines and AArch64 assembly on ARM64
machines (phones, Raspberry Pi, Apple Silicon). All 22 regression tests —
hello, functions, recursion, lists, stdlib, bridge, native web server and
the security checks — pass on ARM64. 32-bit ARM, RISC-V and native Windows
are not supported yet; macOS is untested.

**Termux note.** Termux runs on Bionic libc, so the downloaded glibc
Node/Python/PHP binaries cannot run there. Nothing is installed on the
system instead: `vil setup --fix` downloads the Termux `.deb` packages
(the runtime plus all its dependencies, resolved from the live Termux
package index) and extracts them into `~/.velo/runtimes/termux/` —
inside Velo. The installer only ever installs build tools
(`clang curl git tar gzip xz`); it never installs nodejs, python or php
on the system. Composer is downloaded as a `.phar` once PHP is present.
No glibc binaries are ever downloaded on Termux.

Manual install, if you prefer:

```bash
git clone https://github.com/yousuf323218/velo.git
cd velo/v6
gcc -O2 -o velo velo.c interp.c bridge.c -lm
gcc -O2 -o vil vil.c
./vil setup --fix
```

`./vil setup` checks six tools: node+npm, python3+pip, php+composer.
Velo ships those runtimes bundled inside `runtimes/` (Node 24, Python 3.12,
PHP 8.4 + Composer), but they are ~406 MB of binaries and are **not** in this
repo. `./vil setup --fix` downloads them on first use — no sudo needed — so
installing Velo is the only install you ever do. That includes Python:
`--fix` fetches the portable python-build-standalone build (the same build
the bundle uses) with a sha256 check. Tested on a bare machine with no
node, python, php or npm anywhere: after one `--fix`, all six tools are
ready.

## Use it — two modes: instant and fast

**Instant mode (interpreter, like Python):** code runs right away, no
compile step, no wait. This is the default.

```bash
velo examples/hello.velo
velo run examples/hello.velo
```

**Fast mode (native compiler, like C):** builds a standalone ELF binary
that runs at full native speed. Use it when the program must be fast or
shipped on its own.

```bash
velo build examples/hello.velo
./examples/hello
```

Check the binary yourself:

```bash
file examples/hello
# examples/hello: ELF 64-bit LSB pie executable, x86-64 ...
```

**REPL:** run `velo` with no file and you get a prompt. Type Velo, see
the answer right away, like Python's prompt.

```text
velo> 2 + 3
5
velo> show "hi"
hi
```

## `vil` — the Velo package manager

One command for every ecosystem. `vil` calls the real npm / pip / Composer
under the hood, using Velo's bundled runtimes:

```bash
vil install math              # a Velo package, from the registry
vil pip install fastapi       # a pip package, into ./vendor/pip
vil npm install express       # an npm package, into ./vendor/npm
vil php install psr/log       # a Composer package, into ./vendor/php
vil list                      # installed packages
vil search math               # search the registry
vil build app.velo            # compile
vil run app.velo              # compile + run
```

## One language, every library — the Universal Bridge

```velo
velo
js! "const _ = require('lodash'); process.stdout.write(_.join(['Velo', 'is', 'fast'], '-'))" -> j
show j
py! "import requests; print(requests.get('https://example.com', timeout=10).status_code, end='')" -> p
show p
php! "echo 6 * 7;" -> h
show h
stop
```

`js!` / `py!` / `php!` / `cmd!` run that language's own runtime and return
its output as text. Data crosses the bridge as text only (use JSON for lists
and objects), and it is slower than native Velo code — that is the honest
trade-off, the same as every other language's foreign-function bridge.

## Native web — no Express, no Node

v6 adds a native HTTP server built into Velo itself:

```velo
velo
save_text! "index.html", "<h1>Velo Native Web</h1>" -> ok
serve! 8080, "index.html"
stop
```

```bash
$ curl http://localhost:8080/
<h1>Velo Native Web</h1>
```

`serve!` blocks forever, serving the file at `/` and `/index.html`, any other
readable file in the folder at its own path, and a 404 page for the rest.
`fetch!` does the other side: `fetch! "https://example.com"` returns the page
as text.

## What Velo can do now (v6)

- **Two modes** — instant interpreter (`velo file.velo`, default, like
  Python) and native compiler (`velo build`, like C), plus a REPL
- **Numbers** — integers and floats (`3.5 + 2.5`), `sqrt!`, `sin!`, `cos!`,
  `log!`, `exp!`, `floor!`, `ceil!`, `abs!`, `pow!`
- **Text** — `split!`, `join!`, `replace!`, `find!`, `trim!`, `slice!`,
  `upper!`, `lower!`, `text_len!`, text + text joins text
- **Lists and dicts** — lists of any values, `push!`, `pop!`, `sort!`,
  `reverse!`, `has!`, `sum!`, `slice!`; dicts `{"name": "Yousuf"}`,
  `keys!`, `values!`, `has_key!`; `spin x in list` loops over a list
- **JSON** — `json_parse!` turns JSON text into values, `json_show!`
  turns values into JSON text
- **Functions, input, lists** — `work` / `give`, `take`, lists up to 64 items
- **Modules** — `bring math`, a standard library written in Velo
  (math, shop, grades, dice, web)
- **Files, time, random** — `save_text!` / `load_text!` / `append_text!`,
  `save_num!` / `load_num!`, `text_len!`, `roll!`, `now!`, `date!`
- **System** — `args!` (command-line values), `env!` (environment),
  `type!`, `str!`, `num!`, `float!`, `sleep!`, `exists!`
- **Native web** — `serve!` (HTTP server), `fetch!` (HTTP client)
- **Universal Bridge** — `js!`, `py!`, `php!`, `cmd!`
- **`vil`** — one package manager for Velo, npm, pip and Composer, with
  bundled runtimes so nothing else needs installing

## Project layout

```
velo/
├── v2/            native compiler, first version
├── v3/            + functions, input, lists
├── v4/            + modules, stdlib, vil (was vpm)
├── v5/            + Universal Bridge, bundled runtimes
├── v6/            + native web server, fetch, strings (current)
├── registry/      vil packages: math, shop, grades, dice, notes
└── archive/       v0.1 — the first Python prototype, kept for history
```

## Security — audited 2026-12-07 (v6)

A language that gets hacked is a server that gets hacked, so v6 was audited
and these holes were found and fixed — each one tested with a real attack:

| Hole | Attack | Fix |
|---|---|---|
| `serve!` path traversal | `GET /../../etc/passwd` served any file the server could read | `..` in any path → 404 |
| `serve!` on all interfaces | the server listened on 0.0.0.0, reachable from the whole network | binds 127.0.0.1 only |
| `fetch!` shell injection | `fetch! "x' ; rm -rf ~ ; '"` ran shell commands | URL whitelist (http/https + safe chars only) |
| `vil install` shell injection | `vil pip install "x; rm -rf ~"` ran shell commands | package-name whitelist per ecosystem |
| `vil install` / `vil new` path traversal | `vil install ../../etc` read/wrote outside the folders | plain names only |
| List out of bounds | `nums[100]` read/wrote past the array | runtime check 0..63, clean error |
| Division by zero | `x / 0` crashed the program (SIGFPE) | runtime check, clean error |
| `roll! 0` | `rand() % 0` crashed the program | runtime check, clean error |
| Compiler shell breakout | a `"` in the output name broke out of the gcc command | refused names rejected |
| Bridge temp-file symlink | a planted `.velo_bridge.py` symlink would be overwritten through | temp file unlinked first |

Also checked and clean: `show` uses a fixed `"%s"` format (no format-string
bug), the lexer bounds-checks every token at 250 chars, `take` reads at most
255 chars, bridge output is capped at 8191 bytes, and `bring` only accepts
`[A-Za-z0-9_]` module names, so it cannot escape its folders.

What is **not** fixed, honestly: `cmd!` runs shell commands on purpose — that
is its feature, so never run a Velo program you do not trust, the same as
never running a shell script you do not trust. A Velo program runs with your
own privileges: `save_text!` writes where you can write, `serve!` serves
files from its own folder. Deep recursion can still crash a program (stack
overflow), and the bridge still passes text only.

## Honest limits

- A call eats the whole expression after it: `roll! 6 + 1` means
  `roll(6 + 1)`. Put a call result in a variable first, then do arithmetic.
- `show` inside a function does not correctly show a string parameter.
- Floats, dicts, JSON, and the new text/list builtins are interpreter-only
  for now — compiled programs still use integers and number lists only.
- The bridge passes text only, and is slower than native code.
- The compiler still uses libc. Raw syscalls and a self-hosted compiler
  (Velo written in Velo) are the next steps.

## Why it is from scratch, honestly

No language appears from nothing — a CPU only understands machine code.
So every language's first compiler is written in something lower:

- C's first compiler was written in assembly
- Rust's first compiler was written in OCaml
- Go's first compiler was written in C

Velo follows the same path: the compiler is written in C, but it does NOT
translate Velo to C or to Python. It generates native assembly directly (x86-64 or AArch64, whichever machine it runs on).
The next step is to rewrite the compiler in Velo itself, then C is gone too —
that is called self-hosting.

## License

MIT — see [LICENSE](LICENSE).
