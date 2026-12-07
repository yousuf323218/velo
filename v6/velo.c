// Velo v6 - native compiler, complete internals
// v4 adds: bring (modules), a standard library, builtins for files /
// time / random / text length, and the vpm package manager (see vpm.c).
// Velo programs do NOT run on Python, do NOT run on any other language.
// Velo programs do NOT run on Python, do NOT run on any other language.
// This compiler reads .velo source and emits real x86-64 assembly,
// then assembles + links it into a native Linux executable (ELF).
// The compiler itself is written in C only because a first compiler
// has to be written in something close to the machine - like C's first
// compiler was written in assembly, Rust's first in OCaml, Go's first
// in C. Once Velo is ready, the compiler will be rewritten in Velo
// itself (self-hosting) and C will be gone.
//
// Build the compiler:
//   gcc -O2 -o velo velo.c
// Use it:
//   ./velo hello.velo        -> makes ./hello (native, run it)
//   ./velo hello.velo --show-asm
//
// Velo v3 syntax (English only, still unlike any other language):
//   velo / stop                 start / end
//   show "text"   show 42   show age
//   20 -> age                   value -> name, NO `=`, NO `;`
//   when age >= 18 >>> ... <<< otherwise >>> ... <<<
//   spin i 1 to 5 >>> ... <<<   inclusive: 1,2,3,4,5
//   spin age < 10 >>> ... <<<   while-style loop
//   halt / skip                 break / continue
//   yes / no                    true / false
//   also / either               and / or
//   ~~ comment
//   work jog a b >>> ... give a + b <<<
//                               define a function (numbers in/out)
//   jog! 5, 3                  call it - no (), one line, define first
//   take age                    read a number from the keyboard
//   take name                   read text (make it a string first:
//                               "" -> name, then take name)
//   [10, 20, 30] -> nums        list of numbers (max 64)
//   nums[1]                     read an item (0 is first)
//   99 -> nums[1]               write an item
//   len! nums                   how many items
//   NO if/for/while/print/def/return/let/var, NO { }, NO ( ) calls
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdarg.h>

// ---------- code buffers ----------
// main program goes in `code`, function bodies go in `fcode`.
// emit() writes to whichever one is current (in_func flag).
static char *code = NULL, *fcode = NULL;
static size_t code_len = 0, code_cap = 0, fcode_len = 0, fcode_cap = 0;
static int in_func = 0;
static int used_bridge = 0; // set when js!/py!/php!/cmd! is used
static void buf_append(char **buf, size_t *len, size_t *cap, const char *s, size_t n) {
    if (*len + n + 1 > *cap) {
        *cap = (*len + n + 1) * 2 + 1024;
        *buf = realloc(*buf, *cap);
        if (!*buf) { fprintf(stderr, "out of memory\n"); exit(1); }
    }
    memcpy(*buf + *len, s, n);
    *len += n;
    (*buf)[*len] = '\0';
}
static void emit(const char *fmt, ...) {
    char tmp[8192];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (in_func) buf_append(&fcode, &fcode_len, &fcode_cap, tmp, (size_t)n);
    else buf_append(&code, &code_len, &code_cap, tmp, (size_t)n);
}

// ---------- lexer ----------
typedef enum {
    T_EOF, T_IDENT, T_INT, T_STR,
    T_ARROW, T_OPEN, T_CLOSE, // ->  >>>  <<<
    T_PLUS, T_MINUS, T_STAR, T_SLASH, T_MOD,
    T_GT, T_LT, T_GE, T_LE, T_EQ, T_NE,
    T_BANG, T_COMMA, T_LBRACK, T_RBRACK // !  ,  [  ]
} TokKind;

typedef struct { TokKind kind; char text[256]; long ival; int line; } Token;

static Token *toks = NULL;
static int ntoks = 0, toks_cap = 0, pos = 0;
static void push_tok(Token t) {
    if (ntoks >= toks_cap) { toks_cap = toks_cap ? toks_cap * 2 : 256; toks = realloc(toks, sizeof(Token) * (size_t)toks_cap); }
    toks[ntoks++] = t;
}
static void die_line(int line, const char *fmt, ...) {
    char buf[1024]; va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
    fprintf(stderr, "Velo error, line %d: %s\n", line, buf);
    exit(1);
}
static void lex(const char *src) {
    int line = 1, i = 0;
    while (src[i]) {
        char c = src[i];
        if (c == '\n') { line++; i++; continue; }
        if (c == ' ' || c == '\t' || c == '\r') { i++; continue; }
        if (c == '~' && src[i+1] == '~') { while (src[i] && src[i] != '\n') i++; continue; }
        Token t; memset(&t, 0, sizeof(t)); t.line = line;
        if (isalpha((unsigned char)c) || c == '_') {
            int j = 0;
            while (isalnum((unsigned char)src[i]) || src[i] == '_') { if (j < 250) t.text[j++] = src[i]; i++; }
            t.text[j] = '\0'; t.kind = T_IDENT; push_tok(t); continue;
        }
        if (isdigit((unsigned char)c)) {
            long v = 0;
            while (isdigit((unsigned char)src[i])) { v = v * 10 + (src[i] - '0'); i++; }
            t.kind = T_INT; t.ival = v; push_tok(t); continue;
        }
        if (c == '"') {
            i++; int j = 0;
            while (src[i] && src[i] != '"') {
                if (src[i] == '\\' && src[i+1]) { if (j < 250) t.text[j++] = src[i]; if (j < 250) t.text[j++] = src[i+1]; i += 2; continue; }
                if (j < 250) t.text[j++] = src[i]; i++;
            }
            if (src[i] == '"') i++;
            t.text[j] = '\0'; t.kind = T_STR; push_tok(t); continue;
        }
        // 3-char ops first
        if (strncmp(src + i, ">>>", 3) == 0) { t.kind = T_OPEN; i += 3; push_tok(t); continue; }
        if (strncmp(src + i, "<<<", 3) == 0) { t.kind = T_CLOSE; i += 3; push_tok(t); continue; }
        if (strncmp(src + i, "->", 2) == 0) { t.kind = T_ARROW; i += 2; push_tok(t); continue; }
        if (strncmp(src + i, ">=", 2) == 0) { t.kind = T_GE; i += 2; push_tok(t); continue; }
        if (strncmp(src + i, "<=", 2) == 0) { t.kind = T_LE; i += 2; push_tok(t); continue; }
        if (strncmp(src + i, "==", 2) == 0) { t.kind = T_EQ; i += 2; push_tok(t); continue; }
        if (strncmp(src + i, "!=", 2) == 0) { t.kind = T_NE; i += 2; push_tok(t); continue; }
        if (c == '>') { t.kind = T_GT; i++; push_tok(t); continue; }
        if (c == '<') { t.kind = T_LT; i++; push_tok(t); continue; }
        if (c == '+') { t.kind = T_PLUS; i++; push_tok(t); continue; }
        if (c == '-') { t.kind = T_MINUS; i++; push_tok(t); continue; }
        if (c == '*') { t.kind = T_STAR; i++; push_tok(t); continue; }
        if (c == '/') { t.kind = T_SLASH; i++; push_tok(t); continue; }
        if (c == '%') { t.kind = T_MOD; i++; push_tok(t); continue; }
        if (c == '!') { t.kind = T_BANG; i++; push_tok(t); continue; }
        if (c == ',') { t.kind = T_COMMA; i++; push_tok(t); continue; }
        if (c == '[') { t.kind = T_LBRACK; i++; push_tok(t); continue; }
        if (c == ']') { t.kind = T_RBRACK; i++; push_tok(t); continue; }
        die_line(line, "unknown character '%c'", c);
    }
    Token e; memset(&e, 0, sizeof(e)); e.kind = T_EOF; e.line = line; push_tok(e);
}
static Token *peek(void) { return &toks[pos]; }
static Token *peek_at(int off) {
    int i = pos + off;
    if (i >= ntoks) i = ntoks - 1;
    return &toks[i];
}
static Token *next_tok(void) { return &toks[pos++]; }
static int is_kw(const char *s) { Token *t = peek(); return t->kind == T_IDENT && strcmp(t->text, s) == 0; }
static void expect_kw(const char *s) {
    if (!is_kw(s)) die_line(peek()->line, "expected '%s' but got '%s'", s, peek()->text);
    pos++;
}
static void expect_kind(TokKind k, const char *what) {
    if (peek()->kind != k) die_line(peek()->line, "expected %s", what);
    pos++;
}

// ---------- symbols + strings ----------
// aux storage: every variable gets a unique aux id. Lists get a 512-byte
// array + length slot in .bss (__vlN / __vllenN), string input gets a
// 256-byte buffer (__vsN). aux_kind records which one each id needs.
typedef struct { char name[64]; int offset; int is_str; int is_list; int aux_id; } Var;
static Var vars[256]; static int nvars = 0;
static int aux_counter = 0;
static int aux_kind[4096]; // 0 = none, 1 = list, 2 = string-input buffer
static int find_var(const char *name) {
    for (int i = 0; i < nvars; i++) if (strcmp(vars[i].name, name) == 0) return i;
    return -1;
}
static int add_var(const char *name, int is_str) {
    int idx = find_var(name);
    if (idx >= 0) { vars[idx].is_str = is_str; return idx; }
    if (nvars >= 256) { fprintf(stderr, "too many variables\n"); exit(1); }
    if (aux_counter >= 4096) { fprintf(stderr, "too many variables\n"); exit(1); }
    idx = nvars++;
    snprintf(vars[idx].name, sizeof(vars[idx].name), "%s", name);
    vars[idx].offset = -8 * (idx + 1);
    vars[idx].is_str = is_str;
    vars[idx].is_list = 0;
    vars[idx].aux_id = aux_counter++;
    return idx;
}
typedef struct { char name[64]; int nparams; int ret_str; } Func;
static Func funcs[64]; static int nfuncs = 0;
static int cur_func_idx = -1;
static int find_func(const char *name) {
    for (int i = 0; i < nfuncs; i++) if (strcmp(funcs[i].name, name) == 0) return i;
    return -1;
}
typedef struct { char text[256]; int id; } StrLit;
static StrLit strs[512]; static int nstrs = 0;
static int add_str(const char *text) {
    for (int i = 0; i < nstrs; i++) if (strcmp(strs[i].text, text) == 0) return strs[i].id;
    if (nstrs >= 512) { fprintf(stderr, "too many strings\n"); exit(1); }
    int id = nstrs;
    snprintf(strs[nstrs].text, sizeof(strs[nstrs].text), "%s", text);
    strs[nstrs].id = id; nstrs++;
    return id;
}
static int label_counter = 0;
static int new_label(void) { return label_counter++; }
// loop stack for halt / skip
static int loop_start[64], loop_end[64], loop_depth = 0;
// block nesting depth: work is only allowed at the top level
static int block_depth = 0;
static const char *argregs[6] = {"%rdi", "%rsi", "%rdx", "%rcx", "%r8", "%r9"};

// SECURITY: runtime guard. Emitted after the normal code of a checked
// operation: jumps over the error block on success, prints msg and
// exits(1) on failure. Used for list bounds, division by zero, roll! 0.
// The message goes into .data via add_str, so it is safe to call during
// codegen (the .data section is written after parsing).
static void emit_err_block(int err_l, int ok_l, const char *msg) {
    int eid = add_str(msg);
    emit("    jmp L%d\n", ok_l);
    emit("L%d:\n", err_l);
    emit("    leaq .LC%d(%%rip), %%rdi\n", eid);
    emit("    call puts\n");
    emit("    movq $1, %%rdi\n");
    emit("    call exit\n");
    emit("L%d:\n", ok_l);
}

// ---------- expression codegen: result in %rax, returns 1 if string, 0 if int ----------
static int parse_expr(void);
static int parse_term(void);
static int parse_factor(void) {
    Token *t = peek();
    if (t->kind == T_INT) { next_tok(); emit("    movq $%ld, %%rax\n", t->ival); return 0; }
    if (t->kind == T_STR) {
        next_tok();
        int id = add_str(t->text);
        emit("    leaq .LC%d(%%rip), %%rax\n", id);
        return 1;
    }
    if (t->kind == T_IDENT) {
        if (strcmp(t->text, "yes") == 0) { next_tok(); emit("    movq $1, %%rax\n"); return 0; }
        if (strcmp(t->text, "no") == 0) { next_tok(); emit("    movq $0, %%rax\n"); return 0; }
        // v4 builtins: now! roll! text_len! save_text! append_text!
        //   load_text! save_num! load_num!
        // v5 bridge builtins: js! py! php! cmd!
        // v6 builtins: serve! fetch! upper! lower! sleep! exists!
        // They are compiler builtins (libc calls in assembly), not Velo
        // functions, so they work everywhere - in main and in work.
        // js!/py!/php!/cmd! call bridge.c (velo_js / velo_py / velo_php /
        // velo_cmd), which runs that language's own runtime and returns
        // its output as text. See bridge.c for the honest trade-off.
        // serve!/fetch!/upper!/lower!/sleep!/exists! also call bridge.c
        // (velo_serve / velo_fetch / velo_upper / velo_lower /
        // velo_sleep / velo_exists) - native C, no other language needed.
        if (peek_at(1)->kind == T_BANG &&
            (strcmp(t->text, "now") == 0 || strcmp(t->text, "roll") == 0 ||
             strcmp(t->text, "text_len") == 0 || strcmp(t->text, "save_text") == 0 ||
             strcmp(t->text, "append_text") == 0 || strcmp(t->text, "load_text") == 0 ||
             strcmp(t->text, "save_num") == 0 || strcmp(t->text, "load_num") == 0 ||
             strcmp(t->text, "js") == 0 || strcmp(t->text, "py") == 0 ||
             strcmp(t->text, "php") == 0 || strcmp(t->text, "cmd") == 0 ||
             strcmp(t->text, "serve") == 0 || strcmp(t->text, "fetch") == 0 ||
             strcmp(t->text, "upper") == 0 || strcmp(t->text, "lower") == 0 ||
             strcmp(t->text, "sleep") == 0 || strcmp(t->text, "exists") == 0)) {
            char bname[64]; snprintf(bname, sizeof(bname), "%s", t->text);
            int call_line = t->line;
            next_tok(); next_tok(); // name !
            int nargs = 0;
            if (peek()->line == call_line && peek()->kind != T_CLOSE && peek()->kind != T_EOF && peek()->kind != T_ARROW) {
                parse_expr(); emit("    pushq %%rax\n"); nargs++;
                while (peek()->kind == T_COMMA) {
                    next_tok();
                    parse_expr(); emit("    pushq %%rax\n"); nargs++;
                }
            }
            if (strcmp(bname, "now") == 0) {
                if (nargs != 0) die_line(call_line, "'now!' takes no value");
                emit("    xorl %%edi, %%edi\n");
                emit("    call time\n");
                return 0;
            }
            if (strcmp(bname, "js") == 0 || strcmp(bname, "py") == 0 ||
                strcmp(bname, "php") == 0 || strcmp(bname, "cmd") == 0) {
                if (nargs != 1) die_line(call_line, "'%s!' takes 1 value: code to run", bname);
                used_bridge = 1;
                emit("    popq %%rax\n");
                emit("    movq %%rax, %%rdi\n");
                if (strcmp(bname, "js") == 0) emit("    call velo_js\n");
                else if (strcmp(bname, "py") == 0) emit("    call velo_py\n");
                else if (strcmp(bname, "php") == 0) emit("    call velo_php\n");
                else emit("    call velo_cmd\n");
                return 1; // text
            }
            if (strcmp(bname, "roll") == 0) {
                if (nargs != 1) die_line(call_line, "'roll!' takes 1 value, example: roll! 6");
                int ni = add_var("__bt_num", 0);
                emit("    popq %%rax\n");
                emit("    movq %%rax, %d(%%rbp)\n", vars[ni].offset);
                emit("    movq %d(%%rbp), %%rbx\n", vars[ni].offset);
                // SECURITY: roll! 0 is rand() % 0 -> SIGFPE crash.
                int err_l = new_label(), ok_l = new_label();
                emit("    cmpq $1, %%rbx\n");
                emit("    jl L%d\n", err_l);
                emit("    call rand\n");
                emit("    xorl %%edx, %%edx\n");
                emit("    divq %%rbx\n");
                emit("    movq %%rdx, %%rax\n");
                emit_err_block(err_l, ok_l, "Velo error: roll! needs a number above 0");
                return 0;
            }
            if (strcmp(bname, "text_len") == 0) {
                if (nargs != 1) die_line(call_line, "'text_len!' takes 1 value");
                emit("    popq %%rax\n");
                emit("    movq %%rax, %%rdi\n");
                emit("    call strlen\n");
                return 0;
            }
            if (strcmp(bname, "save_text") == 0 || strcmp(bname, "append_text") == 0) {
                if (nargs != 2) die_line(call_line, "'%s!' takes 2 values: file name, text", bname);
                int ti = add_var("__bt_text", 0);
                int ni = add_var("__bt_name", 0);
                int fi = add_var("__bt_file", 0);
                emit("    popq %%rax\n");
                emit("    movq %%rax, %d(%%rbp)\n", vars[ti].offset);
                emit("    popq %%rax\n");
                emit("    movq %%rax, %d(%%rbp)\n", vars[ni].offset);
                emit("    movq %d(%%rbp), %%rdi\n", vars[ni].offset);
                if (strcmp(bname, "save_text") == 0) emit("    leaq .mode_w(%%rip), %%rsi\n");
                else emit("    leaq .mode_a(%%rip), %%rsi\n");
                emit("    xorl %%eax, %%eax\n");
                emit("    call fopen\n");
                emit("    movq %%rax, %d(%%rbp)\n", vars[fi].offset);
                int fail_l = new_label(), end_l = new_label();
                emit("    movq %d(%%rbp), %%rax\n", vars[fi].offset);
                emit("    testq %%rax, %%rax\n");
                emit("    je L%d\n", fail_l);
                // fputs(text, file): rdi=text, rsi=file - NOT the other way
                emit("    movq %d(%%rbp), %%rdi\n", vars[ti].offset);
                emit("    movq %d(%%rbp), %%rsi\n", vars[fi].offset);
                emit("    call fputs\n");
                emit("    movq %d(%%rbp), %%rdi\n", vars[fi].offset);
                emit("    call fclose\n");
                emit("    movq $1, %%rax\n");
                emit("    jmp L%d\n", end_l);
                emit("L%d:\n", fail_l);
                emit("    movq $0, %%rax\n");
                emit("L%d:\n", end_l);
                return 0;
            }
            if (strcmp(bname, "load_text") == 0) {
                if (nargs != 1) die_line(call_line, "'load_text!' takes 1 value: file name");
                int ni = add_var("__bt_name", 0);
                int fi = add_var("__bt_file", 0);
                emit("    popq %%rax\n");
                emit("    movq %%rax, %d(%%rbp)\n", vars[ni].offset);
                emit("    movq %d(%%rbp), %%rdi\n", vars[ni].offset);
                emit("    leaq .mode_r(%%rip), %%rsi\n");
                emit("    xorl %%eax, %%eax\n");
                emit("    call fopen\n");
                emit("    movq %%rax, %d(%%rbp)\n", vars[fi].offset);
                int fail_l = new_label(), end_l = new_label();
                emit("    movq %d(%%rbp), %%rax\n", vars[fi].offset);
                emit("    testq %%rax, %%rax\n");
                emit("    je L%d\n", fail_l);
                emit("    leaq __loadbuf(%%rip), %%rdi\n");
                emit("    movq $256, %%rsi\n");
                emit("    movq %d(%%rbp), %%rdx\n", vars[fi].offset);
                emit("    call fgets\n");
                emit("    movq %d(%%rbp), %%rdi\n", vars[fi].offset);
                emit("    call fclose\n");
                emit("    leaq __loadbuf(%%rip), %%rax\n");
                emit("    jmp L%d\n", end_l);
                emit("L%d:\n", fail_l);
                emit("    leaq .empty_str(%%rip), %%rax\n");
                emit("L%d:\n", end_l);
                return 1;
            }
            if (strcmp(bname, "save_num") == 0) {
                if (nargs != 2) die_line(call_line, "'save_num!' takes 2 values: file name, number");
                int ni = add_var("__bt_num", 0);
                int fn = add_var("__bt_name", 0);
                int fi = add_var("__bt_file", 0);
                emit("    popq %%rax\n");
                emit("    movq %%rax, %d(%%rbp)\n", vars[ni].offset);
                emit("    popq %%rax\n");
                emit("    movq %%rax, %d(%%rbp)\n", vars[fn].offset);
                emit("    movq %d(%%rbp), %%rdi\n", vars[fn].offset);
                emit("    leaq .mode_w(%%rip), %%rsi\n");
                emit("    xorl %%eax, %%eax\n");
                emit("    call fopen\n");
                emit("    movq %%rax, %d(%%rbp)\n", vars[fi].offset);
                int fail_l = new_label(), end_l = new_label();
                emit("    movq %d(%%rbp), %%rax\n", vars[fi].offset);
                emit("    testq %%rax, %%rax\n");
                emit("    je L%d\n", fail_l);
                emit("    movq %d(%%rbp), %%rdi\n", vars[fi].offset);
                emit("    leaq .fmt_num(%%rip), %%rsi\n");
                emit("    movq %d(%%rbp), %%rdx\n", vars[ni].offset);
                emit("    xorl %%eax, %%eax\n");
                emit("    call fprintf\n");
                emit("    movq %d(%%rbp), %%rdi\n", vars[fi].offset);
                emit("    call fclose\n");
                emit("    movq $1, %%rax\n");
                emit("    jmp L%d\n", end_l);
                emit("L%d:\n", fail_l);
                emit("    movq $0, %%rax\n");
                emit("L%d:\n", end_l);
                return 0;
            }
            if (strcmp(bname, "load_num") == 0) {
                if (nargs != 1) die_line(call_line, "'load_num!' takes 1 value: file name");
                int ni = add_var("__bt_num", 0);
                int fn = add_var("__bt_name", 0);
                int fi = add_var("__bt_file", 0);
                emit("    popq %%rax\n");
                emit("    movq %%rax, %d(%%rbp)\n", vars[fn].offset);
                emit("    movq %d(%%rbp), %%rdi\n", vars[fn].offset);
                emit("    leaq .mode_r(%%rip), %%rsi\n");
                emit("    xorl %%eax, %%eax\n");
                emit("    call fopen\n");
                emit("    movq %%rax, %d(%%rbp)\n", vars[fi].offset);
                int fail_l = new_label(), end_l = new_label();
                emit("    movq %d(%%rbp), %%rax\n", vars[fi].offset);
                emit("    testq %%rax, %%rax\n");
                emit("    je L%d\n", fail_l);
                emit("    movq %d(%%rbp), %%rdi\n", vars[fi].offset);
                emit("    leaq .fmt_in(%%rip), %%rsi\n");
                emit("    leaq %d(%%rbp), %%rdx\n", vars[ni].offset);
                emit("    xorl %%eax, %%eax\n");
                emit("    call fscanf\n");
                emit("    movq %d(%%rbp), %%rdi\n", vars[fi].offset);
                emit("    call fclose\n");
                emit("    movq %d(%%rbp), %%rax\n", vars[ni].offset);
                emit("    jmp L%d\n", end_l);
                emit("L%d:\n", fail_l);
                emit("    movq $0, %%rax\n");
                emit("L%d:\n", end_l);
                return 0;
            }
            // ---- v6 builtins (bridge.c, native - no other language) ----
            if (strcmp(bname, "serve") == 0) {
                // serve! port, "file" - native HTTP server, BLOCKS forever
                // serving the file at / (and other files in the folder).
                // Returns 0 only on error (bad port / bind failed).
                if (nargs != 2) die_line(call_line, "'serve!' takes 2 values: port, file name");
                used_bridge = 1;
                int fi = add_var("__bt_name", 0);
                int pi = add_var("__bt_num", 0);
                emit("    popq %%rax\n");
                emit("    movq %%rax, %d(%%rbp)\n", vars[fi].offset);
                emit("    popq %%rax\n");
                emit("    movq %%rax, %d(%%rbp)\n", vars[pi].offset);
                emit("    movq %d(%%rbp), %%rdi\n", vars[pi].offset);
                emit("    movq %d(%%rbp), %%rsi\n", vars[fi].offset);
                emit("    call velo_serve\n");
                return 0;
            }
            if (strcmp(bname, "fetch") == 0 || strcmp(bname, "upper") == 0 ||
                strcmp(bname, "lower") == 0) {
                if (nargs != 1) die_line(call_line, "'%s!' takes 1 value: text", bname);
                used_bridge = 1;
                emit("    popq %%rax\n");
                emit("    movq %%rax, %%rdi\n");
                if (strcmp(bname, "fetch") == 0) emit("    call velo_fetch\n");
                else if (strcmp(bname, "upper") == 0) emit("    call velo_upper\n");
                else emit("    call velo_lower\n");
                return 1; // text
            }
            if (strcmp(bname, "sleep") == 0) {
                if (nargs != 1) die_line(call_line, "'sleep!' takes 1 value: seconds");
                used_bridge = 1;
                emit("    popq %%rax\n");
                emit("    movq %%rax, %%rdi\n");
                emit("    call velo_sleep\n");
                return 0;
            }
            if (strcmp(bname, "exists") == 0) {
                if (nargs != 1) die_line(call_line, "'exists!' takes 1 value: file name");
                used_bridge = 1;
                emit("    popq %%rax\n");
                emit("    movq %%rax, %%rdi\n");
                emit("    call velo_exists\n");
                return 0; // 1 = exists, 0 = not
            }
        }
        // builtin: len! nums
        if (strcmp(t->text, "len") == 0 && peek_at(1)->kind == T_BANG) {
            next_tok(); next_tok();
            Token *lv = next_tok();
            if (lv->kind != T_IDENT) die_line(lv->line, "expected a list name after 'len!'");
            int idx = find_var(lv->text);
            if (idx < 0 || !vars[idx].is_list) die_line(lv->line, "'len!' needs a list, '%s' is not one", lv->text);
            emit("    movq __vllen%d(%%rip), %%rax\n", vars[idx].aux_id);
            return 0;
        }
        // function call: name! args (args on the same line as the call)
        if (peek_at(1)->kind == T_BANG) {
            int fi = find_func(t->text);
            if (fi < 0) die_line(t->line, "unknown function '%s' - define it with work before calling it", t->text);
            int call_line = t->line;
            next_tok(); next_tok(); // name !
            int nargs = 0;
            if (peek()->line == call_line && peek()->kind != T_CLOSE && peek()->kind != T_EOF && peek()->kind != T_ARROW) {
                parse_expr(); emit("    pushq %%rax\n"); nargs++;
                while (peek()->kind == T_COMMA) {
                    next_tok();
                    parse_expr(); emit("    pushq %%rax\n"); nargs++;
                }
            }
            if (nargs != funcs[fi].nparams)
                die_line(t->line, "'%s' takes %d value(s), you gave %d", t->text, funcs[fi].nparams, nargs);
            for (int i = nargs - 1; i >= 0; i--) emit("    popq %s\n", argregs[i]);
            emit("    call fn_%s\n", t->text);
            return funcs[fi].ret_str;
        }
        // list read: nums[2]
        // SECURITY: bounds check 0..63 - without it, nums[100] reads
        // past the 512-byte array and corrupts the program's own memory.
        if (peek_at(1)->kind == T_LBRACK) {
            int idx = find_var(t->text);
            if (idx < 0 || !vars[idx].is_list) die_line(t->line, "'%s' is not a list", t->text);
            next_tok(); next_tok(); // name [
            parse_expr(); // index -> rax
            expect_kind(T_RBRACK, "']' after list index");
            emit("    movq %%rax, %%rcx\n");
            int err_l = new_label(), ok_l = new_label();
            emit("    cmpq $0, %%rcx\n");
            emit("    jl L%d\n", err_l);
            emit("    cmpq $64, %%rcx\n");
            emit("    jge L%d\n", err_l);
            emit("    leaq __vl%d(%%rip), %%rax\n", vars[idx].aux_id);
            emit("    movq (%%rax,%%rcx,8), %%rax\n");
            emit_err_block(err_l, ok_l, "Velo error: list index out of range (0..63)");
            return 0;
        }
        int idx = find_var(t->text);
        if (idx < 0) die_line(t->line, "unknown name '%s'", t->text);
        if (vars[idx].is_list) die_line(t->line, "'%s' is a list - show one item like %s[0], not the whole list", t->text, t->text);
        next_tok();
        emit("    movq %d(%%rbp), %%rax\n", vars[idx].offset);
        return vars[idx].is_str;
    }
    die_line(t->line, "expected a value");
    return 0;
}
static int parse_term(void) {
    int is_str = parse_factor();
    while (peek()->kind == T_STAR || peek()->kind == T_SLASH || peek()->kind == T_MOD) {
        TokKind op = next_tok()->kind;
        emit("    pushq %%rax\n");
        parse_factor();
        if (op == T_STAR) {
            emit("    popq %%rcx\n");
            emit("    imulq %%rcx, %%rax\n");
        } else {
            // left in rcx after pop, right in rax -> move right to rbx
            // SECURITY: division by zero crashes the program with SIGFPE.
            // Check first, die with a message instead.
            emit("    movq %%rax, %%rbx\n");
            int err_l = new_label(), ok_l = new_label();
            emit("    testq %%rbx, %%rbx\n");
            emit("    je L%d\n", err_l);
            emit("    popq %%rax\n");
            emit("    cqo\n");
            emit("    idivq %%rbx\n");
            if (op == T_MOD) emit("    movq %%rdx, %%rax\n");
            emit_err_block(err_l, ok_l, "Velo error: division by zero");
        }
    }
    return is_str;
}
static int parse_expr(void) {
    int is_str = parse_term();
    while (peek()->kind == T_PLUS || peek()->kind == T_MINUS) {
        TokKind op = next_tok()->kind;
        emit("    pushq %%rax\n");
        parse_term();
        emit("    popq %%rcx\n");
        if (op == T_PLUS) emit("    addq %%rax, %%rcx\n");
        else emit("    subq %%rax, %%rcx\n");
        emit("    movq %%rcx, %%rax\n");
    }
    return is_str;
}
// condition: left comp right, jump to false_label if condition is FALSE
static void parse_condition(int false_label) {
    parse_expr(); // left -> rax
    emit("    pushq %%rax\n");
    Token *op = next_tok();
    const char *jmp = NULL;
    if (op->kind == T_EQ) jmp = "jne";
    else if (op->kind == T_NE) jmp = "je";
    else if (op->kind == T_GT) jmp = "jle";
    else if (op->kind == T_LT) jmp = "jge";
    else if (op->kind == T_GE) jmp = "jl";
    else if (op->kind == T_LE) jmp = "jg";
    else die_line(op->line, "expected a comparison (== != > < >= <=)");
    parse_expr(); // right -> rax
    emit("    popq %%rcx\n");
    emit("    cmpq %%rax, %%rcx\n"); // rcx - rax  (left - right)
    emit("    %s L%d\n", jmp, false_label);
}

// ---------- statements ----------
static void parse_statements(void); // until CLOSE / EOF / stop
static void store_to_target(int is_str); // value in %rax -> target after '->'

static void parse_statement(void) {
    Token *t = peek();
    if (t->kind == T_IDENT && strcmp(t->text, "show") == 0) {
        next_tok();
        int is_str = parse_expr();
        if (is_str) {
            emit("    movq %%rax, %%rsi\n");
            emit("    leaq .fmt_str(%%rip), %%rdi\n");
        } else {
            emit("    movq %%rax, %%rsi\n");
            emit("    leaq .fmt_int(%%rip), %%rdi\n");
        }
        emit("    xorl %%eax, %%eax\n");
        emit("    call printf\n");
        return;
    }
    if (t->kind == T_IDENT && strcmp(t->text, "take") == 0) {
        next_tok();
        Token *name = next_tok();
        if (name->kind != T_IDENT) die_line(name->line, "expected a name after 'take', example: take age");
        int idx = find_var(name->text);
        if (idx >= 0 && vars[idx].is_list) die_line(name->line, "'take' needs a plain name, not a list");
        if (idx >= 0 && vars[idx].is_str) {
            // text input: read one word into this variable's buffer
            aux_kind[vars[idx].aux_id] = 2;
            emit("    leaq .fmt_ins(%%rip), %%rdi\n");
            emit("    leaq __vs%d(%%rip), %%rsi\n", vars[idx].aux_id);
            emit("    xorl %%eax, %%eax\n");
            emit("    call scanf\n");
            emit("    leaq __vs%d(%%rip), %%rax\n", vars[idx].aux_id);
            emit("    movq %%rax, %d(%%rbp)\n", vars[idx].offset);
        } else {
            // number input (a new name becomes a number)
            idx = add_var(name->text, 0);
            emit("    leaq .fmt_in(%%rip), %%rdi\n");
            emit("    leaq %d(%%rbp), %%rsi\n", vars[idx].offset);
            emit("    xorl %%eax, %%eax\n");
            emit("    call scanf\n");
        }
        return;
    }
    if (t->kind == T_IDENT && strcmp(t->text, "give") == 0) {
        next_tok();
        if (!in_func) die_line(t->line, "'give' only inside work");
        int is_str = parse_expr();
        if (cur_func_idx >= 0) funcs[cur_func_idx].ret_str = is_str;
        emit("    leave\n");
        emit("    ret\n");
        return;
    }
    if (t->kind == T_IDENT && strcmp(t->text, "work") == 0) {
        if (in_func || block_depth > 0) die_line(t->line, "'work' only at the top level of the program");
        next_tok();
        Token *name = next_tok();
        if (name->kind != T_IDENT) die_line(name->line, "expected a name after 'work', example: work jog a b");
        if (find_func(name->text) >= 0) die_line(name->line, "function '%s' is already defined", name->text);
        char params[6][64]; int nparams = 0;
        while (peek()->kind == T_IDENT) {
            if (nparams >= 6) die_line(peek()->line, "a function takes at most 6 values");
            snprintf(params[nparams], sizeof(params[nparams]), "%s", peek()->text);
            next_tok(); nparams++;
        }
        expect_kind(T_OPEN, "'>>>' after work name and values");
        if (nfuncs >= 64) { fprintf(stderr, "too many functions\n"); exit(1); }
        int fi = nfuncs++;
        snprintf(funcs[fi].name, sizeof(funcs[fi].name), "%s", name->text);
        funcs[fi].nparams = nparams; funcs[fi].ret_str = 0;
        // fresh variable scope for this function; params live in its frame
        int saved_nvars = nvars; nvars = 0;
        int saved_cur = cur_func_idx; cur_func_idx = fi;
        in_func = 1;
        emit("fn_%s:\n", name->text);
        emit("    pushq %%rbp\n");
        emit("    movq %%rsp, %%rbp\n");
        emit("    subq $2048, %%rsp\n");
        for (int i = 0; i < nparams; i++) {
            int vi = add_var(params[i], 0);
            emit("    movq %s, %d(%%rbp)\n", argregs[i], vars[vi].offset);
        }
        parse_statements();
        if (is_kw("stop")) die_line(peek()->line, "'stop' only ends the program, not a function");
        expect_kind(T_CLOSE, "'<<<' to close work");
        emit("    movq $0, %%rax\n");
        emit("    leave\n");
        emit("    ret\n");
        in_func = 0;
        cur_func_idx = saved_cur;
        nvars = saved_nvars;
        return;
    }
    if (t->kind == T_IDENT && strcmp(t->text, "when") == 0) {
        next_tok();
        int else_label = new_label(), end_label = new_label();
        parse_condition(else_label);
        expect_kind(T_OPEN, "'>>>' after when");
        block_depth++;
        parse_statements();
        block_depth--;
        expect_kind(T_CLOSE, "'<<<' to close when");
        emit("    jmp L%d\n", end_label);
        emit("L%d:\n", else_label);
        if (is_kw("otherwise")) {
            next_tok();
            expect_kind(T_OPEN, "'>>>' after otherwise");
            block_depth++;
            parse_statements();
            block_depth--;
            expect_kind(T_CLOSE, "'<<<' to close otherwise");
        }
        emit("L%d:\n", end_label);
        return;
    }
    if (t->kind == T_IDENT && strcmp(t->text, "spin") == 0) {
        next_tok();
        // spin i 1 to 5  -> for loop ?  check: IDENT then ... then 'to'
        // look ahead in token stream for 'to' before any comparison op
        int save = pos;
        int is_for = 0;
        if (peek()->kind == T_IDENT) {
            // scan ahead up to 8 tokens for 'to'
            for (int k = pos; k < pos + 8 && k < ntoks; k++) {
                if (toks[k].kind == T_IDENT && strcmp(toks[k].text, "to") == 0) { is_for = 1; break; }
                if (toks[k].kind == T_GT || toks[k].kind == T_LT || toks[k].kind == T_GE || toks[k].kind == T_LE || toks[k].kind == T_EQ || toks[k].kind == T_NE) break;
                if (toks[k].kind == T_OPEN) break;
            }
        }
        pos = save;
        if (is_for) {
            Token *var_tok = next_tok(); // loop var
            char varname[64]; snprintf(varname, sizeof(varname), "%s", var_tok->text);
            int var_idx = add_var(varname, 0);
            parse_expr(); // start -> rax
            emit("    movq %%rax, %d(%%rbp)\n", vars[var_idx].offset);
            expect_kw("to");
            // end value -> hidden var
            char endname[64]; snprintf(endname, sizeof(endname), "__end%d", new_label());
            int end_idx = add_var(endname, 0);
            parse_expr(); // end -> rax
            emit("    movq %%rax, %d(%%rbp)\n", vars[end_idx].offset);
            expect_kind(T_OPEN, "'>>>' after spin");
            int start_label = new_label(), end_label = new_label();
            loop_start[loop_depth] = start_label; loop_end[loop_depth] = end_label; loop_depth++;
            emit("L%d:\n", start_label);
            emit("    movq %d(%%rbp), %%rax\n", vars[var_idx].offset);
            emit("    cmpq %d(%%rbp), %%rax\n", vars[end_idx].offset);
            emit("    jg L%d\n", end_label);
            block_depth++;
            parse_statements();
            block_depth--;
            expect_kind(T_CLOSE, "'<<<' to close spin");
            emit("    movq %d(%%rbp), %%rax\n", vars[var_idx].offset);
            emit("    incq %%rax\n");
            emit("    movq %%rax, %d(%%rbp)\n", vars[var_idx].offset);
            emit("    jmp L%d\n", start_label);
            emit("L%d:\n", end_label);
            loop_depth--;
            return;
        } else {
            // while-style: spin <condition> >>>
            int start_label = new_label(), end_label = new_label();
            loop_start[loop_depth] = start_label; loop_end[loop_depth] = end_label; loop_depth++;
            emit("L%d:\n", start_label);
            parse_condition(end_label);
            expect_kind(T_OPEN, "'>>>' after spin");
            block_depth++;
            parse_statements();
            block_depth--;
            expect_kind(T_CLOSE, "'<<<' to close spin");
            emit("    jmp L%d\n", start_label);
            emit("L%d:\n", end_label);
            loop_depth--;
            return;
        }
    }
    if (t->kind == T_IDENT && strcmp(t->text, "halt") == 0) {
        next_tok();
        if (loop_depth == 0) die_line(t->line, "'halt' only inside spin");
        emit("    jmp L%d\n", loop_end[loop_depth - 1]);
        return;
    }
    if (t->kind == T_IDENT && strcmp(t->text, "skip") == 0) {
        next_tok();
        if (loop_depth == 0) die_line(t->line, "'skip' only inside spin");
        emit("    jmp L%d\n", loop_start[loop_depth - 1]);
        return;
    }
    // function call as a statement: jog! 5, 3 (result thrown away),
    // or as an assignment: jog! 5, 3 -> total
    if (t->kind == T_IDENT && peek_at(1)->kind == T_BANG) {
        int is_str = parse_expr();
        if (peek()->kind == T_ARROW) store_to_target(is_str);
        return;
    }
    // list literal: [1, 2, 3] -> nums
    if (t->kind == T_LBRACK) {
        next_tok(); // [
        int count = 0;
        if (peek()->kind != T_RBRACK) {
            int s = parse_expr();
            if (s) die_line(t->line, "lists hold numbers, not text");
            emit("    pushq %%rax\n"); count++;
            while (peek()->kind == T_COMMA) {
                next_tok();
                int s2 = parse_expr();
                if (s2) die_line(t->line, "lists hold numbers, not text");
                emit("    pushq %%rax\n"); count++;
            }
        }
        if (count > 64) die_line(t->line, "a list holds at most 64 numbers");
        expect_kind(T_RBRACK, "']' to close the list");
        expect_kind(T_ARROW, "'->' in list assignment, example: [1, 2, 3] -> nums");
        Token *name = next_tok();
        if (name->kind != T_IDENT) die_line(name->line, "expected a name after '->'");
        int idx = add_var(name->text, 0);
        vars[idx].is_list = 1;
        aux_kind[vars[idx].aux_id] = 1;
        for (int i = count - 1; i >= 0; i--) {
            emit("    popq %%rax\n");
            emit("    movq %%rax, __vl%d+%d(%%rip)\n", vars[idx].aux_id, i * 8);
        }
        emit("    movq $%d, __vllen%d(%%rip)\n", count, vars[idx].aux_id);
        return;
    }
    // assignment:  <expr> -> <name>   or   <expr> -> <list>[<index>]
    {
        int is_str = parse_expr();
        store_to_target(is_str);
        return;
    }
}

// value is in %rax; store it to the target after '->'
//   20 -> age        plain variable
//   99 -> nums[1]    one list item
static void store_to_target(int is_str) {
    expect_kind(T_ARROW, "'->' in assignment, example: 20 -> age");
    Token *name = next_tok();
    if (name->kind != T_IDENT) die_line(name->line, "expected a name after '->'");
    if (peek()->kind == T_LBRACK) {
        // write one list item: 99 -> nums[1]
        int idx = find_var(name->text);
        if (idx < 0 || !vars[idx].is_list) die_line(name->line, "'%s' is not a list", name->text);
        if (is_str) die_line(name->line, "lists hold numbers, not text");
        next_tok(); // [
        emit("    pushq %%rax\n"); // value
        parse_expr(); // index -> rax
        expect_kind(T_RBRACK, "']' after list index");
        emit("    movq %%rax, %%rcx\n");
        // SECURITY: bounds check 0..63 - without it, 99 -> nums[100]
        // writes past the array and corrupts the program's own memory.
        int err_l = new_label(), ok_l = new_label();
        emit("    cmpq $0, %%rcx\n");
        emit("    jl L%d\n", err_l);
        emit("    cmpq $64, %%rcx\n");
        emit("    jge L%d\n", err_l);
        emit("    popq %%rax\n");
        emit("    leaq __vl%d(%%rip), %%rdx\n", vars[idx].aux_id);
        emit("    movq %%rax, (%%rdx,%%rcx,8)\n");
        emit_err_block(err_l, ok_l, "Velo error: list index out of range (0..63)");
        return;
    }
    int idx = add_var(name->text, is_str);
    emit("    movq %%rax, %d(%%rbp)\n", vars[idx].offset);
}

static void parse_statements(void) {
    while (peek()->kind != T_EOF && peek()->kind != T_CLOSE) {
        if (is_kw("stop")) return;
        parse_statement();
    }
}

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "Velo file not found: %s\n", path); exit(1); }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)n + 1);
    if (fread(buf, 1, (size_t)n, f) != (size_t)n) { /* ignore */ }
    buf[n] = '\0'; fclose(f);
    return buf;
}
static void write_escaped(FILE *f, const char *s) {
    for (const char *p = s; *p; p++) {
        if (*p == '"') fputs("\\\"", f);
        else if (*p == '\\') fputs("\\\\", f);
        else if (*p == '\n') fputs("\\n", f);
        else fputc(*p, f);
    }
}

// ---------- bring (modules) ----------
// `bring math` inlines stdlib/math.velo (or packages/math.velo) into
// the program before compiling, like #include / import, but in Velo.
// Search order: <src>/stdlib, <src>/../stdlib, <src>/packages,
// <src>/../packages, ./stdlib, ./packages, $HOME/workspace/velo-language/v4/stdlib
static char included_mods[64][64]; static int nincluded_mods = 0;
static int mod_included(const char *name) {
    for (int i = 0; i < nincluded_mods; i++) if (strcmp(included_mods[i], name) == 0) return 1;
    return 0;
}
static int find_module_file(const char *name, const char *src_dir, char *out, size_t outsz) {
    const char *home = getenv("HOME");
    char cand[1024];
    const char *patterns[10];
    char p0[1024], p1[1024], p2[1024], p3[1024], p4[1024], p5[1024], p6[1024], p7[1024];
    snprintf(p0, sizeof(p0), "%s/stdlib/%s.velo", src_dir, name);
    snprintf(p1, sizeof(p1), "%s/../stdlib/%s.velo", src_dir, name);
    snprintf(p2, sizeof(p2), "%s/packages/%s.velo", src_dir, name);
    snprintf(p3, sizeof(p3), "%s/../packages/%s.velo", src_dir, name);
    snprintf(p4, sizeof(p4), "./stdlib/%s.velo", name);
    snprintf(p5, sizeof(p5), "./packages/%s.velo", name);
    snprintf(p6, sizeof(p6), "%s/workspace/velo-language/v4/stdlib/%s.velo", home ? home : "", name);
    snprintf(p7, sizeof(p7), "%s/workspace/velo-language/v4/packages/%s.velo", home ? home : "", name);
    patterns[0]=p0; patterns[1]=p1; patterns[2]=p2; patterns[3]=p3;
    patterns[4]=p4; patterns[5]=p5; patterns[6]=p6; patterns[7]=p7;
    patterns[8]=NULL;
    for (int i = 0; patterns[i]; i++) {
        FILE *f = fopen(patterns[i], "rb");
        if (f) { fclose(f); snprintf(out, outsz, "%s", patterns[i]); (void)cand; return 1; }
    }
    return 0;
}
static void dyn_append(char **buf, size_t *len, size_t *cap, const char *s, size_t n) {
    if (*len + n + 1 > *cap) { *cap = (*len + n + 1) * 2 + 1024; *buf = realloc(*buf, *cap); }
    memcpy(*buf + *len, s, n); *len += n; (*buf)[*len] = '\0';
}
static char *expand_bring(const char *src, const char *src_dir, int depth) {
    if (depth > 10) { fprintf(stderr, "Velo error: bring is nested too deep (a module brings itself?)\n"); exit(1); }
    char *out = NULL; size_t olen = 0, ocap = 0;
    const char *p = src;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t linelen = nl ? (size_t)(nl - p) : strlen(p);
        char line[1024];
        if (linelen >= sizeof(line)) linelen = sizeof(line) - 1;
        memcpy(line, p, linelen); line[linelen] = '\0';
        // trim leading spaces
        char *t = line;
        while (*t == ' ' || *t == '\t') t++;
        if (strncmp(t, "bring ", 6) == 0) {
            char mod[64]; int j = 0;
            const char *q = t + 6;
            while (*q == ' ' || *q == '\t') q++;
            while ((isalnum((unsigned char)*q) || *q == '_') && j < 60) mod[j++] = *q++;
            mod[j] = '\0';
            if (mod[0] && !mod_included(mod)) {
                if (nincluded_mods < 64) { snprintf(included_mods[nincluded_mods], 64, "%s", mod); nincluded_mods++; }
                char path[1024];
                if (!find_module_file(mod, src_dir, path, sizeof(path))) {
                    fprintf(stderr, "Velo error: module '%s' not found - run 'vpm install %s' or put it in stdlib/ or packages/\n", mod, mod);
                    exit(1);
                }
                char *msrc = NULL;
                { FILE *f = fopen(path, "rb"); fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET); msrc = malloc((size_t)n + 1); if (fread(msrc, 1, (size_t)n, f) != (size_t)n) {} msrc[n] = '\0'; fclose(f); }
                // module dir for its own brings
                char mdir[1024]; snprintf(mdir, sizeof(mdir), "%s", path);
                char *slash = strrchr(mdir, '/'); if (slash) *slash = '\0';
                char *expanded = expand_bring(msrc, mdir, depth + 1);
                dyn_append(&out, &olen, &ocap, expanded, strlen(expanded));
                dyn_append(&out, &olen, &ocap, "\n", 1);
                free(expanded); free(msrc);
            }
            // bring line itself is removed (replaced by module code)
        } else {
            dyn_append(&out, &olen, &ocap, line, linelen);
            dyn_append(&out, &olen, &ocap, "\n", 1);
        }
        if (!nl) break;
        p = nl + 1;
    }
    if (!out) { out = malloc(1); out[0] = '\0'; }
    return out;
}

static int exists_file_check(const char *p) {
    FILE *f = fopen(p, "rb");
    if (f) { fclose(f); return 1; }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        printf("Use: velo <file.velo> [-o <output>] [--show-asm]\n");
        printf("Example: ./velo hello.velo\n");
        return 1;
    }
    const char *src_path = argv[1];
    const char *out_path = NULL;
    int show_asm = 0;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--show-asm") == 0) show_asm = 1;
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) out_path = argv[++i];
    }
    char default_out[512];
    if (!out_path) {
        snprintf(default_out, sizeof(default_out), "%s", src_path);
        char *dot = strrchr(default_out, '.');
        if (dot) *dot = '\0';
        // strip directory? keep in same dir, plain name
        out_path = default_out;
    }
    // SECURITY: out_path goes into a shell command (gcc "..." -o "...").
    // The quotes stop most injection, but a " or $ or ` in the name would
    // break out of them. Refuse such names instead of running the shell.
    for (const char *q = out_path; *q; q++) {
        if (*q == '"' || *q == '$' || *q == '`' || *q == '\n') {
            fprintf(stderr, "Velo error: output name must not contain '\"', '$', '`' or a newline\n");
            return 1;
        }
    }
    char *src_raw = read_file(src_path);
    // source dir for bring search
    char src_dir[1024]; snprintf(src_dir, sizeof(src_dir), "%s", src_path);
    char *slash = strrchr(src_dir, '/'); if (slash) *slash = '\0'; else snprintf(src_dir, sizeof(src_dir), ".");
    char *src = expand_bring(src_raw, src_dir, 0);
    lex(src);
    expect_kw("velo");
    emit("    pushq %%rbp\n");
    emit("    movq %%rsp, %%rbp\n");
    emit("    subq $2048, %%rsp\n");
    // seed random from time, once, for roll!
    emit("    xorl %%edi, %%edi\n");
    emit("    call time\n");
    emit("    movq %%rax, %%rdi\n");
    emit("    call srand\n");
    parse_statements();
    expect_kw("stop");
    emit("    movl $0, %%eax\n");
    emit("    leave\n");
    emit("    ret\n");

    // write assembly
    char asm_path[600];
    snprintf(asm_path, sizeof(asm_path), "%s.s", out_path);
    FILE *f = fopen(asm_path, "w");
    if (!f) { perror("cannot write asm"); return 1; }
    fprintf(f, "    .section .data\n");
    for (int i = 0; i < nstrs; i++) {
        fprintf(f, ".LC%d: .asciz \"", strs[i].id);
        write_escaped(f, strs[i].text);
        fprintf(f, "\"\n");
    }
    fprintf(f, ".fmt_int: .asciz \"%%d\\n\"\n");
    fprintf(f, ".fmt_str: .asciz \"%%s\\n\"\n");
    fprintf(f, ".fmt_in: .asciz \"%%ld\"\n");
    fprintf(f, ".fmt_ins: .asciz \"%%255s\"\n");
    fprintf(f, ".fmt_num: .asciz \"%%ld\\n\"\n");
    fprintf(f, ".mode_w: .asciz \"w\"\n");
    fprintf(f, ".mode_a: .asciz \"a\"\n");
    fprintf(f, ".mode_r: .asciz \"r\"\n");
    fprintf(f, ".empty_str: .asciz \"\"\n");
    fprintf(f, "    .section .bss\n");
    fprintf(f, "    .balign 8\n");
    fprintf(f, "__loadbuf: .zero 256\n");
    for (int i = 0; i < aux_counter; i++) {
        if (aux_kind[i] == 1) {
            fprintf(f, "__vl%d: .zero 512\n", i);
            fprintf(f, "__vllen%d: .zero 8\n", i);
        } else if (aux_kind[i] == 2) {
            fprintf(f, "__vs%d: .zero 256\n", i);
        }
    }
    fprintf(f, "    .section .text\n");
    fprintf(f, "    .globl main\n");
    fprintf(f, "main:\n");
    fputs(code, f);
    if (fcode) fputs(fcode, f);
    fprintf(f, "    .section .note.GNU-stack,\"\",@progbits\n");
    fclose(f);

    if (show_asm) {
        FILE *af = fopen(asm_path, "r");
        char line[1024];
        printf("~~ Velo -> x86-64 assembly ~~\n");
        while (fgets(line, sizeof(line), af)) fputs(line, stdout);
        fclose(af);
        printf("~~ end asm ~~\n");
    }
    char cmd[2400];
    if (used_bridge) {
        // find bridge.c: ./bridge.c, v6/bridge.c, v5/bridge.c,
        // or $HOME/workspace/velo-language/v6 (then v5) / bridge.c.
        // v6 first: only v6/bridge.c has the v6 natives (velo_serve etc).
        const char *home = getenv("HOME");
        char b0[1024], b1[1024], b2[1024], b3[1024], b4[1024];
        snprintf(b0, sizeof(b0), "./bridge.c");
        snprintf(b1, sizeof(b1), "./v6/bridge.c");
        snprintf(b2, sizeof(b2), "%s/workspace/velo-language/v6/bridge.c", home ? home : "");
        snprintf(b3, sizeof(b3), "./v5/bridge.c");
        snprintf(b4, sizeof(b4), "%s/workspace/velo-language/v5/bridge.c", home ? home : "");
        const char *bridge = NULL;
        if (exists_file_check(b0)) bridge = b0;
        else if (exists_file_check(b1)) bridge = b1;
        else if (exists_file_check(b2)) bridge = b2;
        else if (exists_file_check(b3)) bridge = b3;
        else if (exists_file_check(b4)) bridge = b4;
        else { fprintf(stderr, "Velo error: js!/py!/php!/cmd! needs bridge.c, not found\n"); return 1; }
        snprintf(cmd, sizeof(cmd), "gcc \"%s\" \"%s\" -o \"%s\"", asm_path, bridge, out_path);
    } else {
        snprintf(cmd, sizeof(cmd), "gcc \"%s\" -o \"%s\"", asm_path, out_path);
    }
    int rc = system(cmd);
    if (rc != 0) { fprintf(stderr, "gcc failed to build %s\n", out_path); return 1; }
    printf("Built native: %s  (run it with ./%s)\n", out_path, out_path);
    return 0;
}
