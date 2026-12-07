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
#include <ctype.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

static int file_exists(const char *p) {
    FILE *f = fopen(p, "rb");
    if (f) { fclose(f); return 1; }
    return 0;
}

// Bundled runtimes: Velo ships node 24, python 3.12 and php 8.4 inside
// runtimes/ next to the compiler, so no separate Python/Node/PHP
// install is needed. Search ./runtimes, $VELO_RUNTIMES, then the
// Velo v5 folder, then fall back to the system runtime by name.
// Host machine: 1 if this machine is ARM64 (aarch64 / arm64).
// The bundled runtimes are x86-64 binaries, so on ARM they must be skipped
// (an x86-64 node cannot run on a phone). VELO_TARGET overrides for tests.
static int host_is_arm(void) {
    static int cached = -1;
    if (cached >= 0) return cached;
    const char *e = getenv("VELO_TARGET");
    if (e && e[0]) { cached = strcmp(e, "arm64") == 0 || strcmp(e, "aarch64") == 0; return cached; }
    char m[64] = "";
    FILE *p = popen("uname -m 2>/dev/null", "r");
    if (p) { if (fgets(m, sizeof(m), p)) m[strcspn(m, "\n")] = '\0'; pclose(p); }
    cached = strcmp(m, "aarch64") == 0 || strcmp(m, "arm64") == 0;
    return cached;
}
static const char *find_runtime(const char *rel, const char *fallback) {
    static char buf[1024];
    const char *home = getenv("HOME");
    const char *env = getenv("VELO_RUNTIMES");
    if (env) {
        snprintf(buf, sizeof(buf), "%s/%s", env, rel);
        if (file_exists(buf)) return buf;
        // `vil setup --fix` installs runtimes as <dir>/bin/<name>
        // (php lives at bin/php, not php/php). Try that too.
        const char *base = strrchr(rel, '/');
        base = base ? base + 1 : rel;
        snprintf(buf, sizeof(buf), "%s/bin/%s", env, base);
        if (file_exists(buf)) return buf;
    }
    // Bundled runtimes are x86-64 only - never use them on ARM.
    if (!host_is_arm()) {
        snprintf(buf, sizeof(buf), "./runtimes/%s", rel);
        if (file_exists(buf)) return buf;
        snprintf(buf, sizeof(buf), "./v6/runtimes/%s", rel);
        if (file_exists(buf)) return buf;
        snprintf(buf, sizeof(buf), "./v5/runtimes/%s", rel);
        if (file_exists(buf)) return buf;
        if (home) {
            snprintf(buf, sizeof(buf), "%s/workspace/velo-language/v6/runtimes/%s", home, rel);
            if (file_exists(buf)) return buf;
            snprintf(buf, sizeof(buf), "%s/workspace/velo-language/v5/runtimes/%s", home, rel);
            if (file_exists(buf)) return buf;
        }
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

/* Termux runtimes live in <root>/termux/usr/lib (installed by
   `vil setup --fix`, inside Velo - never `pkg install`). When they
   exist, the runtime binaries need LD_LIBRARY_PATH set, or the loader
   cannot find their .so files. Only runtime invocations get it. */
static void termux_ld_prefix(char *out, size_t sz) {
    const char *ov = getenv("VELO_RUNTIME_DIR");
    const char *home = getenv("HOME");
    char lib[1200];
    if (ov && ov[0]) snprintf(lib, sizeof(lib), "%s/termux/usr/lib", ov);
    else if (home) snprintf(lib, sizeof(lib), "%s/.velo/runtimes/termux/usr/lib", home);
    else { out[0] = '\0'; return; }
    struct stat st;
    if (stat(lib, &st) == 0 && S_ISDIR(st.st_mode))
        snprintf(out, sz, "LD_LIBRARY_PATH=\"%s:$LD_LIBRARY_PATH\" ", lib);
    else out[0] = '\0';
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
    // SECURITY: if .velo_bridge.<ext> is a symlink planted by someone
    // else in this folder, fopen("w") would follow it and overwrite the
    // target file. Remove it first so we always create a fresh file.
    unlink(path);
    FILE *f = fopen(path, "w");
    if (!f) return strdup("");
    // PHP files need an opening tag, or PHP prints the code as plain text
    if (strcmp(ext, "php") == 0) fputs("<?php\n", f);
    fputs(code, f);
    fclose(f);
    char cmd[1024];
    char ld[1400]; termux_ld_prefix(ld, sizeof(ld));
    // Tell the other runtime where vpm put its packages, so a plain
    // require('lodash') / import colorama finds ./vendor/npm and
    // ./vendor/pip. If the folder does not exist, the env var is
    // harmless - the runtime just also looks in its normal places.
    if (strcmp(runner, "node") == 0)
        snprintf(cmd, sizeof(cmd), "%sNODE_PATH=./vendor/npm/node_modules \"%s\" %s 2>&1", ld, rt, path);
    else if (strcmp(runner, "python3") == 0)
        snprintf(cmd, sizeof(cmd), "%sPYTHONPATH=./vendor/pip \"%s\" %s 2>&1", ld, rt, path);
    else
        snprintf(cmd, sizeof(cmd), "%s\"%s\" %s 2>&1", ld, rt, path);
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

// ================= v6 native internals (no other language) =================

// velo_serve(port, file) - a tiny native HTTP server. BLOCKS forever:
// it serves `file` at / and /index.html, and any other readable file in
// the current folder at its own path (/style.css, /app.js, ...).
// Returns 0 only on error (bad port / bind failed). Content-Type is
// guessed from the extension: .html, .css, .js, .json, .png, else html.
int velo_serve(long port, const char *filepath) {
    int srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) return 0;
    int one = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    // SECURITY: bind localhost only, not 0.0.0.0. A Velo server must not
    // be reachable from the whole network (and the whole internet, on a
    // public machine) by default - that is how servers get hacked.
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons((unsigned short)port);
    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) < 0) { close(srv); return 0; }
    if (listen(srv, 16) < 0) { close(srv); return 0; }
    for (;;) {
        int cli = accept(srv, NULL, NULL);
        if (cli < 0) continue;
        char req[4096];
        ssize_t n = recv(cli, req, sizeof(req) - 1, 0);
        char path[512];
        path[0] = '\0';
        if (n > 4 && strncmp(req, "GET ", 4) == 0) {
            req[n] = '\0';
            char *s = req + 4, *e = strchr(s, ' ');
            size_t len = e ? (size_t)(e - s) : 0;
            if (len > 0 && len < sizeof(path)) { memcpy(path, s, len); path[len] = '\0'; }
            char *q = strchr(path, '?');
            if (q) *q = '\0';
        }
        const char *file = filepath;
        int code = 200;
        // SECURITY: path traversal. Without this check, GET /../secret
        // (or /../../etc/passwd) escapes the folder and serves ANY file
        // the server process can read. Reject ".." anywhere in the path.
        // (The server never URL-decodes, so %2e%2e stays literal text
        // and cannot reach a real file.)
        if (strstr(path, "..")) code = 404;
        else if (strcmp(path, "/") != 0 && strcmp(path, "/index.html") != 0 && path[0] != '\0') {
            static char alt[600];
            snprintf(alt, sizeof(alt), ".%s", path);
            if (access(alt, R_OK) == 0) file = alt;
            else code = 404;
        }
        const char *ctype = "text/html";
        if (strstr(file, ".css")) ctype = "text/css";
        else if (strstr(file, ".js")) ctype = "application/javascript";
        else if (strstr(file, ".json")) ctype = "application/json";
        else if (strstr(file, ".png")) ctype = "image/png";
        FILE *f = (code == 200) ? fopen(file, "rb") : NULL;
        char hdr[512];
        if (!f) {
            const char *body = "<h1>404 - Not Found</h1>";
            snprintf(hdr, sizeof(hdr), "HTTP/1.1 404 Not Found\r\nContent-Type: text/html\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n", strlen(body));
            send(cli, hdr, strlen(hdr), 0);
            send(cli, body, strlen(body), 0);
        } else {
            fseek(f, 0, SEEK_END);
            long sz = ftell(f);
            fseek(f, 0, SEEK_SET);
            snprintf(hdr, sizeof(hdr), "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %ld\r\nConnection: close\r\n\r\n", ctype, sz);
            send(cli, hdr, strlen(hdr), 0);
            char buf[8192];
            size_t r;
            while ((r = fread(buf, 1, sizeof(buf), f)) > 0) send(cli, buf, r, 0);
            fclose(f);
        }
        close(cli);
    }
    return 0;
}

// velo_fetch(url) - GET a URL with curl, return the body as text.
// SECURITY: the URL goes into a shell command inside single quotes.
// A URL containing ' (or ; & | $ ` etc.) would break out of the quotes
// and run arbitrary shell commands - e.g. fetch! "x' ; rm -rf ~ ; '".
// So only URL-safe characters are allowed; anything else returns "".
// Allowed: letters, digits, : / ? # . _ ~ % + @ & = - and , ;
static int url_ok(const char *u) {
    if (!u || !*u) return 0;
    if (strncmp(u, "http://", 7) != 0 && strncmp(u, "https://", 8) != 0) return 0;
    for (const unsigned char *p = (const unsigned char *)u; *p; p++) {
        unsigned char c = *p;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
            continue;
        if (c == ':' || c == '/' || c == '?' || c == '#' || c == '.' || c == '_' ||
            c == '~' || c == '%' || c == '+' || c == '@' || c == '&' || c == '=' ||
            c == '-' || c == ',' || c == ';')
            continue;
        return 0;
    }
    return 1;
}
char *velo_fetch(const char *url) {
    if (!url_ok(url)) return strdup("");
    char cmd[2048];
    snprintf(cmd, sizeof(cmd), "curl -s -L --max-time 30 '%s' 2>/dev/null", url);
    return velo_cmd(cmd);
}

// velo_upper / velo_lower - ASCII upper/lower case, new text returned.
char *velo_upper(const char *s) {
    char *out = strdup(s ? s : "");
    for (char *p = out; *p; p++) *p = (char)toupper((unsigned char)*p);
    return out;
}

char *velo_lower(const char *s) {
    char *out = strdup(s ? s : "");
    for (char *p = out; *p; p++) *p = (char)tolower((unsigned char)*p);
    return out;
}

// velo_sleep(seconds) - wait, then return 1.
long velo_sleep(long seconds) {
    if (seconds > 0) sleep((unsigned int)seconds);
    return 1;
}

// velo_exists(path) - 1 if the file exists, 0 if not.
long velo_exists(const char *path) {
    return access(path, F_OK) == 0 ? 1 : 0;
}
