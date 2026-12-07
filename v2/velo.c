// Velo v2 - native compiler, built from scratch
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
// Velo v2 syntax (English only, still unlike any other language):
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
//   NO if/for/while/print/def/return/let/var, NO { }, NO ( ) calls
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdarg.h>

// ---------- code buffer ----------
static char *code = NULL;
static size_t code_len = 0, code_cap = 0;
static void emit(const char *fmt, ...) {
    char buf[4096];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (code_len + (size_t)n + 1 > code_cap) {
        code_cap = (code_len + (size_t)n + 1) * 2 + 1024;
        code = realloc(code, code_cap);
        if (!code) { fprintf(stderr, "out of memory\n"); exit(1); }
    }
    memcpy(code + code_len, buf, (size_t)n);
    code_len += (size_t)n;
    code[code_len] = '\0';
}

// ---------- lexer ----------
typedef enum {
    T_EOF, T_IDENT, T_INT, T_STR,
    T_ARROW, T_OPEN, T_CLOSE, // ->  >>>  <<<
    T_PLUS, T_MINUS, T_STAR, T_SLASH, T_MOD,
    T_GT, T_LT, T_GE, T_LE, T_EQ, T_NE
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
        die_line(line, "unknown character '%c'", c);
    }
    Token e; memset(&e, 0, sizeof(e)); e.kind = T_EOF; e.line = line; push_tok(e);
}
static Token *peek(void) { return &toks[pos]; }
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
typedef struct { char name[64]; int offset; int is_str; } Var;
static Var vars[256]; static int nvars = 0;
static int find_var(const char *name) {
    for (int i = 0; i < nvars; i++) if (strcmp(vars[i].name, name) == 0) return i;
    return -1;
}
static int add_var(const char *name, int is_str) {
    int idx = find_var(name);
    if (idx >= 0) { vars[idx].is_str = is_str; return idx; }
    if (nvars >= 256) { fprintf(stderr, "too many variables\n"); exit(1); }
    idx = nvars++;
    snprintf(vars[idx].name, sizeof(vars[idx].name), "%s", name);
    vars[idx].offset = -8 * (idx + 1);
    vars[idx].is_str = is_str;
    return idx;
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

// ---------- expression codegen: result in %rax, returns 1 if string, 0 if int ----------
static int parse_expr(void);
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
        int idx = find_var(t->text);
        if (idx < 0) die_line(t->line, "unknown name '%s'", t->text);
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
            emit("    movq %%rax, %%rbx\n");
            emit("    popq %%rax\n");
            emit("    cqo\n");
            emit("    idivq %%rbx\n");
            if (op == T_MOD) emit("    movq %%rdx, %%rax\n");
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
    if (t->kind == T_IDENT && strcmp(t->text, "when") == 0) {
        next_tok();
        int else_label = new_label(), end_label = new_label();
        parse_condition(else_label);
        expect_kind(T_OPEN, "'>>>' after when");
        parse_statements();
        expect_kind(T_CLOSE, "'<<<' to close when");
        emit("    jmp L%d\n", end_label);
        emit("L%d:\n", else_label);
        if (is_kw("otherwise")) {
            next_tok();
            expect_kind(T_OPEN, "'>>>' after otherwise");
            parse_statements();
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
            parse_statements();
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
            parse_statements();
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
    // assignment:  <expr> -> <name>
    {
        int is_str = parse_expr();
        expect_kind(T_ARROW, "'->' in assignment, example: 20 -> age");
        Token *name = next_tok();
        if (name->kind != T_IDENT) die_line(name->line, "expected a name after '->'");
        int idx = add_var(name->text, is_str);
        emit("    movq %%rax, %d(%%rbp)\n", vars[idx].offset);
        return;
    }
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
    char *src = read_file(src_path);
    lex(src);
    expect_kw("velo");
    emit("    pushq %%rbp\n");
    emit("    movq %%rsp, %%rbp\n");
    emit("    subq $2048, %%rsp\n");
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
    fprintf(f, "    .section .text\n");
    fprintf(f, "    .globl main\n");
    fprintf(f, "main:\n");
    fputs(code, f);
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
    char cmd[1200];
    snprintf(cmd, sizeof(cmd), "gcc \"%s\" -o \"%s\"", asm_path, out_path);
    int rc = system(cmd);
    if (rc != 0) { fprintf(stderr, "gcc failed to build %s\n", out_path); return 1; }
    printf("Built native: %s  (run it with ./%s)\n", out_path, out_path);
    return 0;
}
