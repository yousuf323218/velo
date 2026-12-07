// bridge.c - Velo v5 universal bridge runtime (tiny C helper, like libc)
// Velo itself is still native assembly from velo.c. This file only does
// what hand-written assembly does badly: run another language's own
// runtime (node / python3 / php / any shell command), capture its
// output as text, and give it back to the Velo program as a string.
//
// How it works (honest, no magic):
//   js!  "code"  -> write code to .velo_bridge.js, run `node` on it
//   py!  "code"  -> write code to .velo_bridge.py, run `python3` on it
//   php! "code"  -> write code to .velo_bridge.php, run `php` on it
//   cmd! "ls"    -> run the shell command directly
// The other language still needs its own runtime installed on the
// machine - but Velo ships one bundled in runtimes/, and
// `vil setup --fix` can install one into ~/.velo/runtimes, so in
// practice the bridge finds node/python3/php in this order:
// bundled runtimes/ -> ~/.velo/runtimes/bin -> system PATH.
// Only if none of those has it does the output become that error
// text - Velo cannot conjure a runtime out of nothing. Data crosses
// the bridge as text only, so it is slower than native Velo code.
// That is the real trade-off, the same as every other language's
// foreign-function / subprocess bridge.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int file_exists(const char *p) {
    FILE *f = fopen(p, "rb");
    if (f) { fclose(f); return 1; }
    return 0;
}

// Bundled runtimes: Velo ships node 24, python 3.12 and php 8.4 inside
// runtimes/ next to the compiler, so no separate Python/Node/PHP
// install is needed. Search ./runtimes, $VELO_RUNTIMES, then the
// Velo v5 folder, then fall back to the system runtime by name.
static const char *find_runtime(const char *rel, const char *fallback) {
    static char buf[1024];
    const char *home = getenv("HOME");
    const char *env = getenv("VELO_RUNTIMES");
    if (env) {
        snprintf(buf, sizeof(buf), "%s/%s", env, rel);
        if (file_exists(buf)) return buf;
    }
    snprintf(buf, sizeof(buf), "./runtimes/%s", rel);
    if (file_exists(buf)) return buf;
    snprintf(buf, sizeof(buf), "./v5/runtimes/%s", rel);
    if (file_exists(buf)) return buf;
    if (home) {
        snprintf(buf, sizeof(buf), "%s/workspace/velo-language/v5/runtimes/%s", home, rel);
        if (file_exists(buf)) return buf;
    }
    return fallback;
}

// Runtimes installed by `vil setup --fix` into ~/.velo/runtimes/bin
// (or $VELO_RUNTIME_DIR/bin). Returns NULL if not installed there.
static const char *find_user_runtime(const char *name) {
    static char ubuf[1024];
    const char *ov = getenv("VELO_RUNTIME_DIR");
    const char *home = getenv("HOME");
    if (ov && ov[0]) snprintf(ubuf, sizeof(ubuf), "%s/bin/%s", ov, name);
    else if (home) snprintf(ubuf, sizeof(ubuf), "%s/.velo/runtimes/bin/%s", home, name);
    else return NULL;
    if (file_exists(ubuf)) return ubuf;
    return NULL;
}

static char *run_code(const char *code, const char *ext, const char *runner) {
    // Resolve the bundled runtime first, then ~/.velo/runtimes
    // (vil setup --fix), then the system runtime by name.
    const char *rt = runner;
    if (strcmp(runner, "node") == 0) rt = find_runtime("node/bin/node", "node");
    else if (strcmp(runner, "python3") == 0) rt = find_runtime("python/bin/python3", "python3");
    else if (strcmp(runner, "php") == 0) rt = find_runtime("php/php", "php");
    if (rt == runner) {
        const char *u = find_user_runtime(runner);
        if (u) rt = u;
    }
    char path[256];
    snprintf(path, sizeof(path), ".velo_bridge.%s", ext);
    FILE *f = fopen(path, "w");
    if (!f) return strdup("");
    // PHP files need an opening tag, or PHP prints the code as plain text
    if (strcmp(ext, "php") == 0) fputs("<?php\n", f);
    fputs(code, f);
    fclose(f);
    char cmd[1024];
    // Tell the other runtime where vpm put its packages, so a plain
    // require('lodash') / import colorama finds ./vendor/npm and
    // ./vendor/pip. If the folder does not exist, the env var is
    // harmless - the runtime just also looks in its normal places.
    if (strcmp(runner, "node") == 0)
        snprintf(cmd, sizeof(cmd), "NODE_PATH=./vendor/npm/node_modules \"%s\" %s 2>&1", rt, path);
    else if (strcmp(runner, "python3") == 0)
        snprintf(cmd, sizeof(cmd), "PYTHONPATH=./vendor/pip \"%s\" %s 2>&1", rt, path);
    else
        snprintf(cmd, sizeof(cmd), "\"%s\" %s 2>&1", rt, path);
    FILE *p = popen(cmd, "r");
    if (!p) return strdup("");
    char *out = malloc(8192);
    if (!out) { pclose(p); return strdup(""); }
    out[0] = '\0';
    size_t len = 0;
    char chunk[1024];
    while (fgets(chunk, sizeof(chunk), p)) {
        size_t cl = strlen(chunk);
        if (len + cl < 8191) { memcpy(out + len, chunk, cl); len += cl; out[len] = '\0'; }
    }
    pclose(p);
    while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r')) out[--len] = '\0';
    return out;
}

char *velo_js(const char *code) { return run_code(code, "js", "node"); }
char *velo_py(const char *code) { return run_code(code, "py", "python3"); }
char *velo_php(const char *code) { return run_code(code, "php", "php"); }

char *velo_cmd(const char *cmd) {
    FILE *p = popen(cmd, "r");
    if (!p) return strdup("");
    char *out = malloc(8192);
    if (!out) { pclose(p); return strdup(""); }
    out[0] = '\0';
    size_t len = 0;
    char chunk[1024];
    while (fgets(chunk, sizeof(chunk), p)) {
        size_t cl = strlen(chunk);
        if (len + cl < 8191) { memcpy(out + len, chunk, cl); len += cl; out[len] = '\0'; }
    }
    pclose(p);
    while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r')) out[--len] = '\0';
    return out;
}
