# Velo v5 — Universal Bridge: এক ভাষায় সব ভাষার লাইব্রেরি

v4-এর সবকিছু (bring, stdlib, builtins) + **npm / pip / Composer মডিউল Velo থেকে ব্যবহার করা যায়** — আর Velo-র package manager-এর নাম এখন **vil** (আগে vpm ছিল, vpm alias হিসেবে এখনো কাজ করে)।

## vil — আর আলাদা করে কিছু install করতে হয় না

Velo-র সাথে Python, Node, PHP — তিনটা runtime-ই **Velo-র ভেতরে** আসে, `runtimes/` ফোল্ডারে:

- `runtimes/node/` — Node 24.22.1 + npm 11.19.1 (official tarball)
- `runtimes/python/` — Python 3.12.7 + pip 24.1.2 (python-build-standalone)
- `runtimes/php/` — PHP 8.4.1 static binary + Composer 2.11.3 (composer.phar)

মোট ~406MB — এটাই "আলাদা install লাগবে না"-র দাম। vil আর bridge এই bundled runtime-ই আগে খোঁজে, না পেলে system-এরটা ব্যবহার করে।

```
vil pip install fastapi      -> ./vendor/pip (bundled Python দিয়ে)
vil npm install express      -> ./vendor/npm (bundled Node দিয়ে)
vil php install psr/log      -> ./vendor/php (bundled PHP + Composer দিয়ে)
vil install math             -> Velo registry থেকে (আগের মতো)
```

প্রমাণ — `examples/proof.velo` চালালে runtime-এর path দেখায়, system-এরটা না:

```
/home/hatch/workspace/velo-language/v5/runtimes/python/bin/python3
/home/hatch/workspace/velo-language/v5/runtimes/node/bin/node
/home/hatch/workspace/velo-language/v5/runtimes/php/php
fastapi 0.165.2
express 5.3.0
psr-log-ok
```

আরো কঠিন প্রমাণ: `PATH=/nonexistent` দিয়ে চালালেও (PATH-এ python/node/php কিছুই নেই) একই আউটপুট আসে — কারণ bridge absolute path দিয়ে bundled runtime ডাকে।

## কীভাবে কাজ করে — সত্যিটা

Velo কোনো জাদু করে JS/Python/PHP লাইব্রেরিকে native বানায় না। এটা **bridge**:

- Velo প্রোগ্রাম native binary হিসেবেই চলে।
- `js!` / `py!` / `php!` লিখলে Velo সেই কোডটা ওই ভাষার নিজের runtime-এ চালায় — bundled `node`, `python3`, `php` — আর আউটপুটটা text হিসেবে ফিরিয়ে আনে।
- ডেটা bridge পার হয় শুধু text হিসেবে, তাই native Velo কোডের চেয়ে ধীর। এটাই আসল trade-off — অন্য সব ভাষার FFI / subprocess bridge-ও একইভাবে কাজ করে।

## নতুন builtin (v5)

```
js!  "<JS code>"    -> node দিয়ে চালায়, আউটপুট text হিসেবে দেয়
py!  "<Python code>" -> python3 দিয়ে চালায়, আউটপুট text হিসেবে দেয়
php! "<PHP code>"    -> php দিয়ে চালায়, আউটপুট text হিসেবে দেয়
cmd! "<shell command>" -> শেল কমান্ড চালায়, আউটপুট text হিসেবে দেয়
```

- JS কোডে `process.stdout.write(...)` ব্যবহার করো (console.log নয়, নইলে বাড়তি newline আসে)।
- Python কোডে `print(..., end='')` ব্যবহার করো।
- PHP কোডে `<?php` লিখতে হয় না — bridge নিজে যোগ করে দেয়।
- ভেতরে single quote ব্যবহার করো, কারণ বাইরে double quote: `js! "require('lodash')"`

## vil — এক কমান্ডে তিন package manager (আগের নাম vpm)

```
vil pip install fastapi      -> ./vendor/pip
vil npm install express      -> ./vendor/npm/node_modules/express
vil php install psr/log      -> ./vendor/php/vendor/psr/log
vil install npm:lodash       -> পুরনো syntax, এখনো কাজ করে
vil install math             -> Velo registry থেকে (আগের মতো)
```

vil আসলে npm / pip / composer-কেই ডাকে — ওরাই install করে, কিন্তু **bundled runtime** দিয়ে। bridge চালানোর সময় `NODE_PATH=./vendor/npm/node_modules` আর `PYTHONPATH=./vendor/pip` সেট করা থাকে, তাই সাধারণ `require('lodash')` / `import colorama` কাজ করে। PHP-র জন্য `require 'vendor/php/vendor/autoload.php';` লিখতে হয়।

## vil setup — runtime আছে কি না চেক করা, না থাকলে install করা

Velo-র সাথে runtime bundled থাকলেও — vil binary একা copy করলে, বা অন্য মেশিনে — bundle নাও থাকতে পারে। তখন:

```
vil setup            -> node+npm, python3+pip, php+composer চেক করে, table দেখায়
vil setup --fix      -> যা missing, তা ~/.velo/runtimes-এ install করে
```

চেক করার ক্রম: bundled `runtimes/` -> `~/.velo/runtimes` -> system PATH। প্রতিটা tool-এর পাশে source লেখা থাকে (bundled / user / system)। সব ready থাকলে exit 0, কিছু missing থাকলে exit 1।

`--fix` শুধু official জায়গা থেকে নামায় (nodejs.org, dl.static-php.dev, getcomposer.org), sha256 দিয়ে যাচাই করে, system-এ কিছু লেখে না, sudo লাগে না, আর দুইবার চালালেও সমস্যা নেই — যা আছে তা skip করে। `--fix` দিয়ে বসানো runtime vil আর bridge নিজে থেকেই ব্যবহার করে (`~/.velo/runtimes/bin` খোঁজে) — shell-এও চাইলে `export PATH="$HOME/.velo/runtimes/bin:$PATH"` যোগ করা যায়।

**সত্যি সীমা — Python:** Python-এর কোনো নির্ভরযোগ্য portable binary নেই, তাই `--fix` Python install করতে পারে না। python3 missing থাকলে সেটা সত্যি কথাটা বলে আর OS-এর exact কমান্ডটা দেয় (Ubuntu-তে `sudo apt update && sudo apt install -y python3 python3-pip`)। pip missing থাকলে (Python আছে, pip নেই) `--fix` ensurepip দিয়ে বসানোর চেষ্টা করে — কিন্তু Debian/Ubuntu-তে system Python-এর ensurepip বন্ধ করা থাকে, তখনও apt-ই উত্তর।

## এক প্রোগ্রামে তিন ভাষা — টেস্ট করা

`examples/universal.velo` (টেস্ট প্রজেক্ট `/tmp/veloapp5`-এ `vpm run universal.velo` দিয়ে চালানো হয়েছে):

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

মানে: npm-এর lodash `join` + `chunk`, pip-এর colorama 0.4.6 + requests (example.com 200), Composer-এর psr/log autoload + class check, PHP-তে 6*7=42, আর Velo native-এ 2+3=5 — সব একটাই `.velo` ফাইলে।

## ফাইল

- `velo.c` — v4 compiler + `js!`/`py!`/`php!`/`cmd!` builtin
- `bridge.c` — bridge runtime (ছোট C helper, libc-র মতো; Velo ভাষাটা এখনো native assembly; bundled runtime আগে খোঁজে)
- `vil.c` — vil (আগের vpm) + `vil pip/npm/php install`, bundled runtime দিয়ে install করে; `vpm` binary alias হিসেবে রাখা আছে; `vil setup` / `vil setup --fix` runtime চেক + install করে
- `runtimes/` — bundled Node 24, Python 3.12, PHP 8.4 + Composer (~406MB)
- `examples/bridge_test.velo`, `examples/php_test.velo`, `examples/universal.velo`, `examples/proof.velo`

## Website — হ্যাঁ, সাইট বানানো যায় (2026-12-07, টেস্ট করা)

Velo-র নিজের এখনো native HTTP server নেই — সেটাই সবচেয়ে বড় বাকি
জিনিস। কিন্তু bridge দিয়ে **আজই** সাইট বানানো যায়: `examples/website.velo`
Express (npm) দিয়ে সাইট বানায় — Velo প্রোগ্রামটাই `server.js` লেখে,
background-এ চালায়, আর সাইট চলে:

```
vil npm install express
vil run examples/website.velo
```

টেস্ট করা আউটপুট:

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

FastAPI (pip) দিয়েও একইভাবে হয় — `vil pip install fastapi`। সত্যিটা:
সাইটটা আসলে Express/Node চালায়, Velo bridge দিয়ে ডাকে। Velo-র নিজের
native `serve!` builtin এখনো বাকি — সেটা বানালে আর Express লাগবে না।

## Regression (v5, 2026-12-07)

hello, funcs (8/15/42), fact (120/1), lists (10/40/99/4/179), stdlib_test, builtins_test, bridge_test, php_test, shop_bill (310, bill.txt-এ 310), notes_app (HelloVelo, len 9), dice_game — সব পাস। `vil setup` — bundled থাকলে 6টাই ready, exit 0; PATH খালি + bundle লুকালে 6টাই missing, exit 1; `--fix` temp prefix-এ Node 24.22.1 + PHP 8.4.28 + Composer 2.11.3 install করে (sha256 যাচাইসহ), Python-এর জন্য apt কমান্ড দেয়; bridge user runtime দিয়েও চলে (node/php/python path প্রমাণিত)।

## সীমা (এখনো)

- Bridge দিয়ে শুধু text আদান-প্রদান হয় — list/object সরাসরি পাস করা যায় না, JSON string হিসেবে পাস করতে হয়।
- অন্য ভাষার runtime না থাকলে সেই ভাষার মডিউল চলবে না — `vil setup --fix` দিয়ে Node/PHP/Composer বসানো যায়, Python বসাতে হয় OS package manager দিয়ে।
- একবারে একটাই bridge call-এর আউটপুট ধরে রাখা নিরাপদ — প্রতিটা call নতুন string দেয়।
- v4-র পুরনো সীমাগুলো এখনো আছে: call পুরো expression খায়, string parameter-এ `show` কাজ করে না, web/HTTP মডিউল নেই, registry local-only, libc এখনো আছে।
