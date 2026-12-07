// vpm - Velo Package Manager. Like pip for Python, npm for Node,
// composer for PHP - but for Velo. Written in C, no Python.
//   vpm init [name]        make a velo.toml in this folder
//   vpm new <name>         scaffold a new package
//   vpm list               installed packages in ./packages
//   vpm search <term>      search the registry
//   vpm install <name>     install from the registry into ./packages
//   vpm build <file.velo>  compile a program with the Velo compiler
//   vpm run <file.velo>    compile + run it
// Registry: ./registry, ../registry, or $HOME/workspace/velo-language/registry
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

static void usage(void) {
    printf("vpm - Velo Package Manager\n");
    printf("  vpm init [name]       make velo.toml here\n");
    printf("  vpm new <name>        scaffold a new package\n");
    printf("  vpm list              installed packages\n");
    printf("  vpm search <term>     search the registry\n");
    printf("  vpm install <name>    install a package into ./packages\n");
    printf("  vpm install npm:<pkg> install an npm package into ./vendor/npm\n");
    printf("  vpm install pip:<pkg> install a pip package into ./vendor/pip\n");
    printf("  vpm install composer:<pkg> install a Composer package into ./vendor/php\n");
    printf("  vpm build <file>      compile with velo\n");
    printf("  vpm run <file>        compile + run\n");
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
    snprintf(c1, sizeof(c1), "./v5/velo");
    snprintf(c2, sizeof(c2), "%s/workspace/velo-language/v5/velo", home ? home : "");
    cands[0]=c0; cands[1]=c1; cands[2]=c2; cands[3]="velo"; cands[4]=NULL;
    for (int i = 0; cands[i]; i++) {
        if (i < 3) { if (exists_file(cands[i])) { snprintf(out, sz, "%s", cands[i]); return 1; } }
        else { char cmd[1024]; snprintf(cmd, sizeof(cmd), "command -v velo >/dev/null 2>&1"); if (system(cmd) == 0) { snprintf(out, sz, "velo"); return 1; } }
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) { usage(); return 1; }
    const char *cmd = argv[1];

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
        if (argc < 3) { printf("Use: vpm new <name>\n"); return 1; }
        const char *name = argv[2];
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
        fprintf(f, "# %s\n\nA Velo package. Install it with `vpm install %s`.\n", name, name);
        fclose(f);
        printf("Created package %s/ (main.velo, velo.toml, README.md)\n", name);
        return 0;
    }
    if (strcmp(cmd, "list") == 0) {
        DIR *d = opendir("./packages");
        if (!d) { printf("No packages installed yet. Try: vpm install math\n"); return 0; }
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
        if (!n) printf("  (none - try: vpm install math)\n");
        return 0;
    }
    if (strcmp(cmd, "search") == 0) {
        if (argc < 3) { printf("Use: vpm search <term>\n"); return 1; }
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
        if (argc < 3) { printf("Use: vpm install <name> | npm:<pkg> | pip:<pkg> | composer:<pkg>\n"); return 1; }
        const char *name = argv[2];
        // --- foreign package managers: vpm delegates to the real one ---
        // npm / pip / composer still do the installing, Velo just gives
        // you one command for all of them. The package lands in
        // ./vendor/npm, ./vendor/pip or ./vendor/php, and Velo code
        // reaches it through js! / py! / php! (see bridge.c).
        if (strncmp(name, "npm:", 4) == 0) {
            const char *pkg = name + 4;
            mkdir_p("./vendor/npm");
            char c[2048];
            snprintf(c, sizeof(c), "npm install %s --prefix ./vendor/npm --no-audit --no-fund", pkg);
            printf("Installing npm package %s ...\n", pkg);
            int rc = system(c);
            if (rc != 0) { printf("npm install failed for %s\n", pkg); return 1; }
            printf("Installed npm:%s into ./vendor/npm/node_modules/%s\nUse it from Velo with js! and require('%s')\n", pkg, pkg, pkg);
            return 0;
        }
        if (strncmp(name, "pip:", 4) == 0) {
            const char *pkg = name + 4;
            mkdir_p("./vendor/pip");
            char c[2048];
            snprintf(c, sizeof(c), "pip3 install %s --target ./vendor/pip --quiet --disable-pip-version-check", pkg);
            printf("Installing pip package %s ...\n", pkg);
            int rc = system(c);
            if (rc != 0) { printf("pip install failed for %s\n", pkg); return 1; }
            printf("Installed pip:%s into ./vendor/pip\nUse it from Velo with py! and import %s\n", pkg, pkg);
            return 0;
        }
        if (strncmp(name, "composer:", 9) == 0) {
            const char *pkg = name + 9;
            mkdir_p("./vendor/php");
            char c[2048];
            snprintf(c, sizeof(c), "COMPOSER_ALLOW_SUPERUSER=1 composer require %s --working-dir=./vendor/php --no-interaction --no-progress 2>&1 | tail -3", pkg);
            printf("Installing Composer package %s ...\n", pkg);
            int rc = system(c);
            if (rc != 0) { printf("composer require failed for %s (is PHP + Composer installed?)\n", pkg); return 1; }
            printf("Installed composer:%s into ./vendor/php/vendor\nUse it from Velo with php! and require 'vendor/autoload.php'\n", pkg);
            return 0;
        }
        char dir[1024];
        if (!find_registry_pkg(name, dir, sizeof(dir))) {
            printf("Package '%s' not found in the registry.\nTry: vpm search %s\n", name, name);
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
    if (strcmp(cmd, "build") == 0 || strcmp(cmd, "run") == 0) {
        if (argc < 3) { printf("Use: vpm %s <file.velo>\n", cmd); return 1; }
        char velo[1024];
        if (!find_velo(velo, sizeof(velo))) { printf("Velo compiler not found. Build it first: cd v5 && gcc -O2 -o velo velo.c\n"); return 1; }
        char c[2048];
        snprintf(c, sizeof(c), "\"%s\" \"%s\"", velo, argv[2]);
        int rc = system(c);
        if (rc != 0) return 1;
        if (strcmp(cmd, "run") == 0) {
            // output binary = file without .velo, run it from here
            char bin[1024]; snprintf(bin, sizeof(bin), "%s", argv[2]);
            char *dot = strrchr(bin, '.'); if (dot) *dot = '\0';
            if (!strchr(bin, '/')) snprintf(c, sizeof(c), "\"./%s\"", bin);
            else snprintf(c, sizeof(c), "\"%s\"", bin);
            return system(c);
        }
        return 0;
    }
    printf("Unknown command: %s\n\n", cmd);
    usage();
    return 1;
}
