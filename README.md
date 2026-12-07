# Velo — a programming language built from scratch

![Version](https://img.shields.io/badge/version-v6-blue)
![License](https://img.shields.io/badge/license-MIT-green)
![Platform](https://img.shields.io/badge/platform-Linux%20x86--64-lightgrey)
![Language](https://img.shields.io/badge/language-English%20only-orange)

**Fast like C. Easy like Python. Friendly to AI. One language for everything.**

Velo is a real, native programming language. It reads `.velo` source and emits
real x86-64 assembly, then assembles and links it into a native Linux
executable (ELF). A Velo program runs directly on the CPU — no Python runtime,
no interpreter, no other language running underneath it.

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

```bash
git clone https://github.com/yousuf323218/velo.git
cd velo/v6
gcc -O2 -o velo velo.c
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

## Use it

```bash
./velo examples/hello.velo
./examples/hello
```

Output is a native binary. Check it yourself:

```bash
file examples/hello
# examples/hello: ELF 64-bit LSB pie executable, x86-64 ...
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

- **Native compiler** — `.velo` to x86-64 assembly to ELF, no interpreter
- **Functions, input, lists** — `work` / `give`, `take`, lists up to 64 items
- **Modules** — `bring math`, a standard library written in Velo
  (math, shop, grades, dice, web)
- **Files, time, random** — `save_text!` / `load_text!` / `append_text!`,
  `save_num!` / `load_num!`, `text_len!`, `roll!`, `now!`
- **Strings and tools** — `upper!`, `lower!`, `sleep!`, `exists!`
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

## Honest limits

- A call eats the whole expression after it: `roll! 6 + 1` means
  `roll(6 + 1)`. Put a call result in a variable first, then do arithmetic.
- `show` inside a function does not correctly show a string parameter.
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
translate Velo to C or to Python. It generates x86-64 assembly directly.
The next step is to rewrite the compiler in Velo itself, then C is gone too —
that is called self-hosting.

## License

MIT — see [LICENSE](LICENSE).
