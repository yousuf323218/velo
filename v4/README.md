# Velo v4 — now it does real work

v2/v3 were a toy: hello, maths, loops. v4 adds what a real language
needs — modules, a standard library, file/time/random builtins, and
a package manager like pip / npm / composer.

Still native, still no Python. The compiler (`velo.c`) emits x86-64
assembly and links a native ELF binary. `vpm` is also written in C.

## 1. Modules — `bring`

```
velo
bring math
bring shop
show pow! 2, 10
show bill_total! 100, 3
stop
```

`bring <name>` inlines `stdlib/<name>.velo` or `packages/<name>.velo`
before compiling. A module is just Velo `work` functions.

## 2. Standard library (in `stdlib/`, all written in Velo)

- **math** — `pow, abs, max, min, fact, gcd, is_even, square, cube`
- **shop** — `bill_total, discount, tax_total, change_due`
- **grades** — `grade_point, pass_fail`
- **dice** — `roll_dice, coin_flip`

Tested: `pow! 2, 10 = 1024`, `fact! 5 = 120`, `gcd! 12, 18 = 6`,
`bill_total! 100, 3 = 300`, `grade_point! 85 = 5`.

## 3. Builtins (new in v4)

- `text_len! "Yousuf"` — 6
- `roll! 6` — random 0..5, `now!` — seconds since 1970
- `save_text! "note.txt", msg` — write text, gives 1 on success
- `append_text! "note.txt", " more"` — add to a file
- `load_text! "note.txt"` — read text back
- `save_num! "bill.txt", 310` / `load_num! "bill.txt"` — numbers in files

## 4. vpm — Velo Package Manager

Build it: `gcc -O2 -o vpm vpm.c`

```
vpm init [name]      make velo.toml here
vpm new <name>       scaffold a new package
vpm list             installed packages in ./packages
vpm search <term>    search the registry
vpm install <name>   install from registry into ./packages
vpm build <file>     compile with velo
vpm run <file>       compile + run
```

Registry: `../registry/` — 5 packages to start: math, shop, grades,
dice, notes. Each has `main.velo` + `velo.toml` (name, version,
description, author, deps).

## 5. Real apps (tested, in `examples/`)

- **shop_bill.velo** — price 100, qty 3 → total 300, discount 10% → 270,
  tax 15% → 310, saves 310 to `bill.txt`
- **notes_app.velo** — take a note, save it, load it back, show its length
- **dice_game.velo** — roll 3 dice, add them up, `Big win` if 12+

Run one from a project folder:
```
vpm init shop-app
vpm install math
vpm install shop
vpm run shop_bill.velo
```

## Rules that still hold

- English only, no `if/for/while/print/def`, no `=`, no `;`, no `{ }`
- `value -> name`, blocks `>>>` / `<<<`, calls `name! args`
- A call eats the whole expression after it — so `roll! 6 + 1` means
  `roll(6+1)`. Put the result in a variable first, then add:
  `roll! 6 -> r` then `r + 1 -> r`. Same for `abs! 0 - 7`.

## What is still missing (honest)

- No strings as function parameters for `show` (builtins work with them,
  `show` does not yet) — string functions are limited
- No web / HTTP module yet, no `velo publish` to a remote registry
- Still uses libc `printf/scanf/fopen` — raw syscalls are the next step
