# Velo v5 — Universal Bridge: every library in one language

v5 adds to v4 (bring, stdlib, builtins, vil): **npm / pip / Composer
modules can be used from Velo** — and the package manager is now named
**`vil`** (it was `vpm`; `vpm` still works as an alias).

## `vil` — no separate installs needed

Python, Node and PHP all ship **inside Velo**, in the `runtimes/` folder:

- `runtimes/node/` — Node 24.22.1 + npm 11.19.1 (official tarball)
- `runtimes/python/` — Python 3.12.7 + pip 24.1.2 (python-build-standalone)
- `runtimes/php/` — PHP 8.4.1 static binary + Composer 2.11.3 (composer.phar)

Total ~406 MB — that is the price of "no separate install". `vil` and the
bridge look for these bundled runtimes first, and fall back to the system
ones if the bundle is missing.

```
vil pip install fastapi      -> ./vendor/pip (bundled Python)
vil npm install express      -> ./vendor/npm (bundled Node)
vil php install psr/log      -> ./vendor/php (bundled PHP + Composer)
vil install math             -> Velo registry, as before
```

Proof — `examples/proof.velo` prints which runtime is actually running
(the bundled one, not the system one):

```
/home/hatch/workspace/velo-language/v5/runtimes/python/bin/python3
/home/hatch/workspace/velo-language/v5/runtimes/node/bin/node
/home/hatch/workspace/velo-language/v5/runtimes/php/php
fastapi 0.165.2
express 5.3.0
psr-log-ok
```

Even stronger proof: run it with `PATH=/nonexistent` (no Python/Node/PHP
findable in PATH at all) and the same output appears — the bridge calls the
bundled runtimes by absolute path.

## How it works — the honest version

Velo does not magically turn JS/Python/PHP libraries native. It is a
**bridge**:

- A Velo program still runs as a native binary.
- `js!` / `py!` / `php!` run the code in that language's own runtime —
  the bundled `node`, `python3` or `php` — and return the output as text.
- Data crosses the bridge as text only, so it is slower than native Velo
  code. That is the real trade-off, the same as every other language's
  FFI / subprocess bridge.

## New builtins (v5)

```
js!  "<JS code>"      -> runs node, returns output as text
py!  "<Python code>"  -> runs python3, returns output as text
php! "<PHP code>"     -> runs php, returns output as text
cmd! "<shell command>" -> runs a shell command, returns output as text
```

- In JS code use `process.stdout.write(...)`, not `console.log`, or an
  extra newline appears.
- In Python code use `print(..., end='')` for the same reason.
- In PHP code do not write `<?php` — the bridge adds it.
- Use single quotes inside, because the outside is a double-quoted
  Velo string: `js! "require('lodash')"`.

## `vil` — one command for three package managers (was `vpm`)

```
vil pip install fastapi      -> ./vendor/pip
vil npm install express      -> ./vendor/npm/node_modules/express
vil php install psr/log      -> ./vendor/php/vendor/psr/log
vil install npm:lodash       -> old syntax, still works
vil install math             -> Velo registry, as before
```

`vil` actually calls npm / pip / composer — they do the installing, but
with the **bundled runtime**. While the bridge runs, `NODE_PATH` is set to
`./vendor/npm/node_modules` and `PYTHONPATH` to `./vendor/pip`, so plain
`require('lodash')` / `import colorama` work. For PHP, write
`require 'vendor/php/vendor/autoload.php';`.

## Three languages in one program — tested

`examples/universal.velo` (test project `/tmp/veloapp5`, run with
`vil run universal.velo`):

```
--- npm lodash ---
Velo-is-fast
[[1,2],[3,4]]
--- pip colorama ---
colorama 0.4.6
200
--- composer psr/log ---
psr-log-ok
42
--- Velo native ---
5
```

That is: npm lodash `join` + `chunk`, pip colorama 0.4.6 + requests
(example.com returns 200), Composer psr/log autoload + class check,
PHP 6*7=42, and native Velo 2+3=5 — all in one `.velo` file.

## Website — yes, a site can be built (tested)

Velo itself had no native HTTP server yet (that came in v6), but a site
already works through the bridge: `examples/website.velo` writes an
Express server and starts it in the background:

```
vil npm install express
vil run examples/website.velo
```

```
Making website...
Server file written
started
Site: http://localhost:3000
```

```
$ curl http://localhost:3000/
<h1>Velo Site</h1><p>Hello from Velo + Express</p>
$ curl http://localhost:3000/api/hello
{"msg":"Hello from Velo"}
```

FastAPI (pip) works the same way. The honest note: Express/Node actually
runs the site, Velo calls it through the bridge. v6's native `serve!`
removes the need for Express.

## Files

- `velo.c` — the v4 compiler + `js!` / `py!` / `php!` / `cmd!` builtins
- `bridge.c` — the bridge runtime (a small C helper, like libc; Velo
  itself is still native assembly; bundled runtimes are tried first)
- `vil.c` — `vil` (was `vpm`) + `vil pip/npm/php install`, installing
  with the bundled runtimes; the `vpm` binary is kept as an alias
- `runtimes/` — bundled Node 24, Python 3.12, PHP 8.4 + Composer (~406 MB)
- `examples/bridge_test.velo`, `examples/php_test.velo`,
  `examples/universal.velo`, `examples/proof.velo`, `examples/website.velo`

## Regression (v5, 2026-12-07)

hello, funcs (8/15/42), fact (120/1), lists (10/40/99/4/179), stdlib_test,
builtins_test, bridge_test, php_test, shop_bill (310, bill.txt has 310),
notes_app (HelloVelo, length 9), dice_game — all pass.

## Limits (still)

- The bridge passes text only (use JSON for lists/objects).
- A call eats the whole expression after it (`roll! 6 + 1` = `roll(7)`) —
  put a call result in a variable first.
- `show` inside a function does not correctly show a string parameter.
- No web/HTTP module in v5 itself (v6 adds native `serve!` / `fetch!`),
  registry is local-only, and the compiler still uses libc.
