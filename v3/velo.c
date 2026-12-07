// Velo v3 - native compiler, built from scratch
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
            if (peek()->line == call_line && peek()->kind != T_CLOSE && peek()->kind != T_EOF) {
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
        if (peek_at(1)->kind == T_LBRACK) {
            int idx = find_var(t->text);
            if (idx < 0 || !vars[idx].is_list) die_line(t->line, "'%s' is not a list", t->text);
            next_tok(); next_tok(); // name [
            parse_expr(); // index -> rax
            expect_kind(T_RBRACK, "']' after list index");
            emit("    movq %%rax, %%rcx\n");
            emit("    leaq __vl%d(%%rip), %%rax\n", vars[idx].aux_id);
            emit("    movq (%%rax,%%rcx,8), %%rax\n");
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
        emit("    popq %%rax\n");
        emit("    leaq __vl%d(%%rip), %%rdx\n", vars[idx].aux_id);
        emit("    movq %%rax, (%%rdx,%%rcx,8)\n");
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
    fprintf(f, ".fmt_in: .asciz \"%%ld\"\n");
    fprintf(f, ".fmt_ins: .asciz \"%%255s\"\n");
    fprintf(f, "    .section .bss\n");
    fprintf(f, "    .balign 8\n");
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
    char cmd[1200];
    snprintf(cmd, sizeof(cmd), "gcc \"%s\" -o \"%s\"", asm_path, out_path);
    int rc = system(cmd);
    if (rc != 0) { fprintf(stderr, "gcc failed to build %s\n", out_path); return 1; }
    printf("Built native: %s  (run it with ./%s)\n", out_path, out_path);
    return 0;
}
