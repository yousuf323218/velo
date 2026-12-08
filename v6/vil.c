// vil - Velo Installer. Like pip for Python, npm for Node,
// composer for PHP - but for Velo, and it ALSO installs from
// those three ecosystems, with their runtimes bundled inside Velo:
//   vil install <name>     install a Velo package from the registry
//   vil pip install <pkg>  install a pip package (FastAPI, requests...)
//   vil npm install <pkg>  install an npm package (Express, lodash...)
//   vil php install <pkg>  install a Composer package (psr/log...)
//   vil build <file.velo>  compile a program with the Velo compiler
//   vil run <file.velo>    compile + run it
// Bundled runtimes live in runtimes/ next to vil (node 24, python 3.12,
// php 8.4 + composer). vil and the Velo bridge use those first, so a
// user never installs Python / Node / PHP separately - Velo brings
// them with it. If the bundled folder is missing, vil falls back to
// the system-installed python3 / npm / composer and says so.
// Registry: ./registry, ../registry, or $HOME/workspace/velo-language/registry
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static void usage(void) {
    printf("vil - Velo Installer - vil\n");
    printf("  vil init [name]       make velo.toml here\n");
    printf("  vil new <name>        scaffold a new package\n");
    printf("  vil list              installed packages\n");
    printf("  vil search <term>     search the registry\n");
    printf("  vil install <name>    install a package into ./packages\n");
    printf("  vil pip install <pkg> install a pip package into ./vendor/pip\n");
    printf("  vil npm install <pkg> install an npm package into ./vendor/npm\n");
    printf("  vil php install <pkg> install a Composer package into ./vendor/php\n");
    printf("  vil build <file>      compile with velo\n");
    printf("  vil run <file>        compile + run\n");
    printf("  vil setup             check bridge runtimes: node+npm, python3+pip, php+composer\n");
    printf("  vil setup --fix       install missing runtimes into ~/.velo/runtimes\n");
    printf("  vil update            update Velo to the latest version (same as `velo update`)\n");
}
static int exists_file(const char *p) { FILE *f = fopen(p, "rb"); if (f) { fclose(f); return 1; } return 0; }
static int exists_dir(const char *p) { DIR *d = opendir(p); if (d) { closedir(d); return 1; } return 0; }
static void mkdir_p(const char *p) { char cmd[1024]; snprintf(cmd, sizeof(cmd), "mkdir -p \"%s\"", p); system(cmd); }
static int copy_file(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb"); if (!in) return 0;
    FILE *out = fopen(dst, "wb"); if (!out) { fclose(in); return 0; }
    char buf[8192]; size_t n;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) fwrite(buf, 1, n, out);
    fclose(in); fclose(out); return 1;
}
static int find_registry_pkg(const char *name, char *dir_out, size_t sz) {
    const char *home = getenv("HOME");
    char cand[1024];
    const char *bases[4];
    char b0[1024], b1[1024], b2[1024];
    snprintf(b0, sizeof(b0), "./registry/%s", name);
    snprintf(b1, sizeof(b1), "../registry/%s", name);
    snprintf(b2, sizeof(b2), "%s/workspace/velo-language/registry/%s", home ? home : "", name);
    bases[0]=b0; bases[1]=b1; bases[2]=b2; bases[3]=NULL;
    for (int i = 0; bases[i]; i++) {
        snprintf(cand, sizeof(cand), "%s/main.velo", bases[i]);
        if (exists_file(cand)) { snprintf(dir_out, sz, "%s", bases[i]); return 1; }
    }
    return 0;
}
static void registry_base(char *out, size_t sz) {
    const char *home = getenv("HOME");
    if (exists_dir("./registry")) { snprintf(out, sz, "./registry"); return; }
    if (exists_dir("../registry")) { snprintf(out, sz, "../registry"); return; }
    snprintf(out, sz, "%s/workspace/velo-language/registry", home ? home : "");
}
static void toml_field(const char *toml, const char *key, char *out, size_t sz) {
    char pat[64]; snprintf(pat, sizeof(pat), "%s = \"", key);
    const char *p = strstr(toml, pat);
    if (!p) { snprintf(out, sz, "?"); return; }
    p += strlen(pat);
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < sz) out[i++] = *p++;
    out[i] = '\0';
}
static char *read_all(const char *path) {
    FILE *f = fopen(path, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1);
    if (fread(b, 1, (size_t)n, f) != (size_t)n) {}
    b[n] = '\0'; fclose(f); return b;
}
static int find_velo(char *out, size_t sz) {
    const char *home = getenv("HOME");
    const char *cands[5];
    char c0[1024], c1[1024], c2[1024];
    snprintf(c0, sizeof(c0), "./velo");
    snprintf(c1, sizeof(c1), "./v6/velo");
    snprintf(c2, sizeof(c2), "%s/workspace/velo-language/v6/velo", home ? home : "");
    cands[0]=c0; cands[1]=c1; cands[2]=c2; cands[3]="velo"; cands[4]=NULL;
    for (int i = 0; cands[i]; i++) {
        if (i < 3) { if (exists_file(cands[i])) { snprintf(out, sz, "%s", cands[i]); return 1; } }
        else { char cmd[1024]; snprintf(cmd, sizeof(cmd), "command -v velo >/dev/null 2>&1"); if (system(cmd) == 0) { snprintf(out, sz, "velo"); return 1; } }
    }
    return 0;
}

static int capture_first(const char *cmd, char *out, size_t sz);
static int have_cmd(const char *c);
static int download_file(const char *url, const char *dest);

// Host machine: 1 if this machine is ARM64 (aarch64 / arm64).
// The bundled runtimes are x86-64 binaries, so on ARM they must be skipped
// (an x86-64 node cannot run on a phone). VELO_TARGET overrides for tests.
static int host_is_arm(void) {
    static int cached = -1;
    if (cached >= 0) return cached;
    const char *e = getenv("VELO_TARGET");
    if (e && e[0]) { cached = strcmp(e, "arm64") == 0 || strcmp(e, "aarch64") == 0; return cached; }
    char m[64] = "";
    capture_first("uname -m 2>/dev/null", m, sizeof(m));
    cached = strcmp(m, "aarch64") == 0 || strcmp(m, "arm64") == 0;
    return cached;
}
// Termux (Android): the downloaded glibc runtimes cannot run there
// (Termux uses Android's Bionic libc, not glibc). Runtimes on Termux
// come from the Termux packages: pkg install nodejs python php.
static int is_termux(void) {
    const char *p = getenv("PREFIX");
    if (p && strstr(p, "com.termux")) return 1;
    char o[64] = "";
    capture_first("uname -o 2>/dev/null", o, sizeof(o));
    return strcmp(o, "Android") == 0;
}

// Bundled runtimes: runtimes/ next to vil, or in the Velo v5 folder.
// Returns 1 and fills out with the runtimes dir, or 0 if none found.
// On ARM the bundled x86-64 runtimes are skipped (see host_is_arm).
static int find_runtimes(char *out, size_t sz) {
    const char *home = getenv("HOME");
    const char *env = getenv("VELO_RUNTIMES");
    char c0[1024], c1[1024], c2[1024];
    if (env) { snprintf(out, sz, "%s", env); if (exists_dir(out)) return 1; }
    if (host_is_arm()) return 0;
    snprintf(c0, sizeof(c0), "./runtimes");
    if (exists_dir(c0)) { snprintf(out, sz, "%s", c0); return 1; }
    snprintf(c1, sizeof(c1), "./v6/runtimes");
    if (exists_dir(c1)) { snprintf(out, sz, "%s", c1); return 1; }
    snprintf(c1, sizeof(c1), "./v5/runtimes");
    if (exists_dir(c1)) { snprintf(out, sz, "%s", c1); return 1; }
    snprintf(c2, sizeof(c2), "%s/workspace/velo-language/v6/runtimes", home ? home : "");
    if (exists_dir(c2)) { snprintf(out, sz, "%s", c2); return 1; }
    snprintf(c2, sizeof(c2), "%s/workspace/velo-language/v5/runtimes", home ? home : "");
    if (exists_dir(c2)) { snprintf(out, sz, "%s", c2); return 1; }
    return 0;
}

// Forward declarations: defined in the `vil setup` section below.
static void user_runtime_root(char *out, size_t sz);
static int is_exec_file(const char *p);

// SECURITY: package names go into shell commands (pip/npm/composer).
// A name like "requests; rm -rf ~" would run arbitrary shell. Whitelist
// per ecosystem; anything else is refused before any command is built.
static int pkg_name_ok(const char *eco, const char *pkg) {
    if (!pkg || !*pkg || strlen(pkg) > 200) return 0;
    if (strcmp(eco, "pip") == 0) {
        for (const unsigned char *p = (const unsigned char *)pkg; *p; p++) {
            unsigned char c = *p;
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                c == '_' || c == '.' || c == '-' || c == '[' || c == ']' || c == ',' || c == '=')
                continue;
            return 0;
        }
        return 1;
    }
    if (strcmp(eco, "npm") == 0) {
        int slash = 0;
        for (const unsigned char *p = (const unsigned char *)pkg; *p; p++) {
            unsigned char c = *p;
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                c == '_' || c == '.' || c == '-' || c == '@' || c == '~')
                continue;
            if (c == '/') { if (++slash > 1) return 0; continue; }
            return 0;
        }
        return 1;
    }
    // composer: vendor/package, lowercase
    int slash = 0;
    for (const unsigned char *p = (const unsigned char *)pkg; *p; p++) {
        unsigned char c = *p;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '_' || c == '.' || c == '-')
            continue;
        if (c == '/') { if (++slash > 1) return 0; continue; }
        return 0;
    }
    return slash == 1;
}
// SECURITY: registry names are used as file paths (./registry/<name>,
// ./packages/<name>.velo). A name like "../../etc" would read/write
// outside those folders. Only plain names are allowed.
static int registry_name_ok(const char *name) {
    if (!name || !*name || strlen(name) > 64) return 0;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++) {
        unsigned char c = *p;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '_' || c == '-')
            continue;
        return 0;
    }
    return 1;
}
// SECURITY: file names that go into quoted shell commands (vil build/run).
// A " or $ or ` in the name would break out of the quotes.
static int shell_name_ok(const char *s) {
    if (!s || !*s) return 0;
    for (const char *p = s; *p; p++)
        if (*p == '"' || *p == '$' || *p == '`' || *p == '\n') return 0;
    return 1;
}

// Install one foreign package with a runtime, in order:
// bundled runtimes/ -> ~/.velo/runtimes (vil setup --fix) -> system.
// Returns 0 on success.
static int install_foreign(const char *eco, const char *pkg) {
    if (!pkg_name_ok(eco, pkg)) {
        printf("Refusing to install '%s': not a valid %s package name\n", pkg, eco);
        return 1;
    }
    char rt[1024];
    int bundled = find_runtimes(rt, sizeof(rt));
    char urt[1024]; user_runtime_root(urt, sizeof(urt));
    char ubin[1200]; snprintf(ubin, sizeof(ubin), "%s/bin", urt);
    char up[1200];
    int user_node = 0, user_pip = 0, user_php = 0, user_composer = 0;
    snprintf(up, sizeof(up), "%s/node", ubin);     user_node = is_exec_file(up);
    snprintf(up, sizeof(up), "%s/pip3", ubin);     user_pip = is_exec_file(up);
    if (!user_pip) { snprintf(up, sizeof(up), "%s/python3", ubin); user_pip = is_exec_file(up); }
    snprintf(up, sizeof(up), "%s/php", ubin);      user_php = is_exec_file(up);
    snprintf(up, sizeof(up), "%s/composer", ubin); user_composer = is_exec_file(up) && user_php;
    char c[4096];
    if (strcmp(eco, "pip") == 0) {
        mkdir_p("./vendor/pip");
        const char *src;
        if (bundled) {
            snprintf(c, sizeof(c), "\"%s/python/bin/python3\" -m pip install %s --target ./vendor/pip --quiet --disable-pip-version-check", rt, pkg);
            src = "bundled Python 3.12 - no separate install needed";
        } else if (user_pip) {
            snprintf(up, sizeof(up), "%s/pip3", ubin);
            if (is_exec_file(up))
                snprintf(c, sizeof(c), "\"%s\" install %s --target ./vendor/pip --quiet --disable-pip-version-check", up, pkg);
            else
                snprintf(c, sizeof(c), "\"%s/python3\" -m pip install %s --target ./vendor/pip --quiet --disable-pip-version-check", ubin, pkg);
            src = "user runtime (~/.velo/runtimes)";
        } else {
            snprintf(c, sizeof(c), "pip3 install %s --target ./vendor/pip --quiet --disable-pip-version-check", pkg);
            src = "system Python - no bundled runtime found";
        }
        printf("Installing pip package %s (%s)...\n", pkg, src);
        int rc = system(c);
        if (rc != 0) { printf("pip install failed for %s\n", pkg); return 1; }
        printf("Installed pip:%s into ./vendor/pip\nUse it from Velo with py! and import %s\n", pkg, pkg);
        return 0;
    }
    if (strcmp(eco, "npm") == 0) {
        mkdir_p("./vendor/npm");
        const char *src;
        if (bundled) {
            snprintf(c, sizeof(c), "PATH=\"%s/node/bin:$PATH\" \"%s/node/bin/npm\" install %s --prefix ./vendor/npm --no-audit --no-fund", rt, rt, pkg);
            src = "bundled Node 24 - no separate install needed";
        } else if (user_node) {
            snprintf(c, sizeof(c), "PATH=\"%s:$PATH\" \"%s/npm\" install %s --prefix ./vendor/npm --no-audit --no-fund", ubin, ubin, pkg);
            src = "user runtime (~/.velo/runtimes)";
        } else {
            snprintf(c, sizeof(c), "npm install %s --prefix ./vendor/npm --no-audit --no-fund", pkg);
            src = "system Node - no bundled runtime found";
        }
        printf("Installing npm package %s (%s)...\n", pkg, src);
        int rc = system(c);
        if (rc != 0) { printf("npm install failed for %s\n", pkg); return 1; }
        printf("Installed npm:%s into ./vendor/npm/node_modules/%s\nUse it from Velo with js! and require('%s')\n", pkg, pkg, pkg);
        return 0;
    }
    // php / composer
    mkdir_p("./vendor/php");
    const char *src;
    if (bundled) {
        snprintf(c, sizeof(c), "COMPOSER_ALLOW_SUPERUSER=1 \"%s/php/php\" \"%s/php/composer.phar\" require %s --working-dir=./vendor/php --no-interaction --no-progress 2>&1 | tail -3", rt, rt, pkg);
        src = "bundled PHP 8.4 + Composer - no separate install needed";
    } else if (user_composer) {
        snprintf(c, sizeof(c), "COMPOSER_ALLOW_SUPERUSER=1 \"%s/php\" \"%s/composer\" require %s --working-dir=./vendor/php --no-interaction --no-progress 2>&1 | tail -3", ubin, ubin, pkg);
        src = "user runtime (~/.velo/runtimes)";
    } else {
        snprintf(c, sizeof(c), "COMPOSER_ALLOW_SUPERUSER=1 composer require %s --working-dir=./vendor/php --no-interaction --no-progress 2>&1 | tail -3", pkg);
        src = "system PHP/Composer - no bundled runtime found";
    }
    printf("Installing Composer package %s (%s)...\n", pkg, src);
    int rc = system(c);
    if (rc != 0) { printf("composer require failed for %s\n", pkg); return 1; }
    printf("Installed composer:%s into ./vendor/php/vendor\nUse it from Velo with php! and require 'vendor/php/vendor/autoload.php'\n", pkg);
    return 0;
}

/* ============ vil setup: bridge runtime check + install ============
   The bridge (js!/py!/php!) needs node, python3 and php. Velo
   SHIPS them bundled in runtimes/ next to vil, so on a full Velo
   install `vil setup` just reports all ready. But the bundle can
   be missing (a copied vil binary, a minimal checkout), and the
   system may have none of them either.
   `vil setup` checks, in order, bundled -> ~/.velo/runtimes ->
   system, and says which source each tool came from.
   `vil setup --fix` installs whatever is missing into
   ~/.velo/runtimes (never system paths, never sudo, never
   touching the shipped runtimes/ bundle). vil and the bridge
   look in ~/.velo/runtimes/bin too, so a --fix install just
   works. VELO_RUNTIME_DIR overrides ~/.velo/runtimes (tests).
   Official sources only:
     Node     https://nodejs.org/dist/v24.22.1/node-v24.22.1-<arch>.tar.xz
     Python   https://github.com/indygreg/python-build-standalone (3.12.7)
     PHP      https://dl.static-php.dev/v3/php-bin/common/ (StaticPHP)
     Composer https://getcomposer.org/download/2.11.3/composer.phar
     Termux   https://packages.termux.dev/apt/termux-main/ (.deb packages
              + their Depends, extracted into ~/.velo/runtimes/termux)
   Downloads are verified (sha256 sidecar for Node/PHP/Python, magic
   bytes + a --version run for Composer) before install, and
   --fix is idempotent: a runtime that already runs is skipped.
   On Termux nothing is ever installed on the system: the runtimes
   live inside Velo under ~/.velo/runtimes/termux, with their .so
   files found through LD_LIBRARY_PATH.
   Pinned: Node 24.22.1 (LTS), Python 3.12.7, PHP 8.4 (latest patch
   resolved live from dl.static-php.dev), Composer 2.11.3. Termux
   runtimes are unpinned (whatever the live Termux index lists). */
static void user_runtime_root(char *out, size_t sz) {
    const char *ov = getenv("VELO_RUNTIME_DIR");
    if (ov && ov[0]) { snprintf(out, sz, "%s", ov); return; }
    const char *home = getenv("HOME");
    snprintf(out, sz, "%s/.velo/runtimes", home ? home : "");
}
static void user_runtime_bin(char *out, size_t sz) {
    char root[1024]; user_runtime_root(root, sizeof(root));
    snprintf(out, sz, "%s/bin", root);
}

/* ---- Termux runtimes, inside Velo (never `pkg install`) ----
   On Termux the glibc runtimes cannot run (Bionic libc), and the user
   must never have to install anything on the system: everything lives
   inside ~/.velo/runtimes. So --fix downloads the Termux .deb
   packages (the runtime + all its Depends, resolved from the live
   Packages index) and extracts them into <root>/termux/, then
   symlinks the binaries into <root>/bin/. Nothing is installed on
   the system, and `vil setup` / the bridge find them as user runtimes.
   Termux .deb data lives under data/data/com.termux/files/usr/...,
   so extraction moves that usr/ tree up to <root>/termux/usr/.
   The extracted binaries need LD_LIBRARY_PATH pointing at
   <root>/termux/usr/lib, or the loader cannot find their .so files. */
/* <root>/termux/usr/lib, when Termux runtimes are installed there. */
static int termux_lib_dir(char *out, size_t sz) {
    char root[1024]; user_runtime_root(root, sizeof(root));
    snprintf(out, sz, "%s/termux/usr/lib", root);
    return exists_dir(out);
}
static void termux_ld_prefix(char *out, size_t sz) {
    char lib[1200];
    if (termux_lib_dir(lib, sizeof(lib))) snprintf(out, sz, "LD_LIBRARY_PATH=\"%s:$LD_LIBRARY_PATH\" ", lib);
    else out[0] = '\0';
}
static int termux_arch(char *out, size_t sz) {
    char m[64] = "";
    const char *e = getenv("VELO_TARGET");
    if (e && e[0]) snprintf(m, sizeof(m), "%s", e);
    else capture_first("uname -m 2>/dev/null", m, sizeof(m));
    if (strcmp(m, "aarch64") == 0 || strcmp(m, "arm64") == 0) { snprintf(out, sz, "aarch64"); return 1; }
    if (strcmp(m, "armv7l") == 0 || strcmp(m, "armv6l") == 0 || strcmp(m, "arm") == 0) { snprintf(out, sz, "arm"); return 1; }
    return 0;
}
#define TERMUX_MAX_PKGS 8192
typedef struct { char name[64]; char file[256]; char deps[1024]; } TermuxPkg;
static TermuxPkg tpkgs[TERMUX_MAX_PKGS];
static int tpkgs_n = 0;
static int tpkgs_loaded = 0;
static int termux_wanted[TERMUX_MAX_PKGS];
static int termux_load_index(void) {
    if (tpkgs_loaded) return tpkgs_n > 0;
    char arch[32];
    if (!termux_arch(arch, sizeof(arch))) { printf("  Termux: unsupported CPU for Termux runtimes\n"); return 0; }
    char root[1024]; user_runtime_root(root, sizeof(root));
    char cache[1200]; snprintf(cache, sizeof(cache), "%s/.cache", root);
    mkdir_p(cache);
    char idx[1400]; snprintf(idx, sizeof(idx), "%s/termux-Packages-%s.txt", cache, arch);
    struct stat st;
    int fresh = 0;
    if (stat(idx, &st) == 0 && time(NULL) - st.st_mtime < 86400) fresh = 1;
    if (!fresh) {
        char url[1024];
        snprintf(url, sizeof(url), "https://packages.termux.dev/apt/termux-main/dists/stable/main/binary-%s/Packages", arch);
        printf("  Termux: fetching package index (%s) ...\n", arch);
        if (!download_file(url, idx)) { printf("  Termux: could not fetch the package index\n"); return 0; }
    }
    char *data = read_all(idx);
    if (!data) return 0;
    tpkgs_n = 0;
    char *p = data;
    char name[64] = "", file[256] = "", deps[1024] = "";
    int in_entry = 0;
    while (*p) {
        char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        char line[1200];
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, p, len); line[len] = '\0';
        p = eol ? eol + 1 : p + len;
        if (line[0] == '\0') {
            if (in_entry && name[0] && file[0] && tpkgs_n < TERMUX_MAX_PKGS) {
                snprintf(tpkgs[tpkgs_n].name, sizeof(tpkgs[0].name), "%s", name);
                snprintf(tpkgs[tpkgs_n].file, sizeof(tpkgs[0].file), "%s", file);
                snprintf(tpkgs[tpkgs_n].deps, sizeof(tpkgs[0].deps), "%s", deps);
                tpkgs_n++;
            }
            name[0] = file[0] = deps[0] = '\0'; in_entry = 0;
            continue;
        }
        in_entry = 1;
        if (strncmp(line, "Package: ", 9) == 0) snprintf(name, sizeof(name), "%s", line + 9);
        else if (strncmp(line, "Filename: ", 10) == 0) snprintf(file, sizeof(file), "%s", line + 10);
        else if (strncmp(line, "Depends: ", 9) == 0) snprintf(deps, sizeof(deps), "%s", line + 9);
        else if ((line[0] == ' ' || line[0] == '\t') && deps[0]) {
            size_t d = strlen(deps);
            if (d + strlen(line) + 1 < sizeof(deps)) { deps[d] = ' '; strcpy(deps + d + 1, line + 1); }
        }
    }
    if (in_entry && name[0] && file[0] && tpkgs_n < TERMUX_MAX_PKGS) {
        snprintf(tpkgs[tpkgs_n].name, sizeof(tpkgs[0].name), "%s", name);
        snprintf(tpkgs[tpkgs_n].file, sizeof(tpkgs[0].file), "%s", file);
        snprintf(tpkgs[tpkgs_n].deps, sizeof(tpkgs[0].deps), "%s", deps);
        tpkgs_n++;
    }
    free(data);
    tpkgs_loaded = 1;
    return tpkgs_n > 0;
}
static int termux_find(const char *name) {
    for (int i = 0; i < tpkgs_n; i++)
        if (strcmp(tpkgs[i].name, name) == 0) return i;
    return -1;
}
/* One dependency item: first alternative, no version, no arch qualifier. */
static void termux_dep_name(const char *s, char *out, size_t sz) {
    while (*s == ' ' || *s == '\t') s++;
    size_t i = 0;
    while (*s && *s != ' ' && *s != '(' && *s != '|' && *s != ':' && i + 1 < sz) out[i++] = *s++;
    out[i] = '\0';
}
static void termux_resolve(int idx) {
    if (idx < 0 || termux_wanted[idx]) return;
    termux_wanted[idx] = 1;
    char deps[1024];
    snprintf(deps, sizeof(deps), "%s", tpkgs[idx].deps);
    char *p = deps;
    while (*p) {
        char *comma = strchr(p, ',');
        if (comma) *comma = '\0';
        char d[64];
        termux_dep_name(p, d, sizeof(d));
        if (d[0]) {
            int di = termux_find(d);
            if (di < 0) printf("  Termux: dependency '%s' of %s is not in the index, skipping\n", d, tpkgs[idx].name);
            else termux_resolve(di);
        }
        if (!comma) break;
        p = comma + 1;
    }
}
static int termux_extract(const char *deb, const char *dest) {
    char cmd[2048];
    if (have_cmd("dpkg-deb")) {
        snprintf(cmd, sizeof(cmd), "dpkg-deb -x \"%s\" \"%s\" 2>/dev/null", deb, dest);
        return system(cmd) == 0;
    }
    if (have_cmd("ar")) {
        snprintf(cmd, sizeof(cmd), "ar p \"%s\" data.tar.xz 2>/dev/null | tar --no-same-owner --strip-components=5 -xJ -C \"%s\" 2>/dev/null", deb, dest);
        if (system(cmd) == 0) return 1;
        snprintf(cmd, sizeof(cmd), "ar p \"%s\" data.tar.gz 2>/dev/null | tar --no-same-owner --strip-components=5 -xz -C \"%s\" 2>/dev/null", deb, dest);
        return system(cmd) == 0;
    }
    printf("  Termux: need dpkg-deb (or ar) to extract .deb files\n");
    return 0;
}
/* Download + extract the Termux packages for one runtime (roots),
   then symlink `bins` (link name -> target under termux/usr/bin)
   into <root>/bin. Returns 1 when `check_bin` runs and prints a version. */
static int termux_install(const char *label, const char *roots[], int nroots,
                          const char *bins[][2], int nbins, const char *check_bin) {
    if (!termux_load_index()) return 0;
    char root[1024]; user_runtime_root(root, sizeof(root));
    char tdir[1200]; snprintf(tdir, sizeof(tdir), "%s/termux", root);
    char cache[1200]; snprintf(cache, sizeof(cache), "%s/.cache/termux", root);
    mkdir_p(cache); mkdir_p(tdir);
    memset(termux_wanted, 0, sizeof(termux_wanted));
    for (int i = 0; i < nroots; i++) {
        int idx = termux_find(roots[i]);
        if (idx < 0) { printf("  %s: package '%s' is not in the Termux index\n", label, roots[i]); return 0; }
        termux_resolve(idx);
    }
    int count = 0;
    for (int i = 0; i < tpkgs_n; i++) if (termux_wanted[i]) count++;
    printf("  %s: Termux runtimes live inside Velo - fetching %d package(s) ...\n", label, count);
    /* Record of already-extracted .debs, so shared dependencies are
       downloaded once even when node, python and php all need them. */
    char rec[1400]; snprintf(rec, sizeof(rec), "%s/.extracted", tdir);
    char *recdata = read_all(rec);
    for (int i = 0; i < tpkgs_n; i++) {
        if (!termux_wanted[i]) continue;
        const char *base = strrchr(tpkgs[i].file, '/');
        base = base ? base + 1 : tpkgs[i].file;
        if (recdata && strstr(recdata, base)) continue; /* already in the tree */
        char deb[1400]; snprintf(deb, sizeof(deb), "%s/%s", cache, base);
        if (!exists_file(deb)) {
            char url[1200];
            snprintf(url, sizeof(url), "https://packages.termux.dev/apt/termux-main/%s", tpkgs[i].file);
            if (!download_file(url, deb)) { printf("  %s: download failed for %s\n", label, tpkgs[i].name); if (recdata) free(recdata); return 0; }
        }
        char tmp[1400]; snprintf(tmp, sizeof(tmp), "%s/.extract-%s", cache, tpkgs[i].name);
        char cmd[2048];
        snprintf(cmd, sizeof(cmd), "rm -rf \"%s\" && mkdir -p \"%s\"", tmp, tmp);
        system(cmd);
        if (!termux_extract(deb, tmp)) { printf("  %s: extract failed for %s\n", label, tpkgs[i].name); return 0; }
        snprintf(cmd, sizeof(cmd), "cp -a \"%s/data/data/com.termux/files/.\" \"%s/\" 2>/dev/null; cp -a \"%s/usr/.\" \"%s/usr/\" 2>/dev/null; rm -rf \"%s\"", tmp, tdir, tmp, tdir, tmp);
        system(cmd);
        remove(deb); /* extracted - the .deb is 47 MB of dead weight on a phone */
        FILE *rf = fopen(rec, "a");
        if (rf) { fprintf(rf, "%s\n", base); fclose(rf); }
    }
    if (recdata) free(recdata);
    char ubin[1024]; user_runtime_bin(ubin, sizeof(ubin));
    mkdir_p(ubin);
    for (int i = 0; i < nbins; i++) {
        char src[1400], dst[1400], cmd[3000];
        snprintf(src, sizeof(src), "../termux/usr/bin/%s", bins[i][1]);
        snprintf(dst, sizeof(dst), "%s/%s", ubin, bins[i][0]);
        snprintf(cmd, sizeof(cmd), "ln -sf \"%s\" \"%s\"", src, dst);
        system(cmd);
    }
    char ld[1400]; termux_ld_prefix(ld, sizeof(ld));
    char cmd[2048], v[256];
    snprintf(cmd, sizeof(cmd), "%s\"%s/%s\" --version 2>/dev/null", ld, ubin, check_bin);
    if (capture_first(cmd, v, sizeof(v)) && v[0]) { printf("  %s: installed %s (Termux, inside Velo)\n", label, v); return 1; }
    printf("  %s: installed but '%s/%s --version' does not work\n", label, ubin, check_bin);
    return 0;
}
static int is_exec_file(const char *p) { return access(p, X_OK) == 0; }
/* First line of a command's stdout, trailing whitespace trimmed.
   Returns 1 only if the command exited 0 and printed a line. */
static int capture_first(const char *cmd, char *out, size_t sz) {
    FILE *p = popen(cmd, "r");
    if (!p) return 0;
    int ok = 0;
    if (fgets(out, (int)sz, p)) {
        size_t n = strlen(out);
        while (n > 0 && (out[n-1]=='\n' || out[n-1]=='\r' || out[n-1]==' ' || out[n-1]=='\t')) out[--n]='\0';
        ok = 1;
    } else out[0] = '\0';
    int rc = pclose(p);
    return ok && rc == 0;
}
/* "PHP 8.4.1 (cli) ..." -> "PHP 8.4.1"; "Composer version 2.11.3 ..." -> "2.11.3" */
static void short_ver(const char *full, const char *tool, char *out, size_t sz) {
    if (strcmp(tool, "composer") == 0) {
        char a[64], b[64], c[64];
        if (sscanf(full, "%63s %63s %63s", a, b, c) == 3) { snprintf(out, sz, "%s", c); return; }
    }
    char a[64], b[64];
    int n = sscanf(full, "%63s %63s", a, b);
    if (n == 2) snprintf(out, sz, "%s %s", a, b);
    else if (n == 1) snprintf(out, sz, "%s", a);
    else snprintf(out, sz, "%.63s", full);
}
typedef struct { char name[16]; char status[16]; char version[64]; char source[16]; char location[512]; int ready; } ToolInfo;
static void tool_missing(ToolInfo *t, const char *name) {
    snprintf(t->name, sizeof(t->name), "%s", name);
    strcpy(t->status, "missing");
    strcpy(t->version, "-");
    strcpy(t->source, "-");
    strcpy(t->location, "-");
    t->ready = 0;
}
/* Try "<cmdline> <ver_arg>" (stdout only). On success fill t. */
static int tool_try(ToolInfo *t, const char *cmdline, const char *ver_arg, const char *source, const char *location) {
    char cmd[2048], ver[256];
    snprintf(cmd, sizeof(cmd), "%s %s 2>/dev/null", cmdline, ver_arg);
    if (!capture_first(cmd, ver, sizeof(ver))) return 0;
    short_ver(ver, t->name, t->version, sizeof(t->version));
    snprintf(t->source, sizeof(t->source), "%s", source);
    snprintf(t->location, sizeof(t->location), "%s", location);
    strcpy(t->status, "ready");
    t->ready = 1;
    return 1;
}
/* One tool, three sources in order: bundled, user, system. */
static void probe_simple(ToolInfo *t, const char *name, const char *bundled_rel, const char *user_name) {
    snprintf(t->name, sizeof(t->name), "%s", name);
    char rt[1024]; int bundled = find_runtimes(rt, sizeof(rt));
    char ubin[1024]; user_runtime_bin(ubin, sizeof(ubin));
    char p[1200], cmd[1600], pp[1400];
    if (bundled && bundled_rel) {
        snprintf(p, sizeof(p), "%s/%s", rt, bundled_rel);
        if (is_exec_file(p)) {
            snprintf(cmd, sizeof(cmd), "\"%s\"", p);
            if (tool_try(t, cmd, "--version", "bundled", p)) return;
        }
    }
    snprintf(p, sizeof(p), "%s/%s", ubin, user_name);
    if (is_exec_file(p)) {
        /* PATH prefix so a user tool that execs a sibling (npm
           needs node, composer needs php) finds the user one */
        snprintf(pp, sizeof(pp), "PATH=\"%s:$PATH\" ", ubin);
        snprintf(cmd, sizeof(cmd), "%s\"%s\"", pp, p);
        if (tool_try(t, cmd, "--version", "user", p)) return;
    }
    char loc[512];
    snprintf(cmd, sizeof(cmd), "command -v %s 2>/dev/null", name);
    if (capture_first(cmd, loc, sizeof(loc))) {
        if (tool_try(t, name, "--version", "system", loc)) return;
    }
    tool_missing(t, name);
}
static void probe_node(ToolInfo *t)    { probe_simple(t, "node", "node/bin/node", "node"); }
static void probe_npm(ToolInfo *t)     { probe_simple(t, "npm", "node/bin/npm", "npm"); }
static void probe_python(ToolInfo *t)  { probe_simple(t, "python3", "python/bin/python3", "python3"); }
static void probe_php(ToolInfo *t)     { probe_simple(t, "php", "php/php", "php"); }
static void probe_pip(ToolInfo *t) {
    snprintf(t->name, sizeof(t->name), "pip");
    char rt[1024]; int bundled = find_runtimes(rt, sizeof(rt));
    char ubin[1024]; user_runtime_bin(ubin, sizeof(ubin));
    char p[1200], cmd[1600], pp[1400];
    if (bundled) {
        snprintf(p, sizeof(p), "%s/python/bin/pip3", rt);
        if (is_exec_file(p)) {
            snprintf(cmd, sizeof(cmd), "\"%s\"", p);
            if (tool_try(t, cmd, "--version", "bundled", p)) return;
        }
        snprintf(p, sizeof(p), "%s/python/bin/python3", rt);
        if (is_exec_file(p)) {
            snprintf(cmd, sizeof(cmd), "\"%s\" -m pip", p);
            if (tool_try(t, cmd, "--version", "bundled", p)) return;
        }
    }
    snprintf(pp, sizeof(pp), "PATH=\"%s:$PATH\" ", ubin);
    snprintf(p, sizeof(p), "%s/pip3", ubin);
    if (is_exec_file(p)) {
        snprintf(cmd, sizeof(cmd), "%s\"%s\"", pp, p);
        if (tool_try(t, cmd, "--version", "user", p)) return;
    }
    snprintf(p, sizeof(p), "%s/python3", ubin);
    if (is_exec_file(p)) {
        snprintf(cmd, sizeof(cmd), "%s\"%s\" -m pip", pp, p);
        if (tool_try(t, cmd, "--version", "user", p)) return;
    }
    char loc[512], loc2[600];
    if (capture_first("command -v pip3 2>/dev/null", loc, sizeof(loc))) {
        if (tool_try(t, "pip3", "--version", "system", loc)) return;
    }
    if (capture_first("command -v python3 2>/dev/null", loc, sizeof(loc))) {
        snprintf(loc2, sizeof(loc2), "%s (python3 -m pip)", loc);
        if (tool_try(t, "python3 -m pip", "--version", "system", loc2)) return;
    }
    tool_missing(t, "pip");
}
static void probe_composer(ToolInfo *t) {
    snprintf(t->name, sizeof(t->name), "composer");
    char rt[1024]; int bundled = find_runtimes(rt, sizeof(rt));
    char ubin[1024]; user_runtime_bin(ubin, sizeof(ubin));
    char p[1200], php[1200], cmd[2400], pp[1400];
    if (bundled) {
        snprintf(p, sizeof(p), "%s/php/composer.phar", rt);
        snprintf(php, sizeof(php), "%s/php/php", rt);
        if (exists_file(p) && is_exec_file(php)) {
            snprintf(cmd, sizeof(cmd), "\"%s\" \"%s\"", php, p);
            if (tool_try(t, cmd, "--version", "bundled", p)) return;
        }
    }
    snprintf(pp, sizeof(pp), "PATH=\"%s:$PATH\" ", ubin);
    snprintf(p, sizeof(p), "%s/composer", ubin);
    if (is_exec_file(p)) {
        snprintf(cmd, sizeof(cmd), "%s\"%s\"", pp, p);
        if (tool_try(t, cmd, "--version", "user", p)) return;
    }
    char loc[512];
    if (capture_first("command -v composer 2>/dev/null", loc, sizeof(loc))) {
        if (tool_try(t, "composer", "--version", "system", loc)) return;
    }
    tool_missing(t, "composer");
}
static void probe_all(ToolInfo t[6]) {
    probe_node(&t[0]); probe_npm(&t[1]); probe_python(&t[2]);
    probe_pip(&t[3]); probe_php(&t[4]); probe_composer(&t[5]);
}
static void print_table(ToolInfo t[6]) {
    printf("Velo bridge runtimes (bundled -> ~/.velo/runtimes -> system)\n");
    printf("  %-9s %-8s %-14s %-8s %s\n", "tool", "status", "version", "source", "location");
    for (int i = 0; i < 6; i++)
        printf("  %-9s %-8s %-14s %-8s %s\n", t[i].name, t[i].status, t[i].version, t[i].source, t[i].location);
}
static int count_missing(ToolInfo t[6]) { int n = 0; for (int i = 0; i < 6; i++) if (!t[i].ready) n++; return n; }
static int have_cmd(const char *c) {
    char cmd[256]; snprintf(cmd, sizeof(cmd), "command -v %s >/dev/null 2>&1", c);
    return system(cmd) == 0;
}
static int download_file(const char *url, const char *dest) {
    char cmd[2048];
    if (have_cmd("curl"))
        snprintf(cmd, sizeof(cmd), "curl -fsSL --retry 2 -o \"%s\" \"%s\"", dest, url);
    else if (have_cmd("wget"))
        snprintf(cmd, sizeof(cmd), "wget -q -O \"%s\" \"%s\"", dest, url);
    else { printf("  need curl or wget to download; neither is installed\n"); return 0; }
    return system(cmd) == 0 && exists_file(dest);
}
static int file_magic(const char *path, const unsigned char *magic, size_t n) {
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    unsigned char buf[8]; size_t r = fread(buf, 1, n, f); fclose(f);
    return r == n && memcmp(buf, magic, n) == 0;
}
/* <dir>/<file>.sha256 holds "<hash>  <file>"; verify it in dir. */
static int verify_sha256_sidecar(const char *dir, const char *file) {
    char cmd[2048];
    snprintf(cmd, sizeof(cmd), "cd \"%s\" && sha256sum -c \"%s.sha256\" >/dev/null 2>&1", dir, file);
    return system(cmd) == 0;
}
static int detect_arch(char *node_arch, size_t nsz, char *php_arch, size_t psz) {
    char m[64] = "", s[64] = "";
    // VELO_TARGET overrides the machine (arm64/aarch64/x86_64) - for tests.
    const char *e = getenv("VELO_TARGET");
    if (e && e[0]) snprintf(m, sizeof(m), "%s", e);
    else capture_first("uname -m 2>/dev/null", m, sizeof(m));
    capture_first("uname -s 2>/dev/null", s, sizeof(s));
    if (strcmp(s, "Linux") == 0) {
        if (strcmp(m, "x86_64") == 0 || strcmp(m, "amd64") == 0) { snprintf(node_arch, nsz, "linux-x64"); snprintf(php_arch, psz, "linux-x86_64"); return 1; }
        if (strcmp(m, "aarch64") == 0 || strcmp(m, "arm64") == 0) { snprintf(node_arch, nsz, "linux-arm64"); snprintf(php_arch, psz, "linux-aarch64"); return 1; }
    }
    if (strcmp(s, "Darwin") == 0) {
        if (strcmp(m, "x86_64") == 0) { snprintf(node_arch, nsz, "darwin-x64"); snprintf(php_arch, psz, "macos-x86_64"); return 1; }
        if (strcmp(m, "arm64") == 0) { snprintf(node_arch, nsz, "darwin-arm64"); snprintf(php_arch, psz, "macos-aarch64"); return 1; }
    }
    return 0;
}
static int fix_node(void) {
    if (is_termux()) {
        /* node and npm are separate Termux packages - a partial
           install can have one without the other, so check all three. */
        char ubin[1024]; user_runtime_bin(ubin, sizeof(ubin));
        const char *need[] = {"node", "npm", "npx"};
        int have = 1;
        for (int i = 0; i < 3; i++) {
            char q[1200]; snprintf(q, sizeof(q), "%s/%s", ubin, need[i]);
            if (!is_exec_file(q)) { have = 0; break; }
        }
        if (have) { printf("  node: already installed in ~/.velo/runtimes, skipping\n"); return 1; }
        const char *roots[] = {"nodejs", "npm"};
        const char *bins[][2] = {{"node", "node"}, {"npm", "npm"}, {"npx", "npx"}};
        return termux_install("node", roots, 2, bins, 3, "node");
    }
    char ubin[1024]; user_runtime_bin(ubin, sizeof(ubin));
    char p[1200];
    snprintf(p, sizeof(p), "%s/node", ubin);
    if (is_exec_file(p)) { printf("  node: already installed in ~/.velo/runtimes, skipping\n"); return 1; }
    char narch[32], parch[32];
    if (!detect_arch(narch, sizeof(narch), parch, sizeof(parch))) {
        printf("  node: unsupported platform - install Node by hand from https://nodejs.org\n");
        return 0;
    }
    const char *ver = "24.22.1";
    char root[1024]; user_runtime_root(root, sizeof(root));
    char cache[1200]; snprintf(cache, sizeof(cache), "%s/.cache", root);
    mkdir_p(cache); mkdir_p(ubin);
    char dir[1200], tar[128];
    snprintf(dir, sizeof(dir), "%s/node-v%s-%s", root, ver, narch);
    snprintf(tar, sizeof(tar), "node-v%s-%s.tar.xz", ver, narch);
    char tarpath[1400]; snprintf(tarpath, sizeof(tarpath), "%s/%s", cache, tar);
    if (!exists_dir(dir)) {
        char url[1024];
        snprintf(url, sizeof(url), "https://nodejs.org/dist/v%s/%s", ver, tar);
        printf("  node: downloading %s ...\n", url);
        if (!download_file(url, tarpath)) { printf("  node: download failed\n"); return 0; }
        static const unsigned char xzmagic[6] = {0xFD,'7','z','X','Z',0x00};
        if (!file_magic(tarpath, xzmagic, 6)) { printf("  node: download is not a real xz file, refusing to install\n"); return 0; }
        char sums[1400]; snprintf(sums, sizeof(sums), "%s/SHASUMS256.txt", cache);
        char sums_url[1024]; snprintf(sums_url, sizeof(sums_url), "https://nodejs.org/dist/v%s/SHASUMS256.txt", ver);
        if (!download_file(sums_url, sums)) { printf("  node: could not fetch checksums, refusing to install\n"); return 0; }
        char cmd[2048];
        snprintf(cmd, sizeof(cmd), "cd \"%s\" && grep -F \" %s\" SHASUMS256.txt > \"%s.sha256\" && sha256sum -c \"%s.sha256\" >/dev/null 2>&1", cache, tar, tar, tar);
        if (system(cmd) != 0) { printf("  node: sha256 check FAILED, refusing to install\n"); return 0; }
        printf("  node: sha256 ok, extracting ...\n");
        if (!have_cmd("xz")) { printf("  node: need the 'xz' tool to extract the tarball (xz-utils package)\n"); return 0; }
        snprintf(cmd, sizeof(cmd), "tar --no-same-owner -xJf \"%s\" -C \"%s\"", tarpath, root);
        if (system(cmd) != 0 || !exists_dir(dir)) { printf("  node: extract failed\n"); return 0; }
    }
    const char *tools[3] = {"node", "npm", "npx"};
    for (int i = 0; i < 3; i++) {
        char src[1400], dst[1400], cmd[3000];
        snprintf(src, sizeof(src), "%s/bin/%s", dir, tools[i]);
        snprintf(dst, sizeof(dst), "%s/%s", ubin, tools[i]);
        snprintf(cmd, sizeof(cmd), "ln -sf \"%s\" \"%s\"", src, dst);
        system(cmd);
    }
    char v[128], cmd[1600];
    snprintf(cmd, sizeof(cmd), "\"%s/node\" --version 2>/dev/null", ubin);
    if (capture_first(cmd, v, sizeof(v)) && v[0] == 'v') { printf("  node: installed %s\n", v); return 1; }
    printf("  node: installed but '%s/node --version' does not work\n", ubin);
    return 0;
}
static int fix_php(void) {
    if (is_termux()) {
        const char *roots[] = {"php"};
        const char *bins[][2] = {{"php", "php"}};
        return termux_install("php", roots, 1, bins, 1, "php");
    }
    char ubin[1024]; user_runtime_bin(ubin, sizeof(ubin));
    char p[1200];
    snprintf(p, sizeof(p), "%s/php", ubin);
    if (is_exec_file(p)) { printf("  php: already installed in ~/.velo/runtimes, skipping\n"); return 1; }
    char narch[32], parch[32];
    if (!detect_arch(narch, sizeof(narch), parch, sizeof(parch))) {
        printf("  php: unsupported platform - install PHP by hand from https://static-php.dev\n");
        return 0;
    }
    (void)narch;
    char root[1024]; user_runtime_root(root, sizeof(root));
    char cache[1200]; snprintf(cache, sizeof(cache), "%s/.cache", root);
    mkdir_p(cache); mkdir_p(ubin);
    char vjson[1400]; snprintf(vjson, sizeof(vjson), "%s/php-versions.json", cache);
    if (!download_file("https://dl.static-php.dev/v3/php-bin/common/versions.json", vjson)) {
        printf("  php: could not reach dl.static-php.dev\n"); return 0;
    }
    char *j = read_all(vjson);
    char ver[32] = "";
    if (j) {
        const char *q = strstr(j, "\"8.4\": \"");
        if (q) { q += strlen("\"8.4\": \""); size_t i = 0; while (*q && *q != '"' && i + 1 < sizeof(ver)) ver[i++] = *q++; ver[i] = '\0'; }
        free(j);
    }
    if (!ver[0]) { printf("  php: could not read the current 8.4 version\n"); return 0; }
    printf("  php: current 8.4 is %s, downloading ...\n", ver);
    char file[128] = "", fpath[1400] = "";
    for (int rev = 0; rev <= 3 && !file[0]; rev++) {
        if (rev == 0) snprintf(file, sizeof(file), "php-%s-cli-%s.tar.gz", ver, parch);
        else snprintf(file, sizeof(file), "php-%s-%d-cli-%s.tar.gz", ver, rev, parch);
        snprintf(fpath, sizeof(fpath), "%s/%s", cache, file);
        char url[1024];
        snprintf(url, sizeof(url), "https://dl.static-php.dev/v3/php-bin/common/%s", file);
        if (!download_file(url, fpath)) { file[0] = '\0'; continue; }
        static const unsigned char gzmagic[2] = {0x1F, 0x8B};
        if (!file_magic(fpath, gzmagic, 2)) { printf("  php: %s is not a real gzip file\n", file); file[0] = '\0'; continue; }
        char shaurl[1100];
        snprintf(shaurl, sizeof(shaurl), "https://dl.static-php.dev/v3/php-bin/common/%s.sha256", file);
        char shapath[1500]; snprintf(shapath, sizeof(shapath), "%s.sha256", fpath);
        if (!download_file(shaurl, shapath) || !verify_sha256_sidecar(cache, file)) {
            printf("  php: sha256 check failed for %s, refusing to install\n", file);
            file[0] = '\0'; continue;
        }
    }
    if (!file[0]) { printf("  php: no usable 8.4 build found for %s\n", parch); return 0; }
    printf("  php: sha256 ok, extracting ...\n");
    if (!have_cmd("gzip")) { printf("  php: need the 'gzip' tool to extract the tarball (gzip package)\n"); return 0; }
    char ext[1400]; snprintf(ext, sizeof(ext), "%s/php-extract", cache);
    char cmd[2048];
    snprintf(cmd, sizeof(cmd), "rm -rf \"%s\" && mkdir -p \"%s\" && tar --no-same-owner -xzf \"%s\" -C \"%s\"", ext, ext, fpath, ext);
    if (system(cmd) != 0) { printf("  php: extract failed\n"); return 0; }
    char src[1500]; snprintf(src, sizeof(src), "%s/php", ext);
    snprintf(cmd, sizeof(cmd), "cp \"%s\" \"%s/php\" && chmod +x \"%s/php\"", src, ubin, ubin);
    if (system(cmd) != 0 || !is_exec_file(p)) { printf("  php: install failed\n"); return 0; }
    char v[128];
    snprintf(cmd, sizeof(cmd), "\"%s/php\" --version 2>/dev/null", ubin);
    if (capture_first(cmd, v, sizeof(v)) && strstr(v, "PHP 8.")) { printf("  php: installed %s\n", v); return 1; }
    printf("  php: installed but '%s/php --version' does not work\n", ubin);
    return 0;
}
static int fix_composer(void) {
    // composer.phar is pure PHP, so it runs on Termux's PHP too - only
    // refuse when PHP itself is still missing there.
    if (is_termux()) {
        ToolInfo php; probe_php(&php);
        if (!php.ready) { printf("  composer: needs PHP first (Termux PHP comes from vil, inside Velo)\n"); return 0; }
    }
    char ubin[1024]; user_runtime_bin(ubin, sizeof(ubin));
    char p[1200];
    snprintf(p, sizeof(p), "%s/composer", ubin);
    if (is_exec_file(p)) { printf("  composer: already installed in ~/.velo/runtimes, skipping\n"); return 1; }
    ToolInfo php; probe_php(&php);
    if (!php.ready) { printf("  composer: needs PHP first, and PHP is still missing - fix PHP, then re-run setup --fix\n"); return 0; }
    mkdir_p(ubin);
    const char *ver = "2.11.3";
    char url[1024];
    snprintf(url, sizeof(url), "https://getcomposer.org/download/%s/composer.phar", ver);
    printf("  composer: downloading %s ...\n", url);
    if (!download_file(url, p)) { printf("  composer: download failed\n"); return 0; }
    FILE *f = fopen(p, "rb");
    char head[32] = "";
    if (f) { size_t n = fread(head, 1, sizeof(head) - 1, f); head[n] = '\0'; fclose(f); }
    if (strncmp(head, "#!", 2) != 0 && strncmp(head, "<?php", 5) != 0) {
        printf("  composer: download is not a real phar, refusing to install\n");
        remove(p);
        return 0;
    }
    char cmd[2048];
    snprintf(cmd, sizeof(cmd), "chmod +x \"%s\"", p);
    system(cmd);
    snprintf(cmd, sizeof(cmd), "PATH=\"%s:$PATH\" \"%s\" --version 2>/dev/null", ubin, p);
    char v[128];
    if (capture_first(cmd, v, sizeof(v)) && strstr(v, "Composer")) { printf("  composer: installed %s\n", v); return 1; }
    printf("  composer: installed but '%s --version' does not work\n", p);
    return 0;
}
/* Python CAN be installed by vil: python-build-standalone is a real
   portable Python, and it is exactly what the bundled runtime is.
   The old claim "Python has no portable binary" was wrong. */
static int fix_python(void) {
    char ubin[1024]; user_runtime_bin(ubin, sizeof(ubin));
    char root[1024]; user_runtime_root(root, sizeof(root));
    char p[1200];
    snprintf(p, sizeof(p), "%s/python3", ubin);
    if (is_exec_file(p)) { printf("  python3: already installed in ~/.velo/runtimes, skipping\n"); return 1; }
    if (is_termux()) {
        const char *roots[] = {"python"};
        const char *bins[][2] = {{"python3", "python3"}, {"python", "python"}};
        return termux_install("python3", roots, 1, bins, 2, "python3");
    }
    char narch[32], parch[32];
    const char *pyarch = NULL;
    if (detect_arch(narch, sizeof(narch), parch, sizeof(parch))) {
        if (strcmp(narch, "linux-x64") == 0) pyarch = "x86_64-unknown-linux-gnu";
        else if (strcmp(narch, "linux-arm64") == 0) pyarch = "aarch64-unknown-linux-gnu";
        else if (strcmp(narch, "darwin-x64") == 0) pyarch = "x86_64-apple-darwin";
        else if (strcmp(narch, "darwin-arm64") == 0) pyarch = "aarch64-apple-darwin";
    }
    if (!pyarch) { printf("  python3: unsupported platform - install Python by hand\n"); return 0; }
    char file[128];
    snprintf(file, sizeof(file), "cpython-3.12.7%%2B20241016-%s-install_only.tar.gz", pyarch);
    char cache[1200]; snprintf(cache, sizeof(cache), "%s/.cache", root);
    mkdir_p(cache);
    char fpath[1500]; snprintf(fpath, sizeof(fpath), "%s/%s", cache, file);
    char url[1200];
    snprintf(url, sizeof(url), "https://github.com/indygreg/python-build-standalone/releases/download/20241016/%s", file);
    printf("  python3: downloading Python 3.12.7 (python-build-standalone, ~67 MB) ...\n");
    if (!download_file(url, fpath)) { printf("  python3: download failed\n"); return 0; }
    char shaurl[1300]; snprintf(shaurl, sizeof(shaurl), "%s.sha256", url);
    char shapath[1600]; snprintf(shapath, sizeof(shapath), "%s.sha256", fpath);
    if (!download_file(shaurl, shapath)) { printf("  python3: could not fetch checksum, refusing to install\n"); return 0; }
    char *want = read_all(shapath);
    char got[128] = "";
    char cmd[2048];
    snprintf(cmd, sizeof(cmd), "sha256sum \"%s\" 2>/dev/null | cut -d' ' -f1", fpath);
    if (!want || !capture_first(cmd, got, sizeof(got)) || strncmp(want, got, 64) != 0) {
        printf("  python3: sha256 check failed, refusing to install\n");
        if (want) free(want);
        return 0;
    }
    free(want);
    printf("  python3: sha256 ok, extracting ...\n");
    if (!have_cmd("gzip")) { printf("  python3: need the 'gzip' tool to extract the tarball (gzip package)\n"); return 0; }
    char ext[1400]; snprintf(ext, sizeof(ext), "%s/python-extract", cache);
    snprintf(cmd, sizeof(cmd), "rm -rf \"%s\" && mkdir -p \"%s\" && tar --no-same-owner -xzf \"%s\" -C \"%s\"", ext, ext, fpath, ext);
    if (system(cmd) != 0) { printf("  python3: extract failed\n"); return 0; }
    char dst[1400]; snprintf(dst, sizeof(dst), "%s/python", root);
    snprintf(cmd, sizeof(cmd), "rm -rf \"%s\" && mkdir -p \"%s\" && mv \"%s/python\" \"%s\"", dst, root, ext, dst);
    if (system(cmd) != 0) { printf("  python3: install failed\n"); return 0; }
    mkdir_p(ubin);
    snprintf(cmd, sizeof(cmd), "ln -sf \"../python/bin/python3\" \"%s/python3\" && ln -sf \"../python/bin/pip3\" \"%s/pip3\"", ubin, ubin);
    system(cmd);
    char v[128];
    snprintf(cmd, sizeof(cmd), "\"%s/python3\" --version 2>/dev/null", ubin);
    if (capture_first(cmd, v, sizeof(v)) && strstr(v, "Python 3.")) { printf("  python3: installed %s\n", v); return 1; }
    printf("  python3: installed but '%s/python3 --version' does not work\n", ubin);
    return 0;
}
static void python_install_hint(void) {
    char *r = read_all("/etc/os-release");
    char osrel[1024] = "";
    if (r) { snprintf(osrel, sizeof(osrel), "%s", r); free(r); }
    char s[64] = "";
    capture_first("uname -s 2>/dev/null", s, sizeof(s));
    printf("  Python has no portable binary, so Velo cannot install it for you.\n");
    if (strcmp(s, "Darwin") == 0) {
        printf("  Install it with:  brew install python3\n");
    } else if (strstr(osrel, "ID=ubuntu") || strstr(osrel, "ID=debian") || strstr(osrel, "ID_LIKE=debian") || strstr(osrel, "debian")) {
        printf("  Install it with:  sudo apt update && sudo apt install -y python3 python3-pip\n");
    } else if (have_cmd("dnf")) {
        printf("  Install it with:  sudo dnf install -y python3 python3-pip\n");
    } else if (have_cmd("pacman")) {
        printf("  Install it with:  sudo pacman -S python python-pip\n");
    } else if (have_cmd("brew")) {
        printf("  Install it with:  brew install python3\n");
    } else if (have_cmd("choco")) {
        printf("  Install it with:  choco install python\n");
    } else {
        printf("  Install it with your OS package manager, e.g.:\n");
        printf("    Ubuntu/Debian:  sudo apt install -y python3 python3-pip\n");
        printf("    macOS:          brew install python3\n");
        printf("    Windows:        choco install python\n");
    }
    printf("  Then run `vil setup --fix` again.\n");
}
static void link_user_pip3(const char *ubin) {
    const char *home = getenv("HOME");
    char src[1200], cmd[2048];
    snprintf(src, sizeof(src), "%s/.local/bin/pip3", home ? home : "");
    if (is_exec_file(src)) {
        snprintf(cmd, sizeof(cmd), "ln -sf \"%s\" \"%s/pip3\"", src, ubin);
        system(cmd);
    }
}
static int fix_pip(void) {
    ToolInfo py; probe_python(&py);
    if (!py.ready) { printf("  pip: needs Python first\n"); return 0; }
    char ubin[1024]; user_runtime_bin(ubin, sizeof(ubin));
    mkdir_p(ubin);
    printf("  pip: running %s -m ensurepip --user ...\n", py.location);
    char cmd[2048], log[256];
    snprintf(log, sizeof(log), "/tmp/vil-ensurepip-%d.log", (int)getpid());
    snprintf(cmd, sizeof(cmd), "\"%s\" -m ensurepip --user --default-pip >\"%s\" 2>&1", py.location, log);
    system(cmd);
    /* Debian/Ubuntu disables ensurepip for the system python on
       purpose - no retry will help there, apt is the answer. */
    char *lg = read_all(log);
    if (lg && strstr(lg, "ensurepip is disabled")) {
        printf("  pip: ensurepip is disabled for the system Python on Debian/Ubuntu.\n");
        free(lg); remove(log);
        python_install_hint();
        return 0;
    }
    if (lg) free(lg);
    remove(log);
    char v[256];
    snprintf(cmd, sizeof(cmd), "\"%s\" -m pip --version 2>/dev/null", py.location);
    if (capture_first(cmd, v, sizeof(v))) {
        link_user_pip3(ubin);
        printf("  pip: installed (%s)\n", v);
        return 1;
    }
    /* --user installs into ~/.local, which a venv python ignores;
       try installing into that python itself instead (works when
       it is user-owned, e.g. a venv) */
    printf("  pip: --user did not take, trying ensurepip into that Python itself ...\n");
    snprintf(cmd, sizeof(cmd), "\"%s\" -m ensurepip --default-pip 2>&1 | tail -2", py.location);
    system(cmd);
    snprintf(cmd, sizeof(cmd), "\"%s\" -m pip --version 2>/dev/null", py.location);
    if (capture_first(cmd, v, sizeof(v))) {
        link_user_pip3(ubin);
        printf("  pip: installed (%s)\n", v);
        return 1;
    }
    printf("  pip: ensurepip failed - install pip with your OS package manager\n");
    python_install_hint();
    return 0;
}
static int cmd_setup(int fix) {
    ToolInfo t[6];
    probe_all(t);
    print_table(t);
    int missing = count_missing(t);
    if (!missing) {
        printf("All bridge runtimes ready.\n");
        return 0;
    }
    if (!fix) {
        printf("%d tool(s) missing. Run `vil setup --fix` to install them into ~/.velo/runtimes\n", missing);
        return 1;
    }
    printf("Installing missing runtimes into ~/.velo/runtimes (official sources only, no sudo)...\n");
    if (is_termux()) {
        /* On Termux a system runtime must never be the answer: Velo
           brings its own, inside ~/.velo/runtimes. So --fix installs
           Velo's copy even when a system one exists (the fix itself
           skips when the Velo copy already runs). */
        if (strcmp(t[0].source, "user") != 0 || strcmp(t[1].source, "user") != 0) fix_node();
        if (strcmp(t[2].source, "user") != 0) fix_python();
        else if (strcmp(t[3].source, "user") != 0) fix_pip();
        if (strcmp(t[4].source, "user") != 0) fix_php();
        if (strcmp(t[5].source, "user") != 0) fix_composer();
    } else {
        if (!t[0].ready || !t[1].ready) fix_node();
        if (!t[2].ready) fix_python();
        else if (!t[3].ready) fix_pip();
        if (!t[4].ready) fix_php();
        if (!t[5].ready) fix_composer();
    }
    printf("\nAfter --fix:\n");
    probe_all(t);
    print_table(t);
    missing = count_missing(t);
    if (!missing) {
        char ubin[1024]; user_runtime_bin(ubin, sizeof(ubin));
        printf("All bridge runtimes ready.\n");
        printf("vil and the bridge use %s automatically.\n", ubin);
        printf("For your own shell too, add:  export PATH=\"%s:$PATH\"\n", ubin);
        return 0;
    }
    printf("%d tool(s) still missing - see above.\n", missing);
    return 1;
}

int main(int argc, char **argv) {
    /* Termux runtimes live in ~/.velo/runtimes/termux/usr/lib. Every
       child vil spawns (probes, installers, pip/npm/composer) inherits
       this, so Termux binaries find their .so files. Empty elsewhere. */
    {
        char lib[1200];
        if (termux_lib_dir(lib, sizeof(lib))) {
            const char *old = getenv("LD_LIBRARY_PATH");
            char val[1400];
            if (old && old[0]) snprintf(val, sizeof(val), "%s:%s", lib, old);
            else snprintf(val, sizeof(val), "%s", lib);
            setenv("LD_LIBRARY_PATH", val, 1);
        }
    }
    if (argc < 2) { usage(); return 1; }
    const char *cmd = argv[1];
    // New syntax, Yousuf's order: vil pip install fastapi,
    // vil npm install express, vil php install psr/log
    if (argc >= 4 && strcmp(argv[2], "install") == 0 &&
        (strcmp(cmd, "pip") == 0 || strcmp(cmd, "npm") == 0 ||
         strcmp(cmd, "php") == 0 || strcmp(cmd, "composer") == 0)) {
        const char *eco = strcmp(cmd, "composer") == 0 ? "php" : cmd;
        // A leading flag like -g used to be silently taken as the package
        // name (so `vil npm install -g @opencode/cli` tried to install a
        // package called "-g" and dropped the real one). Refuse clearly.
        if (argv[3][0] == '-') {
            printf("vil: '%s' looks like a flag, not a package name.\n", argv[3]);
            printf("vil has no -g: packages install into this project (./vendor/).\n");
            printf("Use: vil %s install <pkg>\n", cmd);
            if (strcmp(eco, "npm") == 0)
                printf("Then run it from: ./vendor/npm/node_modules/.bin/<bin>\n");
            return 1;
        }
        return install_foreign(eco, argv[3]);
    }

    if (strcmp(cmd, "init") == 0) {
        const char *name = argc >= 3 ? argv[2] : "my-app";
        FILE *f = fopen("velo.toml", "w");
        if (!f) { perror("velo.toml"); return 1; }
        fprintf(f, "name = \"%s\"\nversion = \"0.1.0\"\ndescription = \"A Velo program\"\nauthor = \"Yousuf\"\ndeps = []\n", name);
        fclose(f);
        printf("Created velo.toml for %s\n", name);
        return 0;
    }
    if (strcmp(cmd, "new") == 0) {
        if (argc < 3) { printf("Use: vil new <name>\n"); return 1; }
        const char *name = argv[2];
        if (!registry_name_ok(name)) {
            printf("Refusing '%s': not a valid package name\n", name);
            return 1;
        }
        mkdir_p(name);
        char p[1024];
        snprintf(p, sizeof(p), "%s/velo.toml", name);
        FILE *f = fopen(p, "w");
        fprintf(f, "name = \"%s\"\nversion = \"0.1.0\"\ndescription = \"A Velo package\"\nauthor = \"Yousuf\"\ndeps = []\n", name);
        fclose(f);
        snprintf(p, sizeof(p), "%s/main.velo", name);
        f = fopen(p, "w");
        fprintf(f, "~~ %s - a Velo package\nwork hello name >>>\n  show name\n<<<\n", name);
        fclose(f);
        snprintf(p, sizeof(p), "%s/README.md", name);
        f = fopen(p, "w");
        fprintf(f, "# %s\n\nA Velo package. Install it with `vil install %s`.\n", name, name);
        fclose(f);
        printf("Created package %s/ (main.velo, velo.toml, README.md)\n", name);
        return 0;
    }
    if (strcmp(cmd, "list") == 0) {
        DIR *d = opendir("./packages");
        if (!d) { printf("No packages installed yet. Try: vil install math\n"); return 0; }
        printf("Installed packages in ./packages:\n");
        struct dirent *e;
        int n = 0;
        while ((e = readdir(d)) != NULL) {
            size_t L = strlen(e->d_name);
            if (L > 5 && strcmp(e->d_name + L - 5, ".velo") == 0) {
                char toml[1024]; snprintf(toml, sizeof(toml), "./packages/%.*s.toml", (int)(L - 5), e->d_name);
                char ver[64] = "", desc[256] = "";
                char *t = read_all(toml);
                if (t) { toml_field(t, "version", ver, sizeof(ver)); toml_field(t, "description", desc, sizeof(desc)); free(t); }
                printf("  %.*s  %s  %s\n", (int)(L - 5), e->d_name, ver, desc);
                n++;
            }
        }
        closedir(d);
        if (!n) printf("  (none - try: vil install math)\n");
        return 0;
    }
    if (strcmp(cmd, "search") == 0) {
        if (argc < 3) { printf("Use: vil search <term>\n"); return 1; }
        char base[1024]; registry_base(base, sizeof(base));
        DIR *d = opendir(base);
        if (!d) { printf("Registry not found at %s\n", base); return 1; }
        printf("Registry at %s:\n", base);
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (e->d_name[0] == '.') continue;
            char toml[1024]; snprintf(toml, sizeof(toml), "%s/%s/velo.toml", base, e->d_name);
            char *t = read_all(toml);
            if (!t) continue;
            char ver[64], desc[256];
            toml_field(t, "version", ver, sizeof(ver));
            toml_field(t, "description", desc, sizeof(desc));
            if (strstr(e->d_name, argv[2]) || strstr(desc, argv[2]))
                printf("  %s  %s  %s\n", e->d_name, ver, desc);
            free(t);
        }
        closedir(d);
        return 0;
    }
    if (strcmp(cmd, "install") == 0) {
        if (argc < 3) { printf("Use: vil install <name> | npm:<pkg> | pip:<pkg> | composer:<pkg>\n"); return 1; }
        const char *name = argv[2];
        // --- foreign packages: same install_foreign() as the new
        // vil pip/npm/php install syntax, bundled runtimes included ---
        if (strncmp(name, "npm:", 4) == 0) return install_foreign("npm", name + 4);
        if (strncmp(name, "pip:", 4) == 0) return install_foreign("pip", name + 4);
        if (strncmp(name, "composer:", 9) == 0) return install_foreign("php", name + 9);
        if (!registry_name_ok(name)) {
            printf("Refusing to install '%s': not a valid Velo package name\n", name);
            return 1;
        }
        char dir[1024];
        if (!find_registry_pkg(name, dir, sizeof(dir))) {
            printf("Package '%s' not found in the registry.\nTry: vil search %s\n", name, name);
            return 1;
        }
        mkdir_p("./packages");
        char src[1024], dst[1024];
        snprintf(src, sizeof(src), "%s/main.velo", dir);
        snprintf(dst, sizeof(dst), "./packages/%s.velo", name);
        if (!copy_file(src, dst)) { printf("Install failed copying %s\n", src); return 1; }
        snprintf(src, sizeof(src), "%s/velo.toml", dir);
        snprintf(dst, sizeof(dst), "./packages/%s.toml", name);
        copy_file(src, dst);
        printf("Installed %s into ./packages/%s.velo\nUse it with: bring %s\n", name, name, name);
        return 0;
    }
    if (strcmp(cmd, "setup") == 0) {
        int fix = argc >= 3 && strcmp(argv[2], "--fix") == 0;
        if (argc >= 3 && !fix) { printf("Use: vil setup [--fix]\n"); return 1; }
        return cmd_setup(fix);
    }
    if (strcmp(cmd, "update") == 0) {
        // Same update as `velo update` - it lives in the compiler.
        char velo[1024];
        if (!find_velo(velo, sizeof(velo))) { printf("Velo compiler not found - run `velo update` from the Velo install\n"); return 1; }
        char c[1400];
        snprintf(c, sizeof(c), "\"%s\" update", velo);
        return system(c);
    }
    if (strcmp(cmd, "build") == 0 || strcmp(cmd, "run") == 0) {
        if (argc < 3) { printf("Use: vil %s <file.velo>\n", cmd); return 1; }
        if (!shell_name_ok(argv[2])) {
            printf("Refusing '%s': file name must not contain '\"', '$', '`' or a newline\n", argv[2]);
            return 1;
        }
        char velo[1024];
        if (!find_velo(velo, sizeof(velo))) { printf("Velo compiler not found. Build it first: cd v6 && gcc -O2 -o velo velo.c interp.c bridge.c -lm\n"); return 1; }
        char c[2048];
        if (strcmp(cmd, "run") == 0) {
            // Instant mode: interpret and run now, no compile step.
            snprintf(c, sizeof(c), "\"%s\" run \"%s\"", velo, argv[2]);
            return system(c);
        }
        snprintf(c, sizeof(c), "\"%s\" build \"%s\"", velo, argv[2]);
        int rc = system(c);
        if (rc != 0) return 1;
        return 0;
    }
    printf("Unknown command: %s\n\n", cmd);
    usage();
    return 1;
}
