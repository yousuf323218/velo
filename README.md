# Velo — a language built from scratch

**English only. No Bengali keywords. No Python. No transpiling to another language.**

Velo v5 is the current version. It is a real native compiler. It reads
`.velo` source and emits real x86-64 assembly, then assembles and links
it into a native Linux executable (ELF). A Velo program runs directly
on the CPU — there is no Python runtime, no interpreter, no other
language running underneath it. v5 adds one honest exception, the
universal bridge: `js!` / `py!` / `php!` / `cmd!` run that language's
own runtime (node / python3 / php) and return its output as text, so
npm / pip / Composer modules can be used from a single Velo program.
The bridge is a small C helper (`v5/bridge.c`), like libc — Velo
itself is still native assembly. See `v5/README.md` for the full story
and the trade-off: data crosses the bridge as text only, and the other
runtime must be installed on the machine.

The old v0.1 Python prototype is archived in `archive/` and is NOT used.
It was deleted from the main path at Yousuf's order.

## Why it is from scratch, honestly

No language appears from nothing — a CPU only understands machine code.
So every language's first compiler is written in something lower:

- C's first compiler was written in assembly
- Rust's first compiler was written in OCaml
- Go's first compiler was written in C

Velo v3 follows the same path: the compiler is written in C, but it
does NOT translate Velo to C or to Python. It generates x86-64 assembly
directly. The next step is to rewrite the compiler in Velo itself,
then C is gone too — that is called self-hosting.

## Install (only Velo — nothing else)

```bash
git clone https://github.com/yousuf323218/velo.git
cd velo/v5
gcc -O2 -o velo velo.c
gcc -O2 -o vil vil.c
./vil setup --fix   # fetches Node, Python runtimes etc. if missing; no sudo
```

Velo ships with its runtimes (Node 24, Python 3.12, PHP 8.4 + Composer)
inside `runtimes/`, but they are NOT in this repo — they are ~406MB of
binaries. `vil setup --fix` downloads them on first use, so installing
Velo is the only install you ever do. Check what is ready with
`./vil setup`.

## Use it

```
./velo examples/hello.velo
./examples/hello
```

Output is a native binary. Check it yourself:

```
file examples/hello
# examples/hello: ELF 64-bit LSB pie executable, x86-64 ...
```

## Velo v3 syntax — English, but unlike any other language

| Thing | C / Python / JS | Velo |
|---|---|---|
| print | `print`, `printf` | `show` |
| if | `if` | `when` |
| else | `else` | `otherwise` |
| loop | `for`, `while` | `spin` — one word for both |
| assignment | `x = 5` | **no `=` at all — `5 -> x`** (value first, name second) |
| block | `{ }` or `:` + indent | **`>>>` in, `<<<` out** |
| semicolon | `;` | **none** |
| function call | `f(5, 3)` | **`f! 5, 3` — no `()`** |
| function | `def f(a, b): return ...` | **`work f a b >>> give ... <<<`** |
| input | `input()` | **`take age`** (number) / **`take name`** (text, string first) |
| list | `[10, 20, 30]` | **`[10, 20, 30] -> nums`**, read `nums[1]`, count `len! nums` |
| true / false | `true` / `false` | **`yes` / `no`** |
| and / or | `and` / `or` | **`also` / `either`** |
| loop range | `1 to 5` means 5 excluded (Python) | **`1 to 5` means 1,2,3,4,5 — all included** |
| comment | `//` or `#` | **`~~`** |

## Examples — tested, all pass

### hello.velo
```
velo
show "Hello, Velo"
"Yousuf" -> name
show name
stop
```
Output:
```
Hello, Velo
Yousuf
```

### count.velo
```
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
Output: `adult` then `1 2 3 4 5`

### math.velo
```
velo
5 -> a
3 -> b
a + b -> total
show total
a * b -> product
show product

0 -> sum
1 -> j
spin j <= 10 >>>
  j + sum -> sum
  j + 1 -> j
<<<
show sum
stop
```
Output: `8`, `15`, `55`

## What v2 can do now

- integers, strings, variables
- `+ - * / %`, comparisons `> < >= <= == !=`
- `show`, `when / otherwise`, `spin` (for-style inclusive + while-style)
- `halt` (break), `skip` (continue), `yes / no`

## What v3 adds (done 2026-12-07, tested, all pass)

- `work` / `give` — functions. `work jog a b >>> give a + b <<<`, call it
  `jog! 5, 3`. Functions take and return numbers, up to 6 values, and can
  call each other — even themselves (recursion works: `fact! 5` = 120).
  Define a function before you call it, keep each call on one line, and
  put a nested call's result in a variable first
  (`jog! 2, 3 -> t` then `gun! t, 4`).
- `take` — keyboard input. `take age` reads a number. For text, make the
  name a string first (`"" -> name`), then `take name` reads one word.
- Lists — `[10, 20, 30] -> nums` (numbers only, max 64 items, first item
  is 0), read `nums[1]`, write `99 -> nums[1]`, count with `len! nums`.

Examples: `examples/funcs.velo` (8, 15, 42), `examples/fact.velo` (120, 1),
`examples/input.velo`, `examples/lists.velo` (10, 40, 99, 4, 179).

## What v4 adds (done 2026-12-07, tested, all pass)

Yousuf was right: v2/v3 were a toy — no modules, no package manager,
nothing you can build real work with. v4 fixes that:

- **`bring` modules** — `bring math` / `bring shop` inlines a module
  from `stdlib/` or `packages/` before compiling.
- **Standard library, written in Velo** — math (pow/abs/max/min/fact/gcd),
  shop (bill_total/discount/tax_total/change_due), grades, dice.
- **Builtins** — `save_text! / load_text! / append_text!`,
  `save_num! / load_num!`, `text_len!`, `roll!`, `now!`.
- **vpm — Velo Package Manager** (like pip/npm/composer, written in C):
  `vpm init/new/list/search/install/build/run`. Registry in
  `registry/` with 5 packages: math, shop, grades, dice, notes.
- **Real apps, tested** — shop_bill (100×3 → 300 → 270 → 310, saved
  to bill.txt), notes_app (save + load a note), dice_game.
  Full details in `v4/README.md`.

## What v5 adds (done 2026-12-07, tested, all pass) — Universal Bridge

Yousuf asked: use npm, pip and Composer modules from one language, so
other languages are not needed. v5 does that, honestly, through a bridge:

- **New builtins** — `js! "code"`, `py! "code"`, `php! "code"`,
  `cmd! "command"`. Each runs that language's own runtime (node /
  python3 / php) and returns its output as text.
- **Package manager-এর নাম এখন `vil`** (আগে vpm, vpm alias হিসেবে
  এখনো কাজ করে): `vil pip install fastapi`, `vil npm install express`,
  `vil php install psr/log` — vil আসল npm / pip / composer-কেই ডাকে,
  কিন্তু **Velo-র ভেতরে bundled runtime** দিয়ে (runtimes/: Node 24,
  Python 3.12, PHP 8.4 + Composer, ~406MB), তাই আলাদা করে Python /
  Node / PHP install করতে হয় না। প্রমাণ: `examples/proof.velo` —
  runtime path দেখায় bundled-টা, আর `PATH=/nonexistent` দিয়েও চলে।
  Packages land in `./vendor/npm`, `./vendor/pip`, `./vendor/php`.
  Bridge sets `NODE_PATH` / `PYTHONPATH` so plain `require('lodash')`
  / `import colorama` work. Tested: fastapi 0.165.2, express 5.3.0,
  psr/log — সব এক প্রোগ্রামে।
- **One program, three languages, tested** — `v5/examples/universal.velo`:
  npm lodash join + chunk, pip colorama 0.4.6 + requests (example.com
  200), Composer psr/log autoload + class check, PHP 6*7=42, Velo
  native 2+3=5. Full details in `v5/README.md`.
- **`vil setup` / `vil setup --fix` (done 2026-12-07, tested)** — bundle
  না থাকলে runtime চেক করে (bundled -> `~/.velo/runtimes` -> system,
  প্রতিটার source সহ table); `--fix` missing Node/PHP/Composer official
  source থেকে sha256 যাচাই করে `~/.velo/runtimes`-এ বসায় (no sudo),
  আর vil + bridge সেই runtime নিজে থেকেই ব্যবহার করে। Python-এর কোনো
  portable binary নেই, তাই python3 missing থাকলে `--fix` সত্যি কথাটা
  বলে OS-এর exact install কমান্ড দেয়।
- **Honest limits** — bridge passes text only (use JSON for lists /
  objects), it is slower than native code, and the other runtime must
  be installed. This VM had no PHP, so static PHP 8.4.1 + Composer
  2.11.3 were installed to `/usr/local/bin` to make the PHP test real.

## What is next

- Velo Explain / Velo Visual — the unique feature from the last chat:
  compiler explains a program in plain Bengali, or draws its flowchart
- then: remove libc `printf`, use raw syscalls only — fully standalone binary
- then: rewrite the compiler in Velo itself (self-hosting)
