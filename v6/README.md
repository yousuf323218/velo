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

## Regression (v6, 2026-12-07)

hello, funcs (8/15/42), fact (120/1), lists (10/40/99/4/179), stdlib_test,
builtins_test, bridge_test, php_test, strings_test (VELO IS FAST / velo is
fast / HELLO123), fetch_test (Example Domain), tools_test (exists 1/0,
sleep 2.002s), fetch_web (Example Domain via `bring web`), native_web
(200 + 404 + headers, all live), shop_bill (310, bill.txt has 310),
notes_app (HelloVelo, length 9), dice_game — all pass.

One fix during v6: the compiler first linked the old v5 `bridge.c`
(undefined `velo_serve` etc.), because its bridge search only knew v5
paths. The search now checks v6 first. Lesson: when a version adds new
bridge functions, the compiler must link that version's bridge.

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
- The compiler still uses libc. Next: raw syscalls, then self-hosting
  (the compiler rewritten in Velo).
