// interp.c - Velo interpreter (instant mode) + REPL
// The second mode of Velo: code runs right away, like Python - no
// compile step, no gcc wait. `velo file.velo` interprets, `velo build
// file.velo` compiles to a fast native binary, `velo` alone is a REPL.
// Values are dynamic, like Python: numbers, floats, text, lists, dicts.
// This file links bridge.c for js!/py!/php!/cmd!/fetch!/serve! etc.
//
// Build with the compiler:  gcc -O2 -o velo velo.c interp.c bridge.c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <setjmp.h>
#include <time.h>
#include <unistd.h>

char *velo_js(const char *code);
char *velo_py(const char *code);
char *velo_php(const char *code);
char *velo_cmd(const char *cmd);
int velo_serve(long port, const char *filepath);
char *velo_fetch(const char *url);
char *velo_upper(const char *s);
char *velo_lower(const char *s);
long velo_sleep(long seconds);
int velo_exists(const char *path);

// ---------------- values ----------------
typedef enum { V_NUM, V_FLOAT, V_TEXT, V_LIST, V_DICT, V_BOOL, V_NONE } VType;
typedef struct Val Val;
typedef struct { char *key; Val *val; } DictEnt;
struct Val {
    VType t;
    long long num;
    double flt;
    char *str;                    // V_TEXT (owned)
    Val **items; int len, cap;    // V_LIST (owned)
    DictEnt *ents; int nents, capents; // V_DICT (owned)
    int boolean;                  // V_BOOL
};
static Val *val_new(VType t) {
    Val *v = calloc(1, sizeof(Val));
    v->t = t;
    return v;
}
static Val *val_num(long long n) { Val *v = val_new(V_NUM); v->num = n; return v; }
static Val *val_float(double d) { Val *v = val_new(V_FLOAT); v->flt = d; return v; }
static Val *val_bool(int b) { Val *v = val_new(V_BOOL); v->boolean = b ? 1 : 0; return v; }
static Val *val_none(void) { return val_new(V_NONE); }
static Val *val_text(const char *s) {
    Val *v = val_new(V_TEXT);
    v->str = strdup(s ? s : "");
    return v;
}
static Val *val_text_n(const char *s, size_t n) {
    Val *v = val_new(V_TEXT);
    v->str = malloc(n + 1);
    memcpy(v->str, s, n); v->str[n] = '\0';
    return v;
}
static void val_free(Val *v) {
    if (!v) return;
    if (v->t == V_TEXT) free(v->str);
    if (v->t == V_LIST) { for (int i = 0; i < v->len; i++) val_free(v->items[i]); free(v->items); }
    if (v->t == V_DICT) {
        for (int i = 0; i < v->nents; i++) { free(v->ents[i].key); val_free(v->ents[i].val); }
        free(v->ents);
    }
    free(v);
}
static Val *val_copy(Val *v) {
    if (!v) return val_none();
    Val *c = val_new(v->t);
    c->num = v->num; c->flt = v->flt; c->boolean = v->boolean;
    if (v->t == V_TEXT) c->str = strdup(v->str);
    if (v->t == V_LIST) {
        c->len = c->cap = v->len;
        c->items = malloc(sizeof(Val *) * (c->cap > 0 ? c->cap : 1));
        for (int i = 0; i < v->len; i++) c->items[i] = val_copy(v->items[i]);
    }
    if (v->t == V_DICT) {
        c->nents = c->capents = v->nents;
        c->ents = malloc(sizeof(DictEnt) * (c->capents > 0 ? c->capents : 1));
        for (int i = 0; i < v->nents; i++) {
            c->ents[i].key = strdup(v->ents[i].key);
            c->ents[i].val = val_copy(v->ents[i].val);
        }
    }
    return c;
}
static void list_push(Val *list, Val *item) {
    if (list->len >= list->cap) {
        list->cap = list->cap ? list->cap * 2 : 8;
        list->items = realloc(list->items, sizeof(Val *) * list->cap);
    }
    list->items[list->len++] = item;
}
static void dict_set(Val *d, const char *key, Val *v) {
    for (int i = 0; i < d->nents; i++)
        if (strcmp(d->ents[i].key, key) == 0) { val_free(d->ents[i].val); d->ents[i].val = v; return; }
    if (d->nents >= d->capents) {
        d->capents = d->capents ? d->capents * 2 : 8;
        d->ents = realloc(d->ents, sizeof(DictEnt) * d->capents);
    }
    d->ents[d->nents].key = strdup(key);
    d->ents[d->nents].val = v;
    d->nents++;
}
static Val *dict_get(Val *d, const char *key) {
    for (int i = 0; i < d->nents; i++)
        if (strcmp(d->ents[i].key, key) == 0) return d->ents[i].val;
    return NULL;
}
static int val_is_true(Val *v) {
    if (!v) return 0;
    switch (v->t) {
        case V_BOOL: return v->boolean;
        case V_NUM: return v->num != 0;
        case V_FLOAT: return v->flt != 0;
        case V_TEXT: return v->str[0] != '\0';
        case V_LIST: return v->len > 0;
        case V_DICT: return v->nents > 0;
        default: return 0;
    }
}
static double val_as_float(Val *v) {
    if (v->t == V_FLOAT) return v->flt;
    if (v->t == V_NUM) return (double)v->num;
    return 0;
}
// Text form of a value, like Python str(). Caller frees.
static char *val_to_str(Val *v) {
    char buf[128];
    if (!v) return strdup("");
    switch (v->t) {
        case V_NUM: snprintf(buf, sizeof(buf), "%lld", v->num); return strdup(buf);
        case V_FLOAT: snprintf(buf, sizeof(buf), "%g", v->flt); return strdup(buf);
        case V_BOOL: return strdup(v->boolean ? "yes" : "no");
        case V_NONE: return strdup("none");
        case V_TEXT: return strdup(v->str);
        case V_LIST: {
            size_t cap = 64, len = 0;
            char *out = malloc(cap); out[0] = '\0';
            const char *sep = "";
            for (int i = 0; i < v->len; i++) {
                char *s = val_to_str(v->items[i]);
                size_t need = len + strlen(sep) + strlen(s) + 2;
                if (need > cap) { cap = need * 2; out = realloc(out, cap); }
                strcat(out, sep); strcat(out, s); len += strlen(sep) + strlen(s);
                free(s); sep = ", ";
            }
            return out;
        }
        case V_DICT: {
            size_t cap = 64, len = 0;
            char *out = malloc(cap); out[0] = '\0';
            const char *sep = "";
            for (int i = 0; i < v->nents; i++) {
                char *s = val_to_str(v->ents[i].val);
                size_t need = len + strlen(sep) + strlen(v->ents[i].key) + strlen(s) + 6;
                if (need > cap) { cap = need * 2; out = realloc(out, cap); }
                strcat(out, sep); strcat(out, v->ents[i].key); strcat(out, ": "); strcat(out, s);
                len += strlen(sep) + strlen(v->ents[i].key) + 2 + strlen(s);
                free(s); sep = ", ";
            }
            return out;
        }
    }
    return strdup("");
}

// ---------------- errors ----------------
static jmp_buf interp_jmp;
static int interp_in_repl = 0;
static void interp_error(const char *msg) {
    if (interp_in_repl) {
        printf("Velo error: %s\n", msg);
        longjmp(interp_jmp, 1);
    }
    fprintf(stderr, "Velo error: %s\n", msg);
    exit(1);
}

// ---------------- lexer ----------------
typedef enum {
    T_EOF, T_NUM, T_FLOAT, T_STR, T_IDENT,
    T_ARROW, T_BANG, T_COMMA, T_LBRACK, T_RBRACK, T_LBRACE, T_RBRACE, T_COLON,
    T_OP, T_BIN, T_BOUT
} TokType;
typedef struct { TokType type; char text[1024]; long long num; double flt; int line; } Token;
static Token *toks = NULL;
static int ntoks = 0, tpos = 0, tokcap = 0;
static int lex_line = 1;
static void tok_push(TokType type, const char *text, long long num, double flt) {
    if (ntoks >= tokcap) { tokcap = tokcap ? tokcap * 2 : 256; toks = realloc(toks, sizeof(Token) * tokcap); }
    toks[ntoks].type = type;
    snprintf(toks[ntoks].text, sizeof(toks[ntoks].text), "%s", text ? text : "");
    toks[ntoks].num = num;
    toks[ntoks].flt = flt;
    toks[ntoks].line = lex_line;
    ntoks++;
}
// Returns 1 on success, 0 if the source ends mid-token (incomplete).
static int lex_all(const char *src) {
    ntoks = 0; tpos = 0; lex_line = 1;
    const char *p = src;
    while (*p) {
        if (*p == '\n') { lex_line++; p++; continue; }
        if (*p == ' ' || *p == '\t' || *p == '\r') { p++; continue; }
        if (p[0] == '~' && p[1] == '~') { while (*p && *p != '\n') p++; continue; }
        if (*p == '"') {
            p++;
            char buf[1024]; int n = 0;
            while (*p && *p != '"') {
                if (*p == '\\' && p[1]) {
                    p++;
                    if (*p == 'n') buf[n++] = '\n';
                    else if (*p == 't') buf[n++] = '\t';
                    else buf[n++] = *p;
                    p++;
                } else buf[n++] = *p++;
                if (n >= 1000) break;
            }
            if (*p != '"') return 0; // unterminated string: incomplete
            p++;
            buf[n] = '\0';
            tok_push(T_STR, buf, 0, 0);
            continue;
        }
        if (isdigit((unsigned char)*p) || (*p == '-' && isdigit((unsigned char)p[1]) && 0)) {
            // number or float (leading - is an operator, not part of the number)
            char *end = NULL;
            long long iv = strtoll(p, &end, 10);
            if (end && (*end == '.' && isdigit((unsigned char)end[1]))) {
                double dv = strtod(p, &end);
                tok_push(T_FLOAT, "", 0, dv);
            } else {
                tok_push(T_NUM, "", iv, 0);
            }
            p = end;
            continue;
        }
        if (isalpha((unsigned char)*p) || *p == '_') {
            char buf[64]; int n = 0;
            while (isalnum((unsigned char)*p) || *p == '_') { if (n < 60) buf[n++] = *p; p++; }
            buf[n] = '\0';
            tok_push(T_IDENT, buf, 0, 0);
            continue;
        }
        if (p[0] == '-' && p[1] == '>') { tok_push(T_ARROW, "->", 0, 0); p += 2; continue; }
        if (p[0] == '>' && p[1] == '>' && p[2] == '>') { tok_push(T_BIN, ">>>", 0, 0); p += 3; continue; }
        if (p[0] == '<' && p[1] == '<' && p[2] == '<') { tok_push(T_BOUT, "<<<", 0, 0); p += 3; continue; }
        if (p[0] == '=' && p[1] == '=') { tok_push(T_OP, "==", 0, 0); p += 2; continue; }
        if (p[0] == '!' && p[1] == '=') { tok_push(T_OP, "!=", 0, 0); p += 2; continue; }
        if (p[0] == '<' && p[1] == '=') { tok_push(T_OP, "<=", 0, 0); p += 2; continue; }
        if (p[0] == '>' && p[1] == '=') { tok_push(T_OP, ">=", 0, 0); p += 2; continue; }
        if (strchr("+-*/%<>", *p)) { char s[2] = {*p, 0}; tok_push(T_OP, s, 0, 0); p++; continue; }
        if (*p == '!') { tok_push(T_BANG, "!", 0, 0); p++; continue; }
        if (*p == ',') { tok_push(T_COMMA, ",", 0, 0); p++; continue; }
        if (*p == '[') { tok_push(T_LBRACK, "[", 0, 0); p++; continue; }
        if (*p == ']') { tok_push(T_RBRACK, "]", 0, 0); p++; continue; }
        if (*p == '{') { tok_push(T_LBRACE, "{", 0, 0); p++; continue; }
        if (*p == '}') { tok_push(T_RBRACE, "}", 0, 0); p++; continue; }
        if (*p == ':') { tok_push(T_COLON, ":", 0, 0); p++; continue; }
        // unknown character: skip it
        p++;
    }
    tok_push(T_EOF, "", 0, 0);
    return 1;
}
static Token *cur(void) { return &toks[tpos]; }
static Token *peek(int k) { int i = tpos + k; if (i >= ntoks) i = ntoks - 1; return &toks[i]; }
static int is_kw(const char *kw) {
    return cur()->type == T_IDENT && strcmp(cur()->text, kw) == 0;
}
static int accept_kw(const char *kw) {
    if (is_kw(kw)) { tpos++; return 1; }
    return 0;
}

// ---------------- AST ----------------
typedef enum {
    N_NUM, N_FLOAT, N_STR, N_BOOL, N_LIST, N_DICT, N_VAR, N_INDEX, N_CALL, N_BIN, N_UNARY
} ExprKind;
typedef struct Expr Expr;
struct Expr {
    ExprKind kind;
    long long num; double flt; char *str;       // literals
    char *name;                                  // var / call name
    Expr *left, *right;                          // binary / unary / index
    Expr **args; int nargs;                      // call args, list items
    char **keys;                                 // dict keys
};
typedef enum {
    S_SHOW, S_ASSIGN, S_WHEN, S_SPIN_COUNT, S_SPIN_COND, S_SPIN_EACH,
    S_WORK, S_GIVE, S_HALT, S_SKIP, S_TAKE, S_BRING, S_EXPR
} StmtKind;
typedef struct Stmt Stmt;
struct Stmt {
    StmtKind kind;
    Expr *expr;            // show / give / assign value / spin cond / take target handled below
    Expr *expr2;           // spin end / foreach list
    char *name;            // assign target / work name / take var / bring module / spin var
    char **params; int nparams;
    Stmt *body;            // when / spin / work body
    Stmt *otherwise;       // when's otherwise branch
    Expr *target;          // assign target (var or index expr)
    Stmt *next;
};
static Expr *expr_new(ExprKind k) {
    Expr *e = calloc(1, sizeof(Expr));
    e->kind = k;
    return e;
}
static Stmt *stmt_new(StmtKind k) {
    Stmt *s = calloc(1, sizeof(Stmt));
    s->kind = k;
    return s;
}

// Parse status: 0 ok, 1 incomplete (hit EOF mid-construct), 2 error.
static int parse_status = 0;
static char parse_err[256] = "";
static void parse_fail(const char *msg) {
    if (parse_status == 0) { parse_status = 2; snprintf(parse_err, sizeof(parse_err), "%s", msg); }
}
static void parse_incomplete(void) { if (parse_status == 0) parse_status = 1; }

static Expr *parse_expr(void);
static Stmt *parse_block(void);

static Expr *parse_atom(void) {
    Token *t = cur();
    if (t->type == T_NUM) { tpos++; Expr *e = expr_new(N_NUM); e->num = t->num; return e; }
    if (t->type == T_FLOAT) { tpos++; Expr *e = expr_new(N_FLOAT); e->flt = t->flt; return e; }
    if (t->type == T_STR) { tpos++; Expr *e = expr_new(N_STR); e->str = strdup(t->text); return e; }
    if (t->type == T_LBRACK) {
        tpos++;
        Expr *e = expr_new(N_LIST);
        e->args = NULL; e->nargs = 0;
        if (cur()->type == T_RBRACK) { tpos++; return e; }
        while (1) {
            Expr *it = parse_expr();
            if (!it) return NULL;
            e->args = realloc(e->args, sizeof(Expr *) * (e->nargs + 1));
            e->args[e->nargs++] = it;
            if (cur()->type == T_COMMA) { tpos++; continue; }
            if (cur()->type == T_RBRACK) { tpos++; break; }
            if (cur()->type == T_EOF) { parse_incomplete(); return NULL; }
            parse_fail("expected ',' or ']' in list"); return NULL;
        }
        return e;
    }
    if (t->type == T_LBRACE) {
        tpos++;
        Expr *e = expr_new(N_DICT);
        e->args = NULL; e->nargs = 0; e->keys = NULL;
        if (cur()->type == T_RBRACE) { tpos++; return e; }
        while (1) {
            if (cur()->type != T_STR) { parse_fail("dict keys must be text"); return NULL; }
            char *k = strdup(cur()->text); tpos++;
            if (cur()->type != T_COLON) { parse_fail("expected ':' in dict"); free(k); return NULL; }
            tpos++;
            Expr *v = parse_expr();
            if (!v) { free(k); return NULL; }
            e->keys = realloc(e->keys, sizeof(char *) * (e->nargs + 1));
            e->args = realloc(e->args, sizeof(Expr *) * (e->nargs + 1));
            e->keys[e->nargs] = k;
            e->args[e->nargs] = v;
            e->nargs++;
            if (cur()->type == T_COMMA) { tpos++; continue; }
            if (cur()->type == T_RBRACE) { tpos++; break; }
            if (cur()->type == T_EOF) { parse_incomplete(); return NULL; }
            parse_fail("expected ',' or '}' in dict"); return NULL;
        }
        return e;
    }
    if (t->type == T_IDENT) {
        if (strcmp(t->text, "yes") == 0) { tpos++; Expr *e = expr_new(N_BOOL); e->num = 1; return e; }
        if (strcmp(t->text, "no") == 0) { tpos++; Expr *e = expr_new(N_BOOL); e->num = 0; return e; }
        // call: name! args (args must be on the same line as the call,
        // like the compiler - so `show now!` never eats the next line)
        if (peek(1)->type == T_BANG) {
            int call_line = t->line;
            char *name = strdup(t->text);
            tpos += 2;
            Expr *e = expr_new(N_CALL);
            e->name = name;
            e->args = NULL; e->nargs = 0;
            // no-arg call when the next token is on another line, or is
            // '->' (result assignment), a block end, or the end of file
            Token *n = cur();
            int can_arg = n->line == call_line && n->type != T_ARROW &&
                          n->type != T_BIN && n->type != T_BOUT && n->type != T_EOF;
            if (can_arg) {
                while (1) {
                    Expr *a = parse_expr();
                    if (!a) return NULL;
                    e->args = realloc(e->args, sizeof(Expr *) * (e->nargs + 1));
                    e->args[e->nargs++] = a;
                    if (cur()->type == T_COMMA) { tpos++; continue; }
                    break;
                }
            }
            return e;
        }
        // plain variable, maybe indexed: name[expr]
        char *name = strdup(t->text);
        tpos++;
        if (cur()->type == T_LBRACK) {
            tpos++;
            Expr *idx = parse_expr();
            if (!idx) { free(name); return NULL; }
            if (cur()->type != T_RBRACK) { parse_fail("expected ']'"); free(name); return NULL; }
            tpos++;
            Expr *e = expr_new(N_INDEX);
            Expr *v = expr_new(N_VAR); v->name = name;
            e->left = v; e->right = idx;
            return e;
        }
        Expr *e = expr_new(N_VAR); e->name = name;
        return e;
    }
    if (t->type == T_EOF) { parse_incomplete(); return NULL; }
    parse_fail("unexpected word in expression");
    return NULL;
}
static Expr *parse_unary(void) {
    if (cur()->type == T_OP && strcmp(cur()->text, "-") == 0) {
        tpos++;
        Expr *e = expr_new(N_UNARY);
        e->left = parse_unary();
        if (!e->left) return NULL;
        return e;
    }
    return parse_atom();
}
static Expr *parse_mul(void) {
    Expr *l = parse_unary();
    if (!l) return NULL;
    while (cur()->type == T_OP && (strcmp(cur()->text, "*") == 0 || strcmp(cur()->text, "/") == 0 || strcmp(cur()->text, "%") == 0)) {
        char *op = strdup(cur()->text); tpos++;
        Expr *r = parse_unary();
        if (!r) { free(op); return NULL; }
        Expr *e = expr_new(N_BIN); e->str = op; e->left = l; e->right = r;
        l = e;
    }
    return l;
}
static Expr *parse_add(void) {
    Expr *l = parse_mul();
    if (!l) return NULL;
    while (cur()->type == T_OP && (strcmp(cur()->text, "+") == 0 || strcmp(cur()->text, "-") == 0)) {
        char *op = strdup(cur()->text); tpos++;
        Expr *r = parse_mul();
        if (!r) { free(op); return NULL; }
        Expr *e = expr_new(N_BIN); e->str = op; e->left = l; e->right = r;
        l = e;
    }
    return l;
}
static Expr *parse_cmp(void) {
    Expr *l = parse_add();
    if (!l) return NULL;
    while (cur()->type == T_OP && (strcmp(cur()->text, "==") == 0 || strcmp(cur()->text, "!=") == 0 ||
           strcmp(cur()->text, "<") == 0 || strcmp(cur()->text, ">") == 0 ||
           strcmp(cur()->text, "<=") == 0 || strcmp(cur()->text, ">=") == 0)) {
        char *op = strdup(cur()->text); tpos++;
        Expr *r = parse_add();
        if (!r) { free(op); return NULL; }
        Expr *e = expr_new(N_BIN); e->str = op; e->left = l; e->right = r;
        l = e;
    }
    return l;
}
static Expr *parse_expr(void) {
    Expr *l = parse_cmp();
    if (!l) return NULL;
    while (cur()->type == T_IDENT && (strcmp(cur()->text, "also") == 0 || strcmp(cur()->text, "either") == 0)) {
        char *op = strdup(cur()->text); tpos++;
        Expr *r = parse_cmp();
        if (!r) { free(op); return NULL; }
        Expr *e = expr_new(N_BIN); e->str = op; e->left = l; e->right = r;
        l = e;
    }
    return l;
}

// Parse statements until `stop`, `<<<`, or EOF. Returns the list (may be NULL).
static Stmt *parse_stmts(int toplevel) {
    Stmt *head = NULL, **tail = &head;
    while (1) {
        if (cur()->type == T_EOF) {
            if (toplevel) break;
            parse_incomplete();
            break;
        }
        if (cur()->type == T_BOUT) break;
        if (is_kw("stop")) { if (toplevel) { tpos++; } break; }
        if (is_kw("velo")) { tpos++; continue; }
        Stmt *s = NULL;
        if (is_kw("show")) {
            tpos++;
            s = stmt_new(S_SHOW);
            s->expr = parse_expr();
            if (!s->expr) return head;
        } else if (is_kw("when")) {
            tpos++;
            s = stmt_new(S_WHEN);
            s->expr = parse_expr();
            if (!s->expr) return head;
            if (cur()->type != T_BIN) { parse_fail("expected '>>>' after when"); return head; }
            tpos++;
            s->body = parse_stmts(0);
            if (parse_status) return head;
            if (cur()->type == T_BOUT) tpos++;
            if (is_kw("otherwise")) {
                tpos++;
                if (cur()->type != T_BIN) { parse_fail("expected '>>>' after otherwise"); return head; }
                tpos++;
                s->otherwise = parse_stmts(0);
                if (parse_status) return head;
                if (cur()->type == T_BOUT) tpos++;
            }
        } else if (is_kw("spin")) {
            tpos++;
            if (cur()->type != T_IDENT) { parse_fail("expected a name after spin"); return head; }
            char *var = strdup(cur()->text); tpos++;
            if (is_kw("in")) {
                tpos++;
                s = stmt_new(S_SPIN_EACH);
                s->name = var;
                s->expr = parse_expr();
                if (!s->expr) return head;
            } else if (cur()->type == T_NUM || cur()->type == T_IDENT || cur()->type == T_FLOAT) {
                // count loop: spin i 1 to 5
                s = stmt_new(S_SPIN_COUNT);
                s->name = var;
                s->expr = parse_expr();
                if (!s->expr) return head;
                if (!is_kw("to")) { parse_fail("expected 'to' in spin"); return head; }
                tpos++;
                s->expr2 = parse_expr();
                if (!s->expr2) return head;
            } else {
                // while loop: spin age < 10  (condition starts at the var)
                // rewind: the var was the first term of the condition
                free(var);
                tpos--;
                s = stmt_new(S_SPIN_COND);
                s->expr = parse_expr();
                if (!s->expr) return head;
            }
            if (cur()->type != T_BIN) { parse_fail("expected '>>>' after spin"); return head; }
            tpos++;
            s->body = parse_stmts(0);
            if (parse_status) return head;
            if (cur()->type == T_BOUT) tpos++;
        } else if (is_kw("work")) {
            tpos++;
            if (cur()->type != T_IDENT) { parse_fail("expected a name after work"); return head; }
            s = stmt_new(S_WORK);
            s->name = strdup(cur()->text); tpos++;
            s->params = NULL; s->nparams = 0;
            while (cur()->type == T_IDENT) {
                s->params = realloc(s->params, sizeof(char *) * (s->nparams + 1));
                s->params[s->nparams++] = strdup(cur()->text);
                tpos++;
            }
            if (cur()->type != T_BIN) { parse_fail("expected '>>>' after work name and values"); return head; }
            tpos++;
            s->body = parse_stmts(0);
            if (parse_status) return head;
            if (cur()->type == T_BOUT) tpos++;
        } else if (is_kw("give")) {
            tpos++;
            s = stmt_new(S_GIVE);
            if (cur()->type == T_BOUT || cur()->type == T_EOF || is_kw("stop")) s->expr = NULL;
            else {
                s->expr = parse_expr();
                if (!s->expr) return head;
            }
        } else if (is_kw("halt")) { tpos++; s = stmt_new(S_HALT); }
        else if (is_kw("skip")) { tpos++; s = stmt_new(S_SKIP); }
        else if (is_kw("take")) {
            tpos++;
            if (cur()->type != T_IDENT) { parse_fail("expected a name after take"); return head; }
            s = stmt_new(S_TAKE);
            s->name = strdup(cur()->text); tpos++;
        } else if (is_kw("bring")) {
            tpos++;
            if (cur()->type != T_IDENT) { parse_fail("expected a module name after bring"); return head; }
            s = stmt_new(S_BRING);
            s->name = strdup(cur()->text); tpos++;
        } else {
            // assignment: expr -> target   OR   a bare expression statement
            Expr *e = parse_expr();
            if (!e) return head;
            if (cur()->type == T_ARROW) {
                tpos++;
                s = stmt_new(S_ASSIGN);
                s->expr = e;
                if (cur()->type == T_IDENT) {
                    s->target = expr_new(N_VAR);
                    s->target->name = strdup(cur()->text);
                    tpos++;
                    if (cur()->type == T_LBRACK) {
                        tpos++;
                        Expr *idx = parse_expr();
                        if (!idx) return head;
                        if (cur()->type != T_RBRACK) { parse_fail("expected ']'"); return head; }
                        tpos++;
                        Expr *ix = expr_new(N_INDEX);
                        ix->left = s->target; ix->right = idx;
                        s->target = ix;
                    }
                } else { parse_fail("expected a name after '->'"); return head; }
            } else {
                s = stmt_new(S_EXPR);
                s->expr = e;
            }
        }
        *tail = s;
        tail = &s->next;
        if (parse_status) break;
    }
    return head;
}

// ---------------- scopes & functions ----------------
typedef struct { char *name; Val *val; } Var;
typedef struct Scope Scope;
struct Scope {
    Var *vars; int n, cap;
    Scope *parent;
};
static Scope *scope_new(Scope *parent) {
    Scope *s = calloc(1, sizeof(Scope));
    s->parent = parent;
    return s;
}
static void scope_free(Scope *s) {
    for (int i = 0; i < s->n; i++) { free(s->vars[i].name); val_free(s->vars[i].val); }
    free(s->vars);
    free(s);
}
static Val *scope_get(Scope *s, const char *name) {
    for (Scope *p = s; p; p = p->parent)
        for (int i = 0; i < p->n; i++)
            if (strcmp(p->vars[i].name, name) == 0) return p->vars[i].val;
    return NULL;
}
// Set in the nearest scope that already has the name, else the current one.
static void scope_set(Scope *s, const char *name, Val *v) {
    for (Scope *p = s; p; p = p->parent)
        for (int i = 0; i < p->n; i++)
            if (strcmp(p->vars[i].name, name) == 0) { val_free(p->vars[i].val); p->vars[i].val = v; return; }
    if (s->n >= s->cap) { s->cap = s->cap ? s->cap * 2 : 16; s->vars = realloc(s->vars, sizeof(Var) * s->cap); }
    s->vars[s->n].name = strdup(name);
    s->vars[s->n].val = v;
    s->n++;
}
typedef struct { char *name; char **params; int nparams; Stmt *body; } Func;
static Func *funcs = NULL;
static int nfuncs = 0, capfuncs = 0;
static Func *func_find(const char *name) {
    for (int i = 0; i < nfuncs; i++)
        if (strcmp(funcs[i].name, name) == 0) return &funcs[i];
    return NULL;
}
static void func_define(const char *name, char **params, int nparams, Stmt *body) {
    Func *f = func_find(name);
    if (!f) {
        if (nfuncs >= capfuncs) { capfuncs = capfuncs ? capfuncs * 2 : 16; funcs = realloc(funcs, sizeof(Func) * capfuncs); }
        f = &funcs[nfuncs++];
        f->name = strdup(name);
    }
    f->params = params; f->nparams = nparams; f->body = body;
}

// ---------------- evaluation ----------------
typedef enum { EX_OK, EX_RETURN, EX_BREAK, EX_CONT } ExStatus;
typedef struct { ExStatus status; Val *ret; } ExRes;
static Scope *interp_globals = NULL;
static char **prog_args = NULL;
static int nprog_args = 0;
static char interp_src_dir[1024] = ".";
static char *loaded_modules[64];
static int nloaded_modules = 0;

static Val *eval_expr(Expr *e, Scope *scope);
static ExRes exec_stmts(Stmt *s, Scope *scope);
static Val *call_user(Func *f, Val **args, int nargs, Scope *caller);

static Val *eval_bin(const char *op, Val *l, Val *r) {
    if (strcmp(op, "also") == 0) return val_bool(val_is_true(l) && val_is_true(r));
    if (strcmp(op, "either") == 0) return val_bool(val_is_true(l) || val_is_true(r));
    if (strcmp(op, "+") == 0) {
        if (l->t == V_TEXT || r->t == V_TEXT) {
            char *a = val_to_str(l), *b = val_to_str(r);
            size_t n = strlen(a) + strlen(b) + 1;
            char *o = malloc(n); snprintf(o, n, "%s%s", a, b);
            free(a); free(b);
            Val *v = val_text(o); free(o);
            return v;
        }
        if (l->t == V_LIST && r->t == V_LIST) {
            Val *v = val_new(V_LIST);
            for (int i = 0; i < l->len; i++) list_push(v, val_copy(l->items[i]));
            for (int i = 0; i < r->len; i++) list_push(v, val_copy(r->items[i]));
            return v;
        }
        if (l->t == V_FLOAT || r->t == V_FLOAT) return val_float(val_as_float(l) + val_as_float(r));
        return val_num(l->num + r->num);
    }
    if (strcmp(op, "-") == 0) {
        if (l->t == V_FLOAT || r->t == V_FLOAT) return val_float(val_as_float(l) - val_as_float(r));
        return val_num(l->num - r->num);
    }
    if (strcmp(op, "*") == 0) {
        if (l->t == V_FLOAT || r->t == V_FLOAT) return val_float(val_as_float(l) * val_as_float(r));
        return val_num(l->num * r->num);
    }
    if (strcmp(op, "/") == 0) {
        if (l->t == V_FLOAT || r->t == V_FLOAT) {
            double d = val_as_float(r);
            if (d == 0) interp_error("division by zero");
            return val_float(val_as_float(l) / d);
        }
        if (r->num == 0) interp_error("division by zero");
        return val_num(l->num / r->num);
    }
    if (strcmp(op, "%") == 0) {
        if (r->num == 0) interp_error("division by zero");
        return val_num(l->num % r->num);
    }
    if (strcmp(op, "==") == 0 || strcmp(op, "!=") == 0) {
        int eq = 0;
        if ((l->t == V_NUM || l->t == V_FLOAT) && (r->t == V_NUM || r->t == V_FLOAT))
            eq = val_as_float(l) == val_as_float(r);
        else if (l->t == V_TEXT && r->t == V_TEXT) eq = strcmp(l->str, r->str) == 0;
        else if (l->t == V_BOOL && r->t == V_BOOL) eq = l->boolean == r->boolean;
        else if (l->t == V_NONE && r->t == V_NONE) eq = 1;
        else if (l->t == V_LIST && r->t == V_LIST && l->len == r->len) {
            eq = 1;
            for (int i = 0; i < l->len && eq; i++) {
                Val *a = eval_bin("==", l->items[i], r->items[i]);
                eq = val_is_true(a); val_free(a);
            }
        } else if (l->t == V_DICT && r->t == V_DICT && l->nents == r->nents) {
            eq = 1;
            for (int i = 0; i < l->nents && eq; i++) {
                Val *rv = dict_get(r, l->ents[i].key);
                if (!rv) { eq = 0; break; }
                Val *a = eval_bin("==", l->ents[i].val, rv);
                eq = val_is_true(a); val_free(a);
            }
        }
        return val_bool(strcmp(op, "==") == 0 ? eq : !eq);
    }
    if (strcmp(op, "<") == 0 || strcmp(op, ">") == 0 || strcmp(op, "<=") == 0 || strcmp(op, ">=") == 0) {
        int c = 0;
        if ((l->t == V_NUM || l->t == V_FLOAT) && (r->t == V_NUM || r->t == V_FLOAT)) {
            double a = val_as_float(l), b = val_as_float(r);
            c = a < b ? -1 : (a > b ? 1 : 0);
        } else if (l->t == V_TEXT && r->t == V_TEXT) {
            c = strcmp(l->str, r->str);
        } else interp_error("cannot compare these values");
        int res = 0;
        if (strcmp(op, "<") == 0) res = c < 0;
        else if (strcmp(op, ">") == 0) res = c > 0;
        else if (strcmp(op, "<=") == 0) res = c <= 0;
        else res = c >= 0;
        return val_bool(res);
    }
    interp_error("unknown operator");
    return val_none();
}

static Val *eval_index(Val *base, Val *idx) {
    if (base->t == V_LIST) {
        if (idx->t != V_NUM) interp_error("list index must be a number");
        long long i = idx->num;
        if (i < 0) i += base->len;
        if (i < 0 || i >= base->len) interp_error("list index out of range (0..63)");
        return val_copy(base->items[i]);
    }
    if (base->t == V_TEXT) {
        if (idx->t != V_NUM) interp_error("text index must be a number");
        long long i = idx->num;
        size_t n = strlen(base->str);
        if (i < 0) i += (long long)n;
        if (i < 0 || i >= (long long)n) interp_error("text index out of range");
        char s[2] = {base->str[i], 0};
        return val_text(s);
    }
    if (base->t == V_DICT) {
        if (idx->t != V_TEXT) interp_error("dict key must be text");
        Val *v = dict_get(base, idx->str);
        if (!v) interp_error("no such key in dict");
        return val_copy(v);
    }
    interp_error("cannot index this value");
    return val_none();
}
static void assign_index(Val *base, Val *idx, Val *v) {
    if (base->t == V_LIST) {
        if (idx->t != V_NUM) interp_error("list index must be a number");
        long long i = idx->num;
        if (i < 0) i += base->len;
        if (i < 0 || i >= base->len) interp_error("list index out of range (0..63)");
        val_free(base->items[i]);
        base->items[i] = val_copy(v);
        return;
    }
    if (base->t == V_DICT) {
        if (idx->t != V_TEXT) interp_error("dict key must be text");
        dict_set(base, idx->str, val_copy(v));
        return;
    }
    interp_error("cannot assign to this value");
}

static Val *eval_expr(Expr *e, Scope *scope);
static Val *call_builtin(const char *name, Val **args, int nargs, Scope *scope);

static Val *eval_expr(Expr *e, Scope *scope) {
    if (!e) return val_none();
    switch (e->kind) {
        case N_NUM: return val_num(e->num);
        case N_FLOAT: return val_float(e->flt);
        case N_STR: return val_text(e->str);
        case N_BOOL: return val_bool(e->num != 0);
        case N_LIST: {
            Val *v = val_new(V_LIST);
            for (int i = 0; i < e->nargs; i++) list_push(v, eval_expr(e->args[i], scope));
            return v;
        }
        case N_DICT: {
            Val *v = val_new(V_DICT);
            for (int i = 0; i < e->nargs; i++) dict_set(v, e->keys[i], eval_expr(e->args[i], scope));
            return v;
        }
        case N_VAR: {
            Val *v = scope_get(scope, e->name);
            if (!v) { char m[160]; snprintf(m, sizeof(m), "no value named '%s'", e->name); interp_error(m); }
            return val_copy(v);
        }
        case N_INDEX: {
            Val *b = eval_expr(e->left, scope);
            Val *ix = eval_expr(e->right, scope);
            Val *r = eval_index(b, ix);
            val_free(b); val_free(ix);
            return r;
        }
        case N_UNARY: {
            Val *v = eval_expr(e->left, scope);
            if (v->t == V_FLOAT) { double d = -v->flt; val_free(v); return val_float(d); }
            if (v->t == V_NUM) { long long n = -v->num; val_free(v); return val_num(n); }
            interp_error("cannot negate this value");
            return val_none();
        }
        case N_BIN: {
            // also / either short-circuit
            if (strcmp(e->str, "also") == 0) {
                Val *l = eval_expr(e->left, scope);
                if (!val_is_true(l)) { val_free(l); return val_bool(0); }
                Val *r = eval_expr(e->right, scope);
                int t = val_is_true(r); val_free(l); val_free(r);
                return val_bool(t);
            }
            if (strcmp(e->str, "either") == 0) {
                Val *l = eval_expr(e->left, scope);
                if (val_is_true(l)) { val_free(l); return val_bool(1); }
                Val *r = eval_expr(e->right, scope);
                int t = val_is_true(r); val_free(l); val_free(r);
                return val_bool(t);
            }
            Val *l = eval_expr(e->left, scope);
            Val *r = eval_expr(e->right, scope);
            Val *res = eval_bin(e->str, l, r);
            val_free(l); val_free(r);
            return res;
        }
        case N_CALL: {
            Val **args = NULL;
            if (e->nargs > 0) {
                args = malloc(sizeof(Val *) * e->nargs);
                for (int i = 0; i < e->nargs; i++) {
                    // A plain variable is passed as-is (not a copy), so
                    // push!/pop! change the real list. Everything else
                    // is evaluated fresh. Builtins never store arg
                    // pointers except by copying, so this is safe.
                    if (e->args[i]->kind == N_VAR) {
                        Val *real = scope_get(scope, e->args[i]->name);
                        if (!real) { char m[160]; snprintf(m, sizeof(m), "no value named '%s'", e->args[i]->name); interp_error(m); }
                        args[i] = real;
                    } else args[i] = eval_expr(e->args[i], scope);
                }
            }
            Val *b = call_builtin(e->name, args, e->nargs, scope);
            if (b) {
                for (int i = 0; i < e->nargs; i++) if (e->args[i]->kind != N_VAR) val_free(args[i]);
                free(args);
                return b;
            }
            Func *f = func_find(e->name);
            if (!f) { char m[160]; snprintf(m, sizeof(m), "no work named '%s'", e->name); interp_error(m); }
            Val *r = call_user(f, args, e->nargs, scope);
            for (int i = 0; i < e->nargs; i++) if (e->args[i]->kind != N_VAR) val_free(args[i]);
            free(args);
            return r;
        }
    }
    return val_none();
}
static Val *call_user(Func *f, Val **args, int nargs, Scope *caller) {
    (void)caller;
    Scope *s = scope_new(interp_globals);
    for (int i = 0; i < f->nparams; i++) {
        Val *v = i < nargs ? val_copy(args[i]) : val_none();
        scope_set(s, f->params[i], v);
    }
    ExRes r = exec_stmts(f->body, s);
    Val *ret = r.status == EX_RETURN ? (r.ret ? r.ret : val_none()) : val_none();
    scope_free(s);
    return ret;
}

// ---------------- statement execution ----------------
static char *read_whole_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1);
    if (fread(b, 1, (size_t)n, f) != (size_t)n) {}
    b[n] = '\0';
    fclose(f);
    return b;
}
static void interp_bring(const char *name) {
    for (int i = 0; i < nloaded_modules; i++)
        if (strcmp(loaded_modules[i], name) == 0) return;
    if (nloaded_modules < 64) loaded_modules[nloaded_modules++] = strdup(name);
    char path[1400];
    const char *home = getenv("HOME");
    char cands[8][1200];
    snprintf(cands[0], sizeof(cands[0]), "%s/stdlib/%s.velo", interp_src_dir, name);
    snprintf(cands[1], sizeof(cands[1]), "%s/../stdlib/%s.velo", interp_src_dir, name);
    snprintf(cands[2], sizeof(cands[2]), "%s/packages/%s.velo", interp_src_dir, name);
    snprintf(cands[3], sizeof(cands[3]), "%s/../packages/%s.velo", interp_src_dir, name);
    snprintf(cands[4], sizeof(cands[4]), "./stdlib/%s.velo", name);
    snprintf(cands[5], sizeof(cands[5]), "./packages/%s.velo", name);
    snprintf(cands[6], sizeof(cands[6]), "%s/workspace/velo-language/v6/stdlib/%s.velo", home ? home : "", name);
    snprintf(cands[7], sizeof(cands[7]), "%s/workspace/velo-language/v5/stdlib/%s.velo", home ? home : "", name);
    const char *found = NULL;
    for (int i = 0; i < 8; i++) {
        FILE *f = fopen(cands[i], "rb");
        if (f) { fclose(f); found = cands[i]; break; }
    }
    if (!found) { char m[256]; snprintf(m, sizeof(m), "no module named '%s'", name); interp_error(m); }
    snprintf(path, sizeof(path), "%s", found);
    char *src = read_whole_file(path);
    if (!src) interp_error("could not read module");
    int saved_status = parse_status;
    parse_status = 0;
    if (!lex_all(src)) { free(src); parse_status = saved_status; interp_error("module ends mid-word"); }
    Stmt *mod = parse_stmts(1);
    parse_status = saved_status;
    free(src);
    if (!mod) return;
    ExRes r = exec_stmts(mod, interp_globals);
    (void)r;
}

static ExRes exec_stmts(Stmt *s, Scope *scope) {
    ExRes res; res.status = EX_OK; res.ret = NULL;
    while (s) {
        switch (s->kind) {
            case S_SHOW: {
                Val *v = eval_expr(s->expr, scope);
                char *t = val_to_str(v);
                printf("%s\n", t);
                free(t); val_free(v);
                break;
            }
            case S_ASSIGN: {
                Val *v = eval_expr(s->expr, scope);
                if (s->target->kind == N_VAR) {
                    scope_set(scope, s->target->name, val_copy(v));
                } else if (s->target->kind == N_INDEX) {
                    Val *b = eval_expr(s->target->left, scope);
                    Val *ix = eval_expr(s->target->right, scope);
                    // assign into the real container, not a copy
                    Val *real = NULL;
                    if (s->target->left->kind == N_VAR) real = scope_get(scope, s->target->left->name);
                    if (real) assign_index(real, ix, v);
                    else { val_free(b); val_free(ix); interp_error("cannot assign to this value"); }
                    val_free(b); val_free(ix);
                }
                val_free(v);
                break;
            }
            case S_WHEN: {
                Val *c = eval_expr(s->expr, scope);
                int t = val_is_true(c); val_free(c);
                ExRes r = t ? exec_stmts(s->body, scope)
                            : (s->otherwise ? exec_stmts(s->otherwise, scope) : res);
                if (r.status != EX_OK) return r;
                break;
            }
            case S_SPIN_COUNT: {
                Val *a = eval_expr(s->expr, scope);
                Val *b = eval_expr(s->expr2, scope);
                long long from = a->t == V_NUM ? a->num : (long long)val_as_float(a);
                long long to = b->t == V_NUM ? b->num : (long long)val_as_float(b);
                val_free(a); val_free(b);
                for (long long i = from; i <= to; i++) {
                    scope_set(scope, s->name, val_num(i));
                    ExRes r = exec_stmts(s->body, scope);
                    if (r.status == EX_BREAK) break;
                    if (r.status == EX_CONT) continue;
                    if (r.status != EX_OK) return r;
                }
                break;
            }
            case S_SPIN_COND: {
                while (1) {
                    Val *c = eval_expr(s->expr, scope);
                    int t = val_is_true(c); val_free(c);
                    if (!t) break;
                    ExRes r = exec_stmts(s->body, scope);
                    if (r.status == EX_BREAK) break;
                    if (r.status == EX_CONT) continue;
                    if (r.status != EX_OK) return r;
                }
                break;
            }
            case S_SPIN_EACH: {
                Val *l = eval_expr(s->expr, scope);
                if (l->t != V_LIST) { val_free(l); interp_error("spin in needs a list"); }
                for (int i = 0; i < l->len; i++) {
                    scope_set(scope, s->name, val_copy(l->items[i]));
                    ExRes r = exec_stmts(s->body, scope);
                    if (r.status == EX_BREAK) break;
                    if (r.status == EX_CONT) continue;
                    if (r.status != EX_OK) { val_free(l); return r; }
                }
                val_free(l);
                break;
            }
            case S_WORK:
                func_define(s->name, s->params, s->nparams, s->body);
                break;
            case S_GIVE: {
                res.status = EX_RETURN;
                res.ret = s->expr ? eval_expr(s->expr, scope) : val_none();
                return res;
            }
            case S_HALT: res.status = EX_BREAK; return res;
            case S_SKIP: res.status = EX_CONT; return res;
            case S_TAKE: {
                Val *old = scope_get(scope, s->name);
                char line[1024];
                if (!fgets(line, sizeof(line), stdin)) line[0] = '\0';
                line[strcspn(line, "\n")] = '\0';
                if (old && old->t == V_TEXT) scope_set(scope, s->name, val_text(line));
                else {
                    char *end = NULL;
                    double d = strtod(line, &end);
                    if (end && *end == '\0' && strchr(line, '.')) scope_set(scope, s->name, val_float(d));
                    else scope_set(scope, s->name, val_num(strtoll(line, NULL, 10)));
                }
                break;
            }
            case S_BRING:
                interp_bring(s->name);
                break;
            case S_EXPR: {
                Val *v = eval_expr(s->expr, scope);
                val_free(v);
                break;
            }
        }
        s = s->next;
    }
    return res;
}

// ---------------- builtins ----------------
#define NEEDARGS(n) do { if (nargs < (n)) { interp_error("not enough values for this call"); return val_none(); } } while (0)
static const char *arg_text(Val *v) { return v->t == V_TEXT ? v->str : NULL; }
static long long arg_num(Val *v) {
    if (v->t == V_NUM) return v->num;
    if (v->t == V_FLOAT) return (long long)v->flt;
    return 0;
}
static int write_file(const char *path, const char *text, const char *mode) {
    FILE *f = fopen(path, mode);
    if (!f) return 0;
    fputs(text, f);
    fclose(f);
    return 1;
}
static char *json_stringify(Val *v);
static Val *json_parse_value(const char **p);

static Val *call_builtin(const char *name, Val **args, int nargs, Scope *scope) {
    (void)scope;
    // --- time / random / files (same as the compiler) ---
    if (strcmp(name, "now") == 0) return val_num((long long)time(NULL));
    if (strcmp(name, "roll") == 0) {
        NEEDARGS(1);
        long long n = arg_num(args[0]);
        if (n < 1) interp_error("roll! needs a number above 0");
        return val_num(rand() % n);
    }
    if (strcmp(name, "text_len") == 0 || strcmp(name, "len") == 0) {
        NEEDARGS(1);
        if (args[0]->t == V_TEXT) return val_num((long long)strlen(args[0]->str));
        if (args[0]->t == V_LIST) return val_num(args[0]->len);
        if (args[0]->t == V_DICT) return val_num(args[0]->nents);
        interp_error("len! needs text, a list or a dict");
    }
    if (strcmp(name, "save_text") == 0) {
        NEEDARGS(2);
        char *t = val_to_str(args[1]);
        int ok = write_file(arg_text(args[0]), t, "w");
        free(t);
        return val_num(ok);
    }
    if (strcmp(name, "append_text") == 0) {
        NEEDARGS(2);
        char *t = val_to_str(args[1]);
        int ok = write_file(arg_text(args[0]), t, "a");
        free(t);
        return val_num(ok);
    }
    if (strcmp(name, "load_text") == 0) {
        NEEDARGS(1);
        char *s = read_whole_file(arg_text(args[0]));
        if (!s) return val_text("");
        Val *v = val_text(s); free(s);
        return v;
    }
    if (strcmp(name, "save_num") == 0) {
        NEEDARGS(2);
        char buf[64]; snprintf(buf, sizeof(buf), "%lld", arg_num(args[1]));
        return val_num(write_file(arg_text(args[0]), buf, "w"));
    }
    if (strcmp(name, "load_num") == 0) {
        NEEDARGS(1);
        char *s = read_whole_file(arg_text(args[0]));
        if (!s) return val_num(0);
        Val *v = val_num(strtoll(s, NULL, 10)); free(s);
        return v;
    }
    if (strcmp(name, "upper") == 0) {
        NEEDARGS(1);
        char *s = velo_upper(arg_text(args[0]));
        Val *v = val_text(s); free(s);
        return v;
    }
    if (strcmp(name, "lower") == 0) {
        NEEDARGS(1);
        char *s = velo_lower(arg_text(args[0]));
        Val *v = val_text(s); free(s);
        return v;
    }
    if (strcmp(name, "sleep") == 0) { NEEDARGS(1); return val_num(velo_sleep(arg_num(args[0]))); }
    if (strcmp(name, "exists") == 0) { NEEDARGS(1); return val_num(velo_exists(arg_text(args[0]))); }
    if (strcmp(name, "fetch") == 0) {
        NEEDARGS(1);
        char *s = velo_fetch(arg_text(args[0]));
        Val *v = val_text(s ? s : ""); free(s);
        return v;
    }
    if (strcmp(name, "serve") == 0) {
        NEEDARGS(2);
        return val_num(velo_serve(arg_num(args[0]), arg_text(args[1])));
    }
    if (strcmp(name, "js") == 0) {
        NEEDARGS(1);
        char *s = velo_js(arg_text(args[0]));
        Val *v = val_text(s ? s : ""); free(s);
        return v;
    }
    if (strcmp(name, "py") == 0) {
        NEEDARGS(1);
        char *s = velo_py(arg_text(args[0]));
        Val *v = val_text(s ? s : ""); free(s);
        return v;
    }
    if (strcmp(name, "php") == 0) {
        NEEDARGS(1);
        char *s = velo_php(arg_text(args[0]));
        Val *v = val_text(s ? s : ""); free(s);
        return v;
    }
    if (strcmp(name, "cmd") == 0) {
        NEEDARGS(1);
        char *s = velo_cmd(arg_text(args[0]));
        Val *v = val_text(s ? s : ""); free(s);
        return v;
    }
    // --- new: text ---
    if (strcmp(name, "split") == 0) {
        NEEDARGS(2);
        const char *s = arg_text(args[0]), *sep = arg_text(args[1]);
        Val *v = val_new(V_LIST);
        if (!sep || !sep[0]) { list_push(v, val_text(s)); return v; }
        const char *p = s;
        while (1) {
            const char *hit = strstr(p, sep);
            if (!hit) { list_push(v, val_text(p)); break; }
            list_push(v, val_text_n(p, (size_t)(hit - p)));
            p = hit + strlen(sep);
        }
        return v;
    }
    if (strcmp(name, "join") == 0) {
        NEEDARGS(2);
        const char *sep = arg_text(args[0]);
        Val *list = args[1];
        if (list->t != V_LIST) interp_error("join! needs a list");
        size_t cap = 64, len = 0;
        char *out = malloc(cap); out[0] = '\0';
        for (int i = 0; i < list->len; i++) {
            char *s = val_to_str(list->items[i]);
            size_t need = len + strlen(s) + (i ? strlen(sep) : 0) + 1;
            if (need > cap) { cap = need * 2; out = realloc(out, cap); }
            if (i) strcat(out, sep);
            strcat(out, s); len += strlen(s) + (i ? strlen(sep) : 0);
            free(s);
        }
        Val *v = val_text(out); free(out);
        return v;
    }
    if (strcmp(name, "replace") == 0) {
        NEEDARGS(3);
        const char *s = arg_text(args[0]), *old = arg_text(args[1]), *nw = arg_text(args[2]);
        if (!old || !old[0]) return val_text(s);
        size_t cap = strlen(s) + 64, len = 0;
        char *out = malloc(cap); out[0] = '\0';
        const char *p = s;
        while (1) {
            const char *hit = strstr(p, old);
            if (!hit) { size_t n = strlen(p); if (len + n + 1 > cap) { cap = len + n + 64; out = realloc(out, cap); } strcat(out, p); break; }
            size_t n = (size_t)(hit - p);
            if (len + n + strlen(nw) + 1 > cap) { cap = (len + n + strlen(nw)) * 2 + 64; out = realloc(out, cap); }
            strncat(out, p, n); strcat(out, nw); len += n + strlen(nw);
            p = hit + strlen(old);
        }
        Val *v = val_text(out); free(out);
        return v;
    }
    if (strcmp(name, "find") == 0) {
        NEEDARGS(2);
        const char *hit = strstr(arg_text(args[0]), arg_text(args[1]));
        return val_num(hit ? (long long)(hit - arg_text(args[0])) : -1);
    }
    if (strcmp(name, "trim") == 0) {
        NEEDARGS(1);
        const char *s = arg_text(args[0]);
        while (*s && isspace((unsigned char)*s)) s++;
        size_t n = strlen(s);
        while (n > 0 && isspace((unsigned char)s[n-1])) n--;
        return val_text_n(s, n);
    }
    if (strcmp(name, "slice") == 0) {
        NEEDARGS(3);
        long long a = arg_num(args[1]), b = arg_num(args[2]);
        if (args[0]->t == V_TEXT) {
            size_t n = strlen(args[0]->str);
            if (a < 0) a += (long long)n;
            if (b < 0) b += (long long)n;
            if (a < 0) a = 0; if (b > (long long)n) b = (long long)n;
            if (b < a) b = a;
            return val_text_n(args[0]->str + a, (size_t)(b - a));
        }
        if (args[0]->t == V_LIST) {
            if (a < 0) a += args[0]->len;
            if (b < 0) b += args[0]->len;
            if (a < 0) a = 0; if (b > args[0]->len) b = args[0]->len;
            if (b < a) b = a;
            Val *v = val_new(V_LIST);
            for (long long i = a; i < b; i++) list_push(v, val_copy(args[0]->items[i]));
            return v;
        }
        interp_error("slice! needs text or a list");
    }
    // --- new: lists ---
    if (strcmp(name, "push") == 0) {
        NEEDARGS(2);
        if (args[0]->t != V_LIST) interp_error("push! needs a list");
        list_push(args[0], val_copy(args[1]));
        return val_copy(args[0]);
    }
    if (strcmp(name, "pop") == 0) {
        NEEDARGS(1);
        if (args[0]->t != V_LIST) interp_error("pop! needs a list");
        if (args[0]->len == 0) interp_error("pop! from an empty list");
        Val *v = args[0]->items[--args[0]->len];
        return v;
    }
    if (strcmp(name, "sort") == 0) {
        NEEDARGS(1);
        if (args[0]->t != V_LIST) interp_error("sort! needs a list");
        Val *v = val_copy(args[0]);
        for (int i = 0; i < v->len; i++)
            for (int j = i + 1; j < v->len; j++) {
                Val *c = eval_bin(">", v->items[i], v->items[j]);
                int swap = val_is_true(c); val_free(c);
                if (swap) { Val *t = v->items[i]; v->items[i] = v->items[j]; v->items[j] = t; }
            }
        return v;
    }
    if (strcmp(name, "reverse") == 0) {
        NEEDARGS(1);
        if (args[0]->t != V_LIST) interp_error("reverse! needs a list");
        Val *v = val_new(V_LIST);
        for (int i = args[0]->len - 1; i >= 0; i--) list_push(v, val_copy(args[0]->items[i]));
        return v;
    }
    if (strcmp(name, "has") == 0) {
        NEEDARGS(2);
        if (args[0]->t != V_LIST) interp_error("has! needs a list");
        for (int i = 0; i < args[0]->len; i++) {
            Val *c = eval_bin("==", args[0]->items[i], args[1]);
            int eq = val_is_true(c); val_free(c);
            if (eq) return val_bool(1);
        }
        return val_bool(0);
    }
    if (strcmp(name, "sum") == 0) {
        NEEDARGS(1);
        if (args[0]->t != V_LIST) interp_error("sum! needs a list");
        int fl = 0; double d = 0; long long n = 0;
        for (int i = 0; i < args[0]->len; i++) {
            Val *it = args[0]->items[i];
            if (it->t == V_FLOAT) { fl = 1; d += it->flt; }
            else if (it->t == V_NUM) { d += it->num; n += it->num; }
            else interp_error("sum! needs numbers");
        }
        return fl ? val_float(d) : val_num(n);
    }
    // --- new: dicts ---
    if (strcmp(name, "keys") == 0) {
        NEEDARGS(1);
        if (args[0]->t != V_DICT) interp_error("keys! needs a dict");
        Val *v = val_new(V_LIST);
        for (int i = 0; i < args[0]->nents; i++) list_push(v, val_text(args[0]->ents[i].key));
        return v;
    }
    if (strcmp(name, "values") == 0) {
        NEEDARGS(1);
        if (args[0]->t != V_DICT) interp_error("values! needs a dict");
        Val *v = val_new(V_LIST);
        for (int i = 0; i < args[0]->nents; i++) list_push(v, val_copy(args[0]->ents[i].val));
        return v;
    }
    if (strcmp(name, "has_key") == 0) {
        NEEDARGS(2);
        if (args[0]->t != V_DICT) interp_error("has_key! needs a dict");
        return val_bool(dict_get(args[0], arg_text(args[1])) != NULL);
    }
    // --- new: numbers / math ---
    if (strcmp(name, "abs") == 0) {
        NEEDARGS(1);
        if (args[0]->t == V_FLOAT) return val_float(fabs(args[0]->flt));
        return val_num(args[0]->num < 0 ? -args[0]->num : args[0]->num);
    }
    if (strcmp(name, "pow") == 0) {
        NEEDARGS(2);
        return val_float(pow(val_as_float(args[0]), val_as_float(args[1])));
    }
    if (strcmp(name, "sqrt") == 0) { NEEDARGS(1); return val_float(sqrt(val_as_float(args[0]))); }
    if (strcmp(name, "sin") == 0) { NEEDARGS(1); return val_float(sin(val_as_float(args[0]))); }
    if (strcmp(name, "cos") == 0) { NEEDARGS(1); return val_float(cos(val_as_float(args[0]))); }
    if (strcmp(name, "log") == 0) { NEEDARGS(1); return val_float(log(val_as_float(args[0]))); }
    if (strcmp(name, "exp") == 0) { NEEDARGS(1); return val_float(exp(val_as_float(args[0]))); }
    if (strcmp(name, "floor") == 0) { NEEDARGS(1); return val_num((long long)floor(val_as_float(args[0]))); }
    if (strcmp(name, "ceil") == 0) { NEEDARGS(1); return val_num((long long)ceil(val_as_float(args[0]))); }
    // --- new: time / system / types ---
    if (strcmp(name, "date") == 0) {
        time_t t = time(NULL);
        struct tm *tm = localtime(&t);
        char buf[64];
        strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", tm);
        return val_text(buf);
    }
    if (strcmp(name, "args") == 0) {
        Val *v = val_new(V_LIST);
        for (int i = 0; i < nprog_args; i++) list_push(v, val_text(prog_args[i]));
        return v;
    }
    if (strcmp(name, "env") == 0) {
        NEEDARGS(1);
        const char *e = getenv(arg_text(args[0]));
        return val_text(e ? e : "");
    }
    if (strcmp(name, "type") == 0) {
        NEEDARGS(1);
        switch (args[0]->t) {
            case V_NUM: return val_text("number");
            case V_FLOAT: return val_text("float");
            case V_TEXT: return val_text("text");
            case V_LIST: return val_text("list");
            case V_DICT: return val_text("dict");
            case V_BOOL: return val_text("yes/no");
            default: return val_text("none");
        }
    }
    if (strcmp(name, "str") == 0) {
        NEEDARGS(1);
        char *s = val_to_str(args[0]);
        Val *v = val_text(s); free(s);
        return v;
    }
    if (strcmp(name, "num") == 0) {
        NEEDARGS(1);
        if (args[0]->t == V_TEXT) return val_num(strtoll(args[0]->str, NULL, 10));
        return val_num(arg_num(args[0]));
    }
    if (strcmp(name, "float") == 0) {
        NEEDARGS(1);
        if (args[0]->t == V_TEXT) return val_float(strtod(args[0]->str, NULL));
        return val_float(val_as_float(args[0]));
    }
    // --- new: JSON ---
    if (strcmp(name, "json_parse") == 0) {
        NEEDARGS(1);
        const char *p = arg_text(args[0]);
        Val *v = json_parse_value(&p);
        if (!v) interp_error("bad JSON text");
        return v;
    }
    if (strcmp(name, "json_show") == 0) {
        NEEDARGS(1);
        char *s = json_stringify(args[0]);
        Val *v = val_text(s); free(s);
        return v;
    }
    return NULL; // not a builtin - try a user work
}
static char *json_stringify(Val *v) {
    switch (v->t) {
        case V_NUM: { char b[32]; snprintf(b, sizeof(b), "%lld", v->num); return strdup(b); }
        case V_FLOAT: { char b[32]; snprintf(b, sizeof(b), "%g", v->flt); return strdup(b); }
        case V_BOOL: return strdup(v->boolean ? "true" : "false");
        case V_NONE: return strdup("null");
        case V_TEXT: {
            size_t cap = strlen(v->str) * 2 + 8, len = 0;
            char *o = malloc(cap); o[0] = '"'; len = 1; o[len] = '\0';
            for (const char *p = v->str; *p; p++) {
                char esc[3] = {0};
                if (*p == '"') strcpy(esc, "\\\"");
                else if (*p == '\\') strcpy(esc, "\\\\");
                else if (*p == '\n') strcpy(esc, "\\n");
                else if (*p == '\t') strcpy(esc, "\\t");
                else { esc[0] = *p; }
                size_t n = strlen(esc);
                if (len + n + 2 > cap) { cap = (len + n + 2) * 2; o = realloc(o, cap); }
                strcat(o, esc); len += n;
            }
            strcat(o, "\"");
            return o;
        }
        case V_LIST: {
            size_t cap = 64, len = 0;
            char *o = malloc(cap); o[0] = '['; o[1] = '\0'; len = 1;
            for (int i = 0; i < v->len; i++) {
                char *s = json_stringify(v->items[i]);
                size_t n = strlen(s) + (i ? 1 : 0) + 1;
                if (len + n + 1 > cap) { cap = (len + n + 1) * 2; o = realloc(o, cap); }
                if (i) strcat(o, ",");
                strcat(o, s); len += strlen(s) + (i ? 1 : 0);
                free(s);
            }
            strcat(o, "]");
            return o;
        }
        case V_DICT: {
            size_t cap = 64, len = 0;
            char *o = malloc(cap); o[0] = '{'; o[1] = '\0'; len = 1;
            for (int i = 0; i < v->nents; i++) {
                Val *k = val_text(v->ents[i].key);
                char *ks = json_stringify(k); val_free(k);
                char *vs = json_stringify(v->ents[i].val);
                size_t n = strlen(ks) + strlen(vs) + (i ? 1 : 0) + 2;
                if (len + n + 1 > cap) { cap = (len + n + 1) * 2; o = realloc(o, cap); }
                if (i) strcat(o, ",");
                strcat(o, ks); strcat(o, ":"); strcat(o, vs);
                len += strlen(ks) + 1 + strlen(vs) + (i ? 1 : 0);
                free(ks); free(vs);
            }
            strcat(o, "}");
            return o;
        }
    }
    return strdup("null");
}
static void json_skip_ws(const char **p) { while (**p == ' ' || **p == '\t' || **p == '\n' || **p == '\r') (*p)++; }
static Val *json_parse_value(const char **p) {
    json_skip_ws(p);
    if (**p == '{') {
        (*p)++;
        Val *v = val_new(V_DICT);
        json_skip_ws(p);
        if (**p == '}') { (*p)++; return v; }
        while (1) {
            json_skip_ws(p);
            if (**p != '"') { val_free(v); return NULL; }
            (*p)++;
            char key[256]; int n = 0;
            while (**p && **p != '"') {
                if (**p == '\\' && (*p)[1]) { (*p)++; if (**p == 'n') key[n++] = '\n'; else key[n++] = **p; (*p)++; }
                else key[n++] = *(*p)++;
                if (n >= 250) break;
            }
            key[n] = '\0';
            if (**p == '"') (*p)++;
            json_skip_ws(p);
            if (**p != ':') { val_free(v); return NULL; }
            (*p)++;
            Val *val = json_parse_value(p);
            if (!val) { val_free(v); return NULL; }
            dict_set(v, key, val);
            json_skip_ws(p);
            if (**p == ',') { (*p)++; continue; }
            if (**p == '}') { (*p)++; return v; }
            val_free(v); return NULL;
        }
    }
    if (**p == '[') {
        (*p)++;
        Val *v = val_new(V_LIST);
        json_skip_ws(p);
        if (**p == ']') { (*p)++; return v; }
        while (1) {
            Val *it = json_parse_value(p);
            if (!it) { val_free(v); return NULL; }
            list_push(v, it);
            json_skip_ws(p);
            if (**p == ',') { (*p)++; continue; }
            if (**p == ']') { (*p)++; return v; }
            val_free(v); return NULL;
        }
    }
    if (**p == '"') {
        (*p)++;
        char buf[1024]; int n = 0;
        while (**p && **p != '"') {
            if (**p == '\\' && (*p)[1]) { (*p)++; if (**p == 'n') buf[n++] = '\n'; else if (**p == 't') buf[n++] = '\t'; else buf[n++] = **p; (*p)++; }
            else buf[n++] = *(*p)++;
            if (n >= 1000) break;
        }
        buf[n] = '\0';
        if (**p == '"') (*p)++;
        return val_text(buf);
    }
    if (strncmp(*p, "true", 4) == 0) { *p += 4; return val_bool(1); }
    if (strncmp(*p, "false", 5) == 0) { *p += 5; return val_bool(0); }
    if (strncmp(*p, "null", 4) == 0) { *p += 4; return val_none(); }
    const char *start = *p;
    char *end = NULL;
    double d = strtod(*p, &end);
    if (end != *p) {
        // int when the text has no . e E, float otherwise
        int is_float = 0;
        for (const char *q = start; q < end; q++)
            if (*q == '.' || *q == 'e' || *q == 'E') is_float = 1;
        *p = end;
        return is_float ? val_float(d) : val_num((long long)d);
    }
    return NULL;
}

// ---------------- run a file / REPL ----------------
static int interp_run_source(const char *src, const char *src_dir, int show_expr_results) {
    snprintf(interp_src_dir, sizeof(interp_src_dir), "%s", src_dir);
    if (!lex_all(src)) return 2;
    parse_status = 0; parse_err[0] = '\0';
    Stmt *prog = parse_stmts(1);
    if (parse_status == 2) {
        fprintf(stderr, "Velo error: %s\n", parse_err[0] ? parse_err : "bad program");
        return 1;
    }
    if (parse_status == 1) return 2; // incomplete
    if (!interp_globals) interp_globals = scope_new(NULL);
    // REPL: a lone expression prints its value, like Python
    if (show_expr_results && prog && prog->kind == S_EXPR && !prog->next) {
        Val *v = eval_expr(prog->expr, interp_globals);
        char *t = val_to_str(v);
        printf("%s\n", t);
        free(t); val_free(v);
        return 0;
    }
    ExRes r = exec_stmts(prog, interp_globals);
    (void)r;
    return 0;
}

// Run a .velo file now. args after the file go to args!.
int velo_interp_file(const char *path, char **args, int nargs) {
    srand((unsigned)time(NULL));
    prog_args = args; nprog_args = nargs;
    char *src = read_whole_file(path);
    if (!src) { fprintf(stderr, "Velo file not found: %s\n", path); return 1; }
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) *slash = '\0'; else snprintf(dir, sizeof(dir), ".");
    if (!interp_globals) interp_globals = scope_new(NULL);
    int rc = interp_run_source(src, dir, 0);
    free(src);
    if (rc == 2) { fprintf(stderr, "Velo error: file ends mid-statement\n"); return 1; }
    return rc;
}

// Interactive prompt: type Velo, see the answer right away, like Python.
void velo_interp_repl(void) {
    srand((unsigned)time(NULL));
    interp_in_repl = 1;
    if (!interp_globals) interp_globals = scope_new(NULL);
    printf("Velo 0.6.0 - instant mode (interpreter). Type Velo, see the answer.\n");
    printf("`stop` or Ctrl-D quits. `show` prints, a lone value prints itself.\n");
    char acc[8192]; acc[0] = '\0';
    while (1) {
        printf("%s", acc[0] ? "....> " : "velo> ");
        fflush(stdout);
        char line[2048];
        if (!fgets(line, sizeof(line), stdin)) { printf("\nBye.\n"); break; }
        if (strcmp(line, "stop\n") == 0 && !acc[0]) { printf("Bye.\n"); break; }
        if (strlen(acc) + strlen(line) + 1 >= sizeof(acc)) { printf("Velo error: line too long\n"); acc[0] = '\0'; continue; }
        strcat(acc, line);
        // try to run what we have; incomplete blocks keep reading
        if (setjmp(interp_jmp) != 0) { acc[0] = '\0'; continue; }
        int rc = interp_run_source(acc, ".", 1);
        if (rc == 2) continue; // incomplete - read more lines
        if (rc != 0) { /* error already printed */ }
        acc[0] = '\0';
    }
    interp_in_repl = 0;
}
