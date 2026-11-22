/*
 * py.c — WJZOS 内核内置 Python 解释器 (MiniPy)
 *
 * 为什么不是移植 CPython: CPython 依赖 pthread/文件系统/mmap/动态链接,
 * 在裸金属内核里跑不起来。这里实现一个自包含的 Python 子集解释器,
 * 只依赖内核已有的 malloc / console / VFS, 编译进内核映像。
 *
 * 支持的语法子集:
 *   - 变量、注释、空行、行尾注释
 *   - 整数(十进制/0x/0b)、浮点、字符串('...' "..." 及 \n \t \\ 等转义)、
 *     True/False/None
 *   - 运算符 + - * / // % ** 与比较 == != < <= > >=, and/or/not/in
 *   - if / elif / else, while, for x in ..., break, continue, pass
 *   - def / return, 位置参数 + 默认值, 嵌套调用
 *   - list / dict / tuple 字面量, 下标 a[i], 切片 a[a:b], 属性调用 a.b(...)
 *   - 内置函数 print/len/range/str/int/float/abs/min/max/sum/type/sorted/
 *     chr/ord/round/divmod
 *   - 常用方法: str.upper/lower/strip/split/join/replace/find/startswith/
 *     endswith/isdigit, list.append/pop/insert/remove/sort/reverse/extend/
 *     index/count/clear, dict.get/keys/values/items/update/pop
 *
 * 不支持的: import、class、try/except、with、lambda、生成器、f-string、
 *   文件 I/O、浮点 str 的完整精度。遇到会给出明确错误而不是静默错算。
 *
 * 内存模型: 运行期所有对象从一次性 arena 分配 (内存块链表), 脚本正常
 *   结束或出错时统一释放。因此**不需要**引用计数, 也不会有悬垂指针,
 *   代价是长循环里不断产生的临时对象不会中途回收 —— 解释器内存上限
 *   由 PY_MEM_LIMIT 控制, 超了会报"内存不足"并停止脚本。
 *
 * 单独主机测试: 定义 WJZPY_HOST 编译 (gcc -DWJZPY_HOST py.c -o pymini),
 *   会带一个 main, 用来在 Windows/Linux 上直接跑脚本验证语义。
 */

#include <stdint.h>
#include <stddef.h>

#ifdef WJZPY_HOST
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "py.h"
#define PY_OUT(s)        fputs((s), stdout)
#define PY_OUTN(s, n)    fwrite((s), 1, (size_t)(n), stdout)
#define PY_PRINTF(...)   printf(__VA_ARGS__)
#define PY_MEM_LIMIT     (256u * 1024 * 1024)
#else
#include "WJZKernel.h"
#include "py.h"
#include <stdlib.h>          /* malloc/free: 内核里由 heap.c 提供 */
#include <string.h>
#define PY_OUT(s)        WJZKernel_console_puts(s)
#define PY_OUTN(s, n)    py_out_n((s), (n))
#define PY_PRINTF(...)   WJZKernel_console_printf(__VA_ARGS__)
/* 内核堆上限 32MB, 解释器最多占 12MB */
#define PY_MEM_LIMIT     (12u * 1024 * 1024)
#endif

/* ═══════════════════════════════════════════════════════════════
 *  Arena 分配器
 * ═══════════════════════════════════════════════════════════════ */

typedef struct PyBlk {
    struct PyBlk *next;
    size_t        size;
} PyBlk;

static PyBlk *g_blk;
static size_t g_bytes;
static int    g_oom;

/* 小整数缓存 (0..256)。注意它指向 arena, 所以 arena_reset 时必须清空,
 * 否则第二次执行脚本会拿到已经释放的指针。 */
static void *g_small_ints[257];   /* 实际元素类型是 Value*, 这里先用 void* 避免前向依赖 */

static void *pa(size_t n) {
    if (!n) n = 1;
    n = (n + 15u) & ~(size_t)15u;
    if (g_oom) return NULL;
    if (g_bytes + n > PY_MEM_LIMIT) {
        g_oom = 1;
        return NULL;
    }
    PyBlk *b = (PyBlk *)malloc(sizeof(PyBlk) + n);
    if (!b) { g_oom = 1; return NULL; }
    b->next = g_blk;
    b->size = n;
    g_blk = b;
    g_bytes += n;
    void *p = (void *)(b + 1);
    memset(p, 0, n);
    return p;
}

static void arena_reset(void) {
    PyBlk *b = g_blk;
    while (b) {
        PyBlk *next = b->next;
        free(b);
        b = next;
    }
    g_blk = NULL;
    g_bytes = 0;
    g_oom = 0;
    memset(g_small_ints, 0, sizeof(g_small_ints));
}

static char *py_strndup(const char *s, int n) {
    if (n < 0) n = 0;
    char *p = (char *)pa((size_t)n + 1);
    if (!p) return NULL;
    if (n) memcpy(p, s, (size_t)n);
    p[n] = 0;
    return p;
}

/* ═══════════════════════════════════════════════════════════════
 *  动态数组 (从 arena 分配, 增长时复制)
 * ═══════════════════════════════════════════════════════════════ */

typedef struct {
    void **v;
    int    n, cap;
} Vec;

static int vec_push(Vec *a, void *x) {
    if (a->n >= a->cap) {
        int nc = a->cap ? a->cap * 2 : 8;
        void **nv = (void **)pa((size_t)nc * sizeof(void *));
        if (!nv) return -1;
        if (a->n) memcpy(nv, a->v, (size_t)a->n * sizeof(void *));
        a->v = nv;
        a->cap = nc;
    }
    a->v[a->n++] = x;
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  错误报告
 * ═══════════════════════════════════════════════════════════════ */

static int  g_err;
static int  g_err_line;
static char g_err_msg[192];
static int  g_call_depth;

static int py_fail(int line, const char *msg) {
    if (!g_err) {
        g_err = 1;
        g_err_line = line;
        strncpy(g_err_msg, msg ? msg : "运行错误", sizeof(g_err_msg) - 1);
        g_err_msg[sizeof(g_err_msg) - 1] = 0;
    }
    return -1;
}

/* ═══════════════════════════════════════════════════════════════
 *  词法分析
 * ═══════════════════════════════════════════════════════════════ */

enum {
    TK_EOF, TK_NL, TK_INDENT, TK_DEDENT,
    TK_NAME, TK_INT, TK_FLOAT, TK_STR, TK_OP
};

typedef struct {
    int         t;
    int         line;
    const char *s;      /* 名称/运算符/字符串 (字符串已反转义, 在 arena 里) */
    int         n;      /* 长度 */
    long long   i;
    double      f;
} Tok;

typedef struct {
    Tok *v;
    int  n, cap;
    int  bad;
    int  bad_line;
} Toks;

static int tok_push(Toks *ts, Tok t) {
    if (ts->n >= ts->cap) {
        int nc = ts->cap ? ts->cap * 2 : 128;
        Tok *nv = (Tok *)pa((size_t)nc * sizeof(Tok));
        if (!nv) { ts->bad = 1; return -1; }
        if (ts->n) memcpy(nv, ts->v, (size_t)ts->n * sizeof(Tok));
        ts->v = nv;
        ts->cap = nc;
    }
    ts->v[ts->n++] = t;
    return 0;
}

static int is_name_start(int c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
           (unsigned char)c >= 0x80;      /* 允许中文标识符 */
}
static int is_name_char(int c) {
    return is_name_start(c) || (c >= '0' && c <= '9');
}
static int is_digit(int c) { return c >= '0' && c <= '9'; }

/* 运算符按最长匹配 */
static const char *const k_ops[] = {
    "**=", "//=", "==", "!=", "<=", ">=", "**", "//", "+=", "-=", "*=", "/=",
    "%=", "->",
    "+", "-", "*", "/", "%", "=", "<", ">", "(", ")", "[", "]", "{", "}",
    ",", ":", ".", "|", "&", "~",
    NULL
};

static int lex(const char *src, int len, Toks *ts) {
    int i = 0, line = 1;
    /* Windows 下编辑过的 .py 常常带 UTF-8 BOM, 不跳过去会把 BOM 当成
     * 第一个标识符的一部分, 报"名字未定义" */
    if (len >= 3 && (unsigned char)src[0] == 0xEF &&
        (unsigned char)src[1] == 0xBB && (unsigned char)src[2] == 0xBF) i = 3;
    int indents[64];
    int nind = 1;
    int depth = 0;              /* ( [ { 嵌套层数: 里面的换行不算语句结束 */
    int at_bol = 1;
    indents[0] = 0;

    while (i < len) {
        if (at_bol) {
            int col = 0, j = i;
            while (j < len && (src[j] == ' ' || src[j] == '\t')) {
                col += (src[j] == '\t') ? (8 - col % 8) : 1;
                j++;
            }
            if (j >= len) { i = j; break; }

            /* 空行 / 纯注释行: 直接跳过, 不产生 INDENT/DEDENT */
            if (src[j] == '\n' || src[j] == '\r' || src[j] == '#') {
                while (j < len && src[j] != '\n') j++;
                if (j < len) { j++; line++; }
                i = j;
                continue;
            }

            if (depth == 0) {
                if (col > indents[nind - 1]) {
                    if (nind >= (int)(sizeof(indents) / sizeof(indents[0]))) {
                        ts->bad = 1; ts->bad_line = line;
                        return -1;
                    }
                    indents[nind++] = col;
                    Tok t = { TK_INDENT, line, "", 0, 0, 0 };
                    if (tok_push(ts, t) != 0) return -1;
                } else if (col < indents[nind - 1]) {
                    while (nind > 1 && col < indents[nind - 1]) {
                        nind--;
                        Tok t = { TK_DEDENT, line, "", 0, 0, 0 };
                        if (tok_push(ts, t) != 0) return -1;
                    }
                    if (col != indents[nind - 1]) {
                        ts->bad = 1; ts->bad_line = line;
                        return -1;
                    }
                }
            }
            i = j;
            at_bol = 0;
        }

        if (i >= len) break;
        char c = src[i];

        if (c == ' ' || c == '\t' || c == '\r') { i++; continue; }

        if (c == '#') {
            while (i < len && src[i] != '\n') i++;
            continue;
        }

        if (c == '\n') {
            if (depth == 0) {
                Tok t = { TK_NL, line, "", 0, 0, 0 };
                if (tok_push(ts, t) != 0) return -1;
                at_bol = 1;
            }
            i++;
            line++;
            continue;
        }

        /* 字符串 */
        if (c == '\'' || c == '"') {
            char q = c;
            int j = i + 1;
            char *buf = (char *)pa((size_t)(len - i) + 1);
            int bn = 0;
            if (!buf) return -1;
            while (j < len && src[j] != q) {
                char ch = src[j];
                if (ch == '\n') { ts->bad = 1; ts->bad_line = line; return -1; }
                if (ch == '\\' && j + 1 < len) {
                    char e = src[j + 1];
                    j += 2;
                    switch (e) {
                    case 'n': ch = '\n'; break;
                    case 't': ch = '\t'; break;
                    case 'r': ch = '\r'; break;
                    case '0': ch = '\0'; break;
                    case '\\': ch = '\\'; break;
                    case '\'': ch = '\''; break;
                    case '"': ch = '"'; break;
                    default: ch = e; break;
                    }
                    buf[bn++] = ch;
                    continue;
                }
                buf[bn++] = ch;
                j++;
            }
            if (j >= len) { ts->bad = 1; ts->bad_line = line; return -1; }
            j++;
            buf[bn] = 0;
            Tok t = { TK_STR, line, buf, bn, 0, 0 };
            if (tok_push(ts, t) != 0) return -1;
            i = j;
            continue;
        }

        /* 数字 */
        if (is_digit((unsigned char)c)) {
            int j = i;
            if (c == '0' && j + 1 < len && (src[j + 1] == 'x' || src[j + 1] == 'X')) {
                j += 2;
                long long v = 0;
                int any = 0;
                while (j < len) {
                    int d = -1;
                    char h = src[j];
                    if (h >= '0' && h <= '9') d = h - '0';
                    else if (h >= 'a' && h <= 'f') d = h - 'a' + 10;
                    else if (h >= 'A' && h <= 'F') d = h - 'A' + 10;
                    if (d < 0) break;
                    v = v * 16 + d;
                    j++;
                    any = 1;
                }
                if (!any) { ts->bad = 1; ts->bad_line = line; return -1; }
                Tok t = { TK_INT, line, "", 0, v, 0 };
                if (tok_push(ts, t) != 0) return -1;
                i = j;
                continue;
            }
            if (c == '0' && j + 1 < len && (src[j + 1] == 'b' || src[j + 1] == 'B')) {
                j += 2;
                long long v = 0;
                int any = 0;
                while (j < len && (src[j] == '0' || src[j] == '1')) {
                    v = v * 2 + (src[j] - '0');
                    j++;
                    any = 1;
                }
                if (!any) { ts->bad = 1; ts->bad_line = line; return -1; }
                Tok t = { TK_INT, line, "", 0, v, 0 };
                if (tok_push(ts, t) != 0) return -1;
                i = j;
                continue;
            }

            int isf = 0;
            long long iv = 0;
            double dv = 0;
            while (j < len && is_digit((unsigned char)src[j])) {
                iv = iv * 10 + (src[j] - '0');
                dv = dv * 10.0 + (double)(src[j] - '0');
                j++;
            }
            if (j < len && src[j] == '.' && j + 1 < len && is_digit((unsigned char)src[j + 1])) {
                isf = 1;
                j++;
                double scale = 0.1;
                while (j < len && is_digit((unsigned char)src[j])) {
                    dv += (double)(src[j] - '0') * scale;
                    scale *= 0.1;
                    j++;
                }
            }
            if (j < len && (src[j] == 'e' || src[j] == 'E')) {
                int k = j + 1, sign = 1, ex = 0;
                if (k < len && (src[k] == '+' || src[k] == '-')) { if (src[k] == '-') sign = -1; k++; }
                if (k < len && is_digit((unsigned char)src[k])) {
                    while (k < len && is_digit((unsigned char)src[k])) { ex = ex * 10 + (src[k] - '0'); k++; }
                    isf = 1;
                    double m = 1.0;
                    for (int q = 0; q < ex; q++) m *= 10.0;
                    if (sign > 0) dv *= m; else dv /= m;
                    j = k;
                }
            }
            if (isf) {
                Tok t = { TK_FLOAT, line, "", 0, 0, dv };
                if (tok_push(ts, t) != 0) return -1;
            } else {
                Tok t = { TK_INT, line, "", 0, iv, 0 };
                if (tok_push(ts, t) != 0) return -1;
            }
            i = j;
            continue;
        }

        /* 名称/关键字 */
        if (is_name_start((unsigned char)c)) {
            int j = i;
            while (j < len && is_name_char((unsigned char)src[j])) j++;
            Tok t = { TK_NAME, line, src + i, j - i, 0, 0 };
            if (tok_push(ts, t) != 0) return -1;
            i = j;
            continue;
        }

        /* 运算符 */
        {
            const char *hit = NULL;
            int hitlen = 0;
            for (int k = 0; k_ops[k]; k++) {
                int l = (int)strlen(k_ops[k]);
                if (i + l <= len && memcmp(src + i, k_ops[k], (size_t)l) == 0) {
                    hit = k_ops[k];
                    hitlen = l;
                    break;
                }
            }
            if (!hit) { ts->bad = 1; ts->bad_line = line; return -1; }

            if (hitlen == 1) {
                if (hit[0] == '(' || hit[0] == '[' || hit[0] == '{') depth++;
                else if (hit[0] == ')' || hit[0] == ']' || hit[0] == '}') {
                    if (depth > 0) depth--;
                }
            }
            Tok t = { TK_OP, line, hit, hitlen, 0, 0 };
            if (tok_push(ts, t) != 0) return -1;
            i += hitlen;
            continue;
        }
    }

    /* 收尾: 补 NEWLINE + 所有 DEDENT + EOF */
    {
        Tok t = { TK_NL, line, "", 0, 0, 0 };
        if (tok_push(ts, t) != 0) return -1;
        while (nind > 1) {
            nind--;
            Tok d = { TK_DEDENT, line, "", 0, 0, 0 };
            if (tok_push(ts, d) != 0) return -1;
        }
        Tok e = { TK_EOF, line, "", 0, 0, 0 };
        if (tok_push(ts, e) != 0) return -1;
    }
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  抽象语法树
 * ═══════════════════════════════════════════════════════════════ */

enum {
    /* 语句 */
    N_EXPR = 1, N_ASSIGN, N_AUG, N_IF, N_WHILE, N_FOR, N_DEF,
    N_RETURN, N_BREAK, N_CONTINUE, N_PASS,
    /* 表达式 */
    E_INT, E_FLOAT, E_STR, E_NAME, E_BIN, E_UN, E_CALL, E_INDEX, E_ATTR,
    E_LIST, E_DICT, E_TUPLE, E_CMP, E_AND, E_OR, E_NOT, E_SLICE
};

/* 二元运算符 */
enum {
    OP_ADD = 1, OP_SUB, OP_MUL, OP_DIV, OP_FLOORDIV, OP_MOD, OP_POW,
    OP_EQ, OP_NE, OP_LT, OP_LE, OP_GT, OP_GE, OP_IN, OP_NOTIN
};

typedef struct Node Node;
struct Node {
    int    kind;
    int    line;
    int    op;
    long long i;
    double f;
    char  *s;
    int    n;           /* 字符串长度 / 名称长度 */
    Node  *a, *b, *c;   /* 操作数 / body / else */
    Vec   *list;        /* 语句块 / 元素列表 / 实参 / 参数 */
    Vec   *aux;         /* 参数默认值 / dict 值 */
};

static Node *mk(int kind, int line) {
    Node *n = (Node *)pa(sizeof(Node));
    if (!n) return NULL;
    n->kind = kind;
    n->line = line;
    return n;
}

/* ═══════════════════════════════════════════════════════════════
 *  语法分析
 * ═══════════════════════════════════════════════════════════════ */

typedef struct {
    Toks *ts;
    int   p;
} Parser;

static Tok *cur(Parser *ps) { return &ps->ts->v[ps->p]; }
static Tok *peek(Parser *ps, int k) {
    int idx = ps->p + k;
    if (idx >= ps->ts->n) idx = ps->ts->n - 1;
    return &ps->ts->v[idx];
}
static void adv(Parser *ps) { if (ps->p < ps->ts->n - 1) ps->p++; }

static int is_op(Parser *ps, const char *op) {
    Tok *t = cur(ps);
    if (t->t != TK_OP) return 0;
    int l = (int)strlen(op);
    return t->n == l && memcmp(t->s, op, (size_t)l) == 0;
}
static int is_kw(Parser *ps, const char *kw) {
    Tok *t = cur(ps);
    if (t->t != TK_NAME) return 0;
    int l = (int)strlen(kw);
    return t->n == l && memcmp(t->s, kw, (size_t)l) == 0;
}
static int expect_op(Parser *ps, const char *op) {
    if (!is_op(ps, op)) return py_fail(cur(ps)->line, "语法错误: 缺少符号");
    adv(ps);
    return 0;
}
static int expect_kw(Parser *ps, const char *kw) {
    if (!is_kw(ps, kw)) return py_fail(cur(ps)->line, "语法错误: 缺少关键字");
    adv(ps);
    return 0;
}
static int expect_nl(Parser *ps) {
    if (cur(ps)->t == TK_NL) { adv(ps); return 0; }
    if (cur(ps)->t == TK_EOF) return 0;
    return py_fail(cur(ps)->line, "语法错误: 行尾多余内容");
}

static Node *parse_expr(Parser *ps);
static Vec *parse_block(Parser *ps);

/* 实参 / 元素列表, 已经吃掉了开括号 */
static Vec *parse_seq(Parser *ps, const char *close) {
    Vec *v = (Vec *)pa(sizeof(Vec));
    if (!v) return NULL;
    if (is_op(ps, close)) { adv(ps); return v; }
    for (;;) {
        Node *e = parse_expr(ps);
        if (!e) return NULL;
        if (vec_push(v, e) != 0) return NULL;
        if (is_op(ps, ",")) { adv(ps); if (is_op(ps, close)) break; continue; }
        break;
    }
    if (expect_op(ps, close) != 0) return NULL;
    return v;
}

static Node *parse_atom(Parser *ps) {
    Tok *t = cur(ps);
    int line = t->line;

    if (t->t == TK_INT) {
        Node *n = mk(E_INT, line);
        if (!n) return NULL;
        n->i = t->i;
        adv(ps);
        return n;
    }
    if (t->t == TK_FLOAT) {
        Node *n = mk(E_FLOAT, line);
        if (!n) return NULL;
        n->f = t->f;
        adv(ps);
        return n;
    }
    if (t->t == TK_STR) {
        Node *n = mk(E_STR, line);
        if (!n) return NULL;
        n->s = (char *)t->s;
        n->n = t->n;
        adv(ps);
        return n;
    }
    if (t->t == TK_NAME) {
        if (is_kw(ps, "True") || is_kw(ps, "False")) {
            Node *n = mk(E_INT, line);
            if (!n) return NULL;
            n->i = is_kw(ps, "True") ? 1 : 0;
            n->op = 1;                 /* 标记为布尔 */
            adv(ps);
            return n;
        }
        if (is_kw(ps, "None")) {
            Node *n = mk(E_NAME, line);
            if (!n) return NULL;
            n->s = "None";
            n->n = 4;
            adv(ps);
            return n;
        }
        Node *n = mk(E_NAME, line);
        if (!n) return NULL;
        n->s = (char *)t->s;
        n->n = t->n;
        adv(ps);
        return n;
    }
    if (is_op(ps, "(")) {
        adv(ps);
        if (is_op(ps, ")")) { adv(ps); Node *n = mk(E_TUPLE, line); n->list = (Vec *)pa(sizeof(Vec)); return n; }
        Node *first = parse_expr(ps);
        if (!first) return NULL;
        if (is_op(ps, ",")) {
            Node *n = mk(E_TUPLE, line);
            if (!n) return NULL;
            n->list = (Vec *)pa(sizeof(Vec));
            if (!n->list || vec_push(n->list, first) != 0) return NULL;
            while (is_op(ps, ",")) {
                adv(ps);
                if (is_op(ps, ")")) break;
                Node *e = parse_expr(ps);
                if (!e) return NULL;
                if (vec_push(n->list, e) != 0) return NULL;
            }
            if (expect_op(ps, ")") != 0) return NULL;
            return n;
        }
        if (expect_op(ps, ")") != 0) return NULL;
        return first;
    }
    if (is_op(ps, "[")) {
        adv(ps);
        Node *n = mk(E_LIST, line);
        if (!n) return NULL;
        n->list = (Vec *)pa(sizeof(Vec));
        if (!n->list) return NULL;
        if (is_op(ps, "]")) { adv(ps); return n; }
        for (;;) {
            Node *e = parse_expr(ps);
            if (!e) return NULL;
            if (vec_push(n->list, e) != 0) return NULL;
            if (is_op(ps, ",")) { adv(ps); if (is_op(ps, "]")) break; continue; }
            break;
        }
        if (expect_op(ps, "]") != 0) return NULL;
        return n;
    }
    if (is_op(ps, "{")) {
        adv(ps);
        Node *n = mk(E_DICT, line);
        if (!n) return NULL;
        n->list = (Vec *)pa(sizeof(Vec));   /* 键 */
        n->aux  = (Vec *)pa(sizeof(Vec));   /* 值 */
        if (!n->list || !n->aux) return NULL;
        if (is_op(ps, "}")) { adv(ps); return n; }
        for (;;) {
            Node *k = parse_expr(ps);
            if (!k) return NULL;
            if (expect_op(ps, ":") != 0) return NULL;
            Node *v = parse_expr(ps);
            if (!v) return NULL;
            if (vec_push(n->list, k) != 0 || vec_push(n->aux, v) != 0) return NULL;
            if (is_op(ps, ",")) { adv(ps); if (is_op(ps, "}")) break; continue; }
            break;
        }
        if (expect_op(ps, "}") != 0) return NULL;
        return n;
    }

    py_fail(line, "语法错误: 这里应该是一个值");
    return NULL;
}

/* 后缀: 调用 / 下标 / 属性 */
static Node *parse_postfix(Parser *ps) {
    Node *e = parse_atom(ps);
    if (!e) return NULL;
    for (;;) {
        if (is_op(ps, "(")) {
            int line = cur(ps)->line;
            adv(ps);
            Node *n = mk(E_CALL, line);
            if (!n) return NULL;
            n->a = e;
            n->list = parse_seq(ps, ")");
            if (!n->list) return NULL;
            e = n;
            continue;
        }
        if (is_op(ps, "[")) {
            int line = cur(ps)->line;
            adv(ps);
            Node *lo = NULL, *hi = NULL;
            int slice = 0;
            if (!is_op(ps, ":")) {
                lo = parse_expr(ps);
                if (!lo) return NULL;
            }
            if (is_op(ps, ":")) {
                slice = 1;
                adv(ps);
                if (!is_op(ps, "]")) {
                    hi = parse_expr(ps);
                    if (!hi) return NULL;
                }
            }
            if (expect_op(ps, "]") != 0) return NULL;
            if (slice) {
                Node *n = mk(E_SLICE, line);
                if (!n) return NULL;
                n->a = e; n->b = lo; n->c = hi;
                e = n;
            } else {
                Node *n = mk(E_INDEX, line);
                if (!n) return NULL;
                n->a = e; n->b = lo;
                e = n;
            }
            continue;
        }
        if (is_op(ps, ".")) {
            adv(ps);
            if (cur(ps)->t != TK_NAME) { py_fail(cur(ps)->line, "语法错误: . 后面要跟名字"); return NULL; }
            Node *n = mk(E_ATTR, cur(ps)->line);
            if (!n) return NULL;
            n->a = e;
            n->s = (char *)cur(ps)->s;
            n->n = cur(ps)->n;
            adv(ps);
            e = n;
            continue;
        }
        break;
    }
    return e;
}

static Node *parse_unary(Parser *ps) {
    if (is_op(ps, "-")) {
        int line = cur(ps)->line;
        adv(ps);
        Node *operand = parse_unary(ps);
        if (!operand) return NULL;
        Node *n = mk(E_UN, line);
        if (!n) return NULL;
        n->op = OP_SUB;
        n->a = operand;
        return n;
    }
    if (is_op(ps, "+")) { adv(ps); return parse_unary(ps); }
    if (is_op(ps, "~")) {
        int line = cur(ps)->line;
        adv(ps);
        Node *operand = parse_unary(ps);
        if (!operand) return NULL;
        Node *n = mk(E_UN, line);
        if (!n) return NULL;
        n->op = 100;
        n->a = operand;
        return n;
    }
    if (is_kw(ps, "not")) {
        int line = cur(ps)->line;
        adv(ps);
        Node *operand = parse_unary(ps);
        if (!operand) return NULL;
        Node *n = mk(E_NOT, line);
        if (!n) return NULL;
        n->a = operand;
        return n;
    }
    return parse_postfix(ps);
}

static Node *parse_power(Parser *ps) {
    Node *base = parse_unary(ps);
    if (!base) return NULL;
    if (is_op(ps, "**")) {
        int line = cur(ps)->line;
        adv(ps);
        Node *exp = parse_power(ps);           /* 右结合 */
        if (!exp) return NULL;
        Node *n = mk(E_BIN, line);
        if (!n) return NULL;
        n->op = OP_POW;
        n->a = base; n->b = exp;
        return n;
    }
    return base;
}

static Node *parse_term(Parser *ps) {
    Node *l = parse_power(ps);
    if (!l) return NULL;
    for (;;) {
        int op = 0;
        if (is_op(ps, "*")) op = OP_MUL;
        else if (is_op(ps, "/")) op = OP_DIV;
        else if (is_op(ps, "//")) op = OP_FLOORDIV;
        else if (is_op(ps, "%")) op = OP_MOD;
        else break;
        int line = cur(ps)->line;
        adv(ps);
        Node *r = parse_power(ps);
        if (!r) return NULL;
        Node *n = mk(E_BIN, line);
        if (!n) return NULL;
        n->op = op; n->a = l; n->b = r;
        l = n;
    }
    return l;
}

static Node *parse_arith(Parser *ps) {
    Node *l = parse_term(ps);
    if (!l) return NULL;
    for (;;) {
        int op = 0;
        if (is_op(ps, "+")) op = OP_ADD;
        else if (is_op(ps, "-")) op = OP_SUB;
        else break;
        int line = cur(ps)->line;
        adv(ps);
        Node *r = parse_term(ps);
        if (!r) return NULL;
        Node *n = mk(E_BIN, line);
        if (!n) return NULL;
        n->op = op; n->a = l; n->b = r;
        l = n;
    }
    return l;
}

static int cmp_op(Parser *ps) {
    if (is_op(ps, "==")) return OP_EQ;
    if (is_op(ps, "!=")) return OP_NE;
    if (is_op(ps, "<=")) return OP_LE;
    if (is_op(ps, ">=")) return OP_GE;
    if (is_op(ps, "<"))  return OP_LT;
    if (is_op(ps, ">"))  return OP_GT;
    if (is_kw(ps, "in")) return OP_IN;
    if (is_kw(ps, "not")) {
        Tok *nx = peek(ps, 1);
        if (nx->t == TK_NAME && nx->n == 2 && memcmp(nx->s, "in", 2) == 0) return OP_NOTIN;
    }
    return 0;
}

static Node *parse_compare(Parser *ps) {
    Node *left = parse_arith(ps);
    if (!left) return NULL;

    /* 链式比较 a < b < c: 收集成 (操作数列表, 操作符列表) */
    int op = cmp_op(ps);
    if (!op) return left;

    Node *n = mk(E_CMP, cur(ps)->line);
    if (!n) return NULL;
    n->list = (Vec *)pa(sizeof(Vec));
    n->aux  = (Vec *)pa(sizeof(Vec));
    if (!n->list || !n->aux) return NULL;
    if (vec_push(n->list, left) != 0) return NULL;

    while (op) {
        adv(ps);
        if (op == OP_NOTIN) adv(ps);            /* 吃掉 in */
        Node *right = parse_arith(ps);
        if (!right) return NULL;
        int *opc = (int *)pa(sizeof(int));
        if (!opc) return NULL;
        *opc = op;
        if (vec_push(n->aux, opc) != 0 || vec_push(n->list, right) != 0) return NULL;
        op = cmp_op(ps);
    }
    return n;
}

static Node *parse_and(Parser *ps) {
    Node *l = parse_compare(ps);
    if (!l) return NULL;
    while (is_kw(ps, "and")) {
        int line = cur(ps)->line;
        adv(ps);
        Node *r = parse_compare(ps);
        if (!r) return NULL;
        Node *n = mk(E_AND, line);
        if (!n) return NULL;
        n->a = l; n->b = r;
        l = n;
    }
    return l;
}

static Node *parse_or(Parser *ps) {
    Node *l = parse_and(ps);
    if (!l) return NULL;
    while (is_kw(ps, "or")) {
        int line = cur(ps)->line;
        adv(ps);
        Node *r = parse_and(ps);
        if (!r) return NULL;
        Node *n = mk(E_OR, line);
        if (!n) return NULL;
        n->a = l; n->b = r;
        l = n;
    }
    return l;
}

static Node *parse_expr(Parser *ps) { return parse_or(ps); }

static Node *parse_stmt(Parser *ps) {
    Node *s = NULL;
    {
            Tok *t = cur(ps);
            if (is_kw(ps, "if")) {
                int line = t->line; adv(ps);
                Node *n = mk(N_IF, line);
                if (!n) return NULL;
                n->list = (Vec *)pa(sizeof(Vec));    /* 条件 */
                n->aux  = (Vec *)pa(sizeof(Vec));    /* 对应代码块 */
                Node *cond = parse_expr(ps);
                if (!cond) return NULL;
                if (expect_op(ps, ":") != 0) return NULL;
                if (expect_nl(ps) != 0) return NULL;
                Vec *body = parse_block(ps);
                if (!body) return NULL;
                if (vec_push(n->list, cond) != 0 || vec_push(n->aux, body) != 0) return NULL;
                /* elif / else */
                for (;;) {
                    if (is_kw(ps, "elif")) {
                        adv(ps);
                        Node *c2 = parse_expr(ps);
                        if (!c2) return NULL;
                        if (expect_op(ps, ":") != 0) return NULL;
                        if (expect_nl(ps) != 0) return NULL;
                        Vec *b2 = parse_block(ps);
                        if (!b2) return NULL;
                        if (vec_push(n->list, c2) != 0 || vec_push(n->aux, b2) != 0) return NULL;
                        continue;
                    }
                    if (is_kw(ps, "else")) {
                        adv(ps);
                        if (expect_op(ps, ":") != 0) return NULL;
                        if (expect_nl(ps) != 0) return NULL;
                        Vec *b3 = parse_block(ps);
                        if (!b3) return NULL;
                        n->a = (Node *)b3;       /* else 块 */
                        break;
                    }
                    break;
                }
                s = n;
            } else if (is_kw(ps, "while")) {
                int line = t->line; adv(ps);
                Node *n = mk(N_WHILE, line);
                if (!n) return NULL;
                n->a = parse_expr(ps);
                if (!n->a) return NULL;
                if (expect_op(ps, ":") != 0) return NULL;
                if (expect_nl(ps) != 0) return NULL;
                Vec *body = parse_block(ps);
                if (!body) return NULL;
                n->list = body;
                s = n;
            } else if (is_kw(ps, "for")) {
                int line = t->line; adv(ps);
                if (cur(ps)->t != TK_NAME) { py_fail(line, "语法错误: for 后面要跟变量名"); return NULL; }
                Node *n = mk(N_FOR, line);
                if (!n) return NULL;
                n->s = (char *)cur(ps)->s;
                n->n = cur(ps)->n;
                adv(ps);
                if (expect_kw(ps, "in") != 0) return NULL;
                n->a = parse_expr(ps);
                if (!n->a) return NULL;
                if (expect_op(ps, ":") != 0) return NULL;
                if (expect_nl(ps) != 0) return NULL;
                Vec *body = parse_block(ps);
                if (!body) return NULL;
                n->list = body;
                s = n;
            } else if (is_kw(ps, "def") && peek(ps, 1)->t == TK_NAME) {
                int line = t->line; adv(ps);
                Node *n = mk(N_DEF, line);
                if (!n) return NULL;
                n->s = (char *)cur(ps)->s;
                n->n = cur(ps)->n;
                adv(ps);
                if (expect_op(ps, "(") != 0) return NULL;
                n->aux = (Vec *)pa(sizeof(Vec));      /* 参数名 (Node*) */
                n->list = (Vec *)pa(sizeof(Vec));     /* 默认值 (可空 Node*) */
                if (!n->aux || !n->list) return NULL;
                if (!is_op(ps, ")")) {
                    for (;;) {
                        if (cur(ps)->t != TK_NAME) { py_fail(cur(ps)->line, "语法错误: 参数名"); return NULL; }
                        Node *pn = mk(E_NAME, cur(ps)->line);
                        if (!pn) return NULL;
                        pn->s = (char *)cur(ps)->s;
                        pn->n = cur(ps)->n;
                        adv(ps);
                        Node *dflt = NULL;
                        if (is_op(ps, "=")) {
                            adv(ps);
                            dflt = parse_expr(ps);
                            if (!dflt) return NULL;
                        }
                        if (vec_push(n->aux, pn) != 0 || vec_push(n->list, dflt) != 0) return NULL;
                        if (is_op(ps, ",")) { adv(ps); continue; }
                        break;
                    }
                }
                if (expect_op(ps, ")") != 0) return NULL;
                if (expect_op(ps, ":") != 0) return NULL;
                if (expect_nl(ps) != 0) return NULL;
                Vec *body = parse_block(ps);
                if (!body) return NULL;
                n->aux = n->aux;
                n->b = (Node *)body;                  /* 代码块 */
                s = n;
            } else if (is_kw(ps, "return")) {
                int line = t->line; adv(ps);
                Node *n = mk(N_RETURN, line);
                if (!n) return NULL;
                if (cur(ps)->t != TK_NL && cur(ps)->t != TK_EOF && cur(ps)->t != TK_DEDENT) {
                    n->a = parse_expr(ps);
                    if (!n->a) return NULL;
                }
                if (expect_nl(ps) != 0) return NULL;
                s = n;
            } else if (is_kw(ps, "break")) {
                adv(ps);
                s = mk(N_BREAK, t->line);
                if (!s) return NULL;
                if (expect_nl(ps) != 0) return NULL;
            } else if (is_kw(ps, "continue")) {
                adv(ps);
                s = mk(N_CONTINUE, t->line);
                if (!s) return NULL;
                if (expect_nl(ps) != 0) return NULL;
            } else if (is_kw(ps, "pass")) {
                adv(ps);
                s = mk(N_PASS, t->line);
                if (!s) return NULL;
                if (expect_nl(ps) != 0) return NULL;
            } else {
                /* 表达式 / 赋值 / 复合赋值 */
                Node *e = parse_expr(ps);
                if (!e) return NULL;
                if (is_op(ps, "=")) {
                    int line = cur(ps)->line;
                    adv(ps);
                    Node *rhs = parse_expr(ps);
                    if (!rhs) return NULL;
                    Node *n = mk(N_ASSIGN, line);
                    if (!n) return NULL;
                    n->a = e; n->b = rhs;
                    s = n;
                } else {
                    int aug = 0;
                    if (is_op(ps, "+=")) aug = OP_ADD;
                    else if (is_op(ps, "-=")) aug = OP_SUB;
                    else if (is_op(ps, "*=")) aug = OP_MUL;
                    else if (is_op(ps, "/=")) aug = OP_DIV;
                    else if (is_op(ps, "//=")) aug = OP_FLOORDIV;
                    else if (is_op(ps, "%=")) aug = OP_MOD;
                    else if (is_op(ps, "**=")) aug = OP_POW;
                    if (aug) {
                        int line = cur(ps)->line;
                        adv(ps);
                        Node *rhs = parse_expr(ps);
                        if (!rhs) return NULL;
                        Node *n = mk(N_AUG, line);
                        if (!n) return NULL;
                        n->op = aug; n->a = e; n->b = rhs;
                        s = n;
                    } else {
                        Node *n = mk(N_EXPR, e->line);
                        if (!n) return NULL;
                        n->a = e;
                        s = n;
                    }
                }
                if (expect_nl(ps) != 0) return NULL;
            }
        }
        if (!s) return NULL;
    return s;
}

static Vec *parse_block(Parser *ps) {
    Vec *v = (Vec *)pa(sizeof(Vec));
    if (!v) return NULL;
    if (cur(ps)->t != TK_INDENT) {
        py_fail(cur(ps)->line, "语法错误: 这里需要缩进的代码块");
        return NULL;
    }
    adv(ps);
    while (cur(ps)->t != TK_DEDENT && cur(ps)->t != TK_EOF) {
        if (cur(ps)->t == TK_NL) { adv(ps); continue; }
        Node *s = parse_stmt(ps);
        if (!s) return NULL;
        if (vec_push(v, s) != 0) return NULL;
    }
    if (cur(ps)->t == TK_DEDENT) adv(ps);
    return v;
}

static Vec *parse_program(Toks *ts) {
    Parser ps;
    ps.ts = ts;
    ps.p = 0;
    Vec *v = (Vec *)pa(sizeof(Vec));
    if (!v) return NULL;
    while (cur(&ps)->t != TK_EOF) {
        if (cur(&ps)->t == TK_NL) { adv(&ps); continue; }
        if (cur(&ps)->t == TK_INDENT) { adv(&ps); continue; }
        Node *s = parse_stmt(&ps);
        if (!s) return NULL;
        if (vec_push(v, s) != 0) return NULL;
    }
    return v;
}

/* ═══════════════════════════════════════════════════════════════
 *  运行时值
 * ═══════════════════════════════════════════════════════════════ */

enum {
    V_NONE, V_BOOL, V_INT, V_FLOAT, V_STR, V_LIST, V_TUPLE, V_DICT, V_FUNC, V_BUILTIN
};

typedef struct Value Value;
typedef struct Env Env;

struct Value {
    int    t;
    long long i;
    double f;
    char  *s;
    int    n;
    Vec    items;        /* V_LIST: Value*; V_DICT: DictEnt* */
    Node  *def;          /* V_FUNC */
    Env   *env;          /* V_FUNC 闭包 */
    int    bi;           /* V_BUILTIN 编号 */
};

typedef struct {
    Value *k;
    Value *v;
} DictEnt;

struct Env {
    Env *parent;
    Vec  names;
    Vec  vals;
};

static Value *val_new(int t) {
    Value *v = (Value *)pa(sizeof(Value));
    if (!v) return NULL;
    v->t = t;
    return v;
}

static Value *v_none(void)  { Value *v = val_new(V_NONE); return v; }
static Value *v_bool(int b) { Value *v = val_new(V_BOOL); if (v) v->i = b ? 1 : 0; return v; }

static Value *v_int(long long i) {
    if (i >= 0 && i <= 256) {
        if (g_small_ints[i]) return (Value *)g_small_ints[i];
        Value *v = val_new(V_INT);
        if (!v) return NULL;
        v->i = i;
        g_small_ints[i] = (void *)v;
        return v;
    }
    Value *v = val_new(V_INT);
    if (!v) return NULL;
    v->i = i;
    return v;
}

static Value *v_float(double d) {
    Value *v = val_new(V_FLOAT);
    if (!v) return NULL;
    v->f = d;
    return v;
}

static Value *v_str_n(const char *s, int n) {
    Value *v = val_new(V_STR);
    if (!v) return NULL;
    v->s = py_strndup(s, n);
    if (!v->s) return NULL;
    v->n = n;
    return v;
}

static Value *v_str(const char *s) { return v_str_n(s, (int)strlen(s)); }

static Value *v_list(void) {
    Value *v = val_new(V_LIST);
    return v;
}

static Value *v_dict(void) { return val_new(V_DICT); }

/* ── 真值 ── */

static int truthy(Value *v) {
    if (!v) return 0;
    switch (v->t) {
    case V_NONE: return 0;
    case V_BOOL:
    case V_INT: return v->i != 0;
    case V_FLOAT: return v->f != 0.0;
    case V_STR: return v->n > 0;
    case V_LIST:
    case V_TUPLE:
    case V_DICT: return v->items.n > 0;
    default: return 1;
    }
}

/* ── 相等 ── */

static int val_eq(Value *a, Value *b) {
    if (!a || !b) return a == b;
    if (a->t != b->t) {
        /* 整数/浮点/布尔之间按数值比较 */
        int an = (a->t == V_INT || a->t == V_FLOAT || a->t == V_BOOL);
        int bn = (b->t == V_INT || b->t == V_FLOAT || b->t == V_BOOL);
        if (an && bn) {
            double x = (a->t == V_FLOAT) ? a->f : (double)a->i;
            double y = (b->t == V_FLOAT) ? b->f : (double)b->i;
            return x == y;
        }
        return 0;
    }
    switch (a->t) {
    case V_NONE: return 1;
    case V_BOOL:
    case V_INT: return a->i == b->i;
    case V_FLOAT: return a->f == b->f;
    case V_STR:
        return a->n == b->n && (a->n == 0 || memcmp(a->s, b->s, (size_t)a->n) == 0);
    case V_LIST:
    case V_TUPLE:
        if (a->items.n != b->items.n) return 0;
        for (int i = 0; i < a->items.n; i++)
            if (!val_eq((Value *)a->items.v[i], (Value *)b->items.v[i])) return 0;
        return 1;
    case V_DICT:
        if (a->items.n != b->items.n) return 0;
        for (int i = 0; i < a->items.n; i++) {
            DictEnt *ea = (DictEnt *)a->items.v[i];
            int found = 0;
            for (int j = 0; j < b->items.n; j++) {
                DictEnt *eb = (DictEnt *)b->items.v[j];
                if (val_eq(ea->k, eb->k)) {
                    if (!val_eq(ea->v, eb->v)) return 0;
                    found = 1;
                    break;
                }
            }
            if (!found) return 0;
        }
        return 1;
    default: return a == b;
    }
}

/* ── 数字格式化 (内核 vsnprintf 不支持 %f, 只能自己来) ── */

static void fmt_double(double d, char *out, int max) {
    if (max < 8) { if (max > 0) out[0] = 0; return; }
    if (d != d) { strcpy(out, "nan"); return; }
    if (d > 1.7e308) { strcpy(out, "inf"); return; }
    if (d < -1.7e308) { strcpy(out, "-inf"); return; }

    int n = 0;
    if (d < 0) { out[n++] = '-'; d = -d; }

    /* 科学计数法: 太大或太小 */
    int exp10 = 0;
    double ad = d;
    if (ad != 0.0) {
        while (ad >= 1e16) { ad /= 10.0; exp10++; }
        while (ad < 1e-4) { ad *= 10.0; exp10--; }
    }
    int sci = (exp10 != 0);

    long long ip = (long long)ad;
    double fr = ad - (double)ip;

    char tmp[32];
    int k = 0;
    if (ip == 0) tmp[k++] = '0';
    while (ip > 0 && k < (int)sizeof(tmp)) { tmp[k++] = (char)('0' + (ip % 10)); ip /= 10; }
    while (k > 0 && n < max - 1) out[n++] = tmp[--k];
    if (n < max - 1) out[n++] = '.';

    for (int i = 0; i < 6 && n < max - 1; i++) {
        fr *= 10.0;
        int dig = (int)fr;
        if (dig < 0) dig = 0;
        if (dig > 9) dig = 9;
        out[n++] = (char)('0' + dig);
        fr -= (double)dig;
    }
    /* 去掉尾部 0, 至少留一位 */
    while (n > 1 && out[n - 1] == '0' && out[n - 2] != '.') n--;
    if (sci && n < max - 6) {
        out[n++] = 'e';
        int e = exp10;
        if (e < 0) { out[n++] = '-'; e = -e; } else out[n++] = '+';
        char eb[8];
        int m = 0;
        if (e == 0) eb[m++] = '0';
        while (e > 0) { eb[m++] = (char)('0' + e % 10); e /= 10; }
        while (m > 0) out[n++] = eb[--m];
    }
    out[n] = 0;
}

/* ── repr / str ── */

static void repr_to(Value *v, char *buf, int max, int depth);

static void repr_str(const char *s, int n, char *buf, int max, int *pos) {
    int p = *pos;
    if (p < max - 1) buf[p++] = '\'';
    for (int i = 0; i < n && p < max - 8; i++) {
        char c = s[i];
        if (c == '\n') { buf[p++] = '\\'; buf[p++] = 'n'; }
        else if (c == '\t') { buf[p++] = '\\'; buf[p++] = 't'; }
        else if (c == '\r') { buf[p++] = '\\'; buf[p++] = 'r'; }
        else if (c == '\\') { buf[p++] = '\\'; buf[p++] = '\\'; }
        else if (c == '\'') { buf[p++] = '\\'; buf[p++] = '\''; }
        else buf[p++] = c;
    }
    if (p < max - 1) buf[p++] = '\'';
    buf[p] = 0;
    *pos = p;
}

static void repr_to(Value *v, char *buf, int max, int depth) {
    if (max <= 0) return;
    buf[0] = 0;
    int pos = 0;
    if (!v) { strncpy(buf, "None", (size_t)max); return; }
    if (depth > 3) { strncpy(buf, "...", (size_t)max); return; }

    switch (v->t) {
    case V_NONE: strncpy(buf, "None", (size_t)(max - 1)); buf[max - 1] = 0; return;
    case V_BOOL: strncpy(buf, v->i ? "True" : "False", (size_t)(max - 1)); buf[max - 1] = 0; return;
    case V_INT: {
        char t[24];
        int k = 0;
        long long x = v->i;
        unsigned long long ux;
        int neg = 0;
        if (x < 0) { neg = 1; ux = (unsigned long long)(-(x + 1)) + 1ull; }
        else ux = (unsigned long long)x;
        if (ux == 0) t[k++] = '0';
        while (ux > 0) { t[k++] = (char)('0' + (ux % 10)); ux /= 10; }
        if (neg) buf[pos++] = '-';
        while (k > 0 && pos < max - 1) buf[pos++] = t[--k];
        buf[pos] = 0;
        return;
    }
    case V_FLOAT: fmt_double(v->f, buf, max); return;
    case V_STR: repr_str(v->s, v->n, buf, max, &pos); return;
    case V_LIST:
    case V_TUPLE: {
        pos = 0;
        int tup = (v->t == V_TUPLE);
        if (pos < max - 1) buf[pos++] = tup ? '(' : '[';
        for (int i = 0; i < v->items.n && pos < max - 8; i++) {
            if (i) { buf[pos++] = ','; buf[pos++] = ' '; }
            char sub[96];
            repr_to((Value *)v->items.v[i], sub, (int)sizeof(sub), depth + 1);
            int l = (int)strlen(sub);
            if (pos + l < max - 4) { memcpy(buf + pos, sub, (size_t)l); pos += l; }
        }
        if (tup && v->items.n == 1) { buf[pos++] = ','; }
        if (pos < max - 1) buf[pos++] = tup ? ')' : ']';
        buf[pos] = 0;
        return;
    }
    case V_DICT: {
        pos = 0;
        if (pos < max - 1) buf[pos++] = '{';
        for (int i = 0; i < v->items.n && pos < max - 8; i++) {
            DictEnt *e = (DictEnt *)v->items.v[i];
            if (i) { buf[pos++] = ','; buf[pos++] = ' '; }
            char sub[96];
            repr_to(e->k, sub, (int)sizeof(sub), depth + 1);
            int l = (int)strlen(sub);
            if (pos + l < max - 4) { memcpy(buf + pos, sub, (size_t)l); pos += l; }
            if (pos < max - 4) { buf[pos++] = ':'; buf[pos++] = ' '; }
            repr_to(e->v, sub, (int)sizeof(sub), depth + 1);
            l = (int)strlen(sub);
            if (pos + l < max - 4) { memcpy(buf + pos, sub, (size_t)l); pos += l; }
        }
        if (pos < max - 1) buf[pos++] = '}';
        buf[pos] = 0;
        return;
    }
    case V_FUNC: strncpy(buf, "<function>", (size_t)(max - 1)); buf[max - 1] = 0; return;
    case V_BUILTIN: strncpy(buf, "<builtin>", (size_t)(max - 1)); buf[max - 1] = 0; return;
    default: strncpy(buf, "?", (size_t)(max - 1)); buf[max - 1] = 0; return;
    }
}

/* str(): 字符串原样, 其它同 repr */
static void str_to(Value *v, char *buf, int max) {
    if (v && v->t == V_STR) {
        int n = v->n < max - 1 ? v->n : max - 1;
        if (n > 0) memcpy(buf, v->s, (size_t)n);
        buf[n] = 0;
        return;
    }
    repr_to(v, buf, max, 0);
}

/* ═══════════════════════════════════════════════════════════════
 *  环境
 * ═══════════════════════════════════════════════════════════════ */

static Env *env_new(Env *parent) {
    Env *e = (Env *)pa(sizeof(Env));
    if (!e) return NULL;
    e->parent = parent;
    return e;
}

static Value *env_get(Env *e, const char *name, int n) {
    for (; e; e = e->parent) {
        for (int i = 0; i < e->names.n; i++) {
            const char *s = (const char *)e->names.v[i];
            if ((int)strlen(s) == n && memcmp(s, name, (size_t)n) == 0)
                return (Value *)e->vals.v[i];
        }
    }
    return NULL;
}

static int env_define(Env *e, const char *name, int n, Value *v);

static int env_set(Env *e, const char *name, int n, Value *v) {
    for (Env *c = e; c; c = c->parent) {
        for (int i = 0; i < c->names.n; i++) {
            const char *s = (const char *)c->names.v[i];
            if ((int)strlen(s) == n && memcmp(s, name, (size_t)n) == 0) {
                c->vals.v[i] = v;
                return 0;
            }
        }
    }
    return env_define(e, name, n, v);
}

/* ═══════════════════════════════════════════════════════════════
 *  求值
 * ═══════════════════════════════════════════════════════════════ */

enum { CTL_NORMAL, CTL_BREAK, CTL_CONTINUE, CTL_RETURN };

static int   g_ctl;
static Value *g_retval;

static Value *eval(Node *n, Env *env);
static int    exec_block(Vec *b, Env *env);

/* 前向声明 */
static int call_method(Value *obj, const char *m, int mlen, Vec *args,
                       int line, Value **out);
static int call_function(Value *fn, Vec *args, int line, Value **out);

/* ── 数字提取 ── */

static int as_num(Value *v, long long *iv, double *dv, int *is_f) {
    if (!v) return -1;
    if (v->t == V_INT || v->t == V_BOOL) { *iv = v->i; *dv = (double)v->i; *is_f = 0; return 0; }
    if (v->t == V_FLOAT) { *iv = (long long)v->f; *dv = v->f; *is_f = 1; return 0; }
    return -1;
}

/* 字符串比较 (用于 < >) */
static int str_cmp(Value *a, Value *b) {
    int n = a->n < b->n ? a->n : b->n;
    int c = n ? memcmp(a->s, b->s, (size_t)n) : 0;
    if (c) return c < 0 ? -1 : 1;
    if (a->n == b->n) return 0;
    return a->n < b->n ? -1 : 1;
}

static int seq_contains(Value *hay, Value *needle) {
    if (!hay) return 0;
    if (hay->t == V_LIST || hay->t == V_TUPLE) {
        for (int i = 0; i < hay->items.n; i++)
            if (val_eq((Value *)hay->items.v[i], needle)) return 1;
        return 0;
    }
    if (hay->t == V_DICT) {
        for (int i = 0; i < hay->items.n; i++)
            if (val_eq(((DictEnt *)hay->items.v[i])->k, needle)) return 1;
        return 0;
    }
    if (hay->t == V_STR) {
        if (!needle || needle->t != V_STR) return 0;
        if (needle->n == 0) return 1;
        for (int i = 0; i + needle->n <= hay->n; i++)
            if (memcmp(hay->s + i, needle->s, (size_t)needle->n) == 0) return 1;
        return 0;
    }
    return 0;
}

/* 二元运算 */
static Value *binop(int op, Value *a, Value *b, int line) {
    long long ai = 0, bi = 0;
    double ad = 0, bd = 0;
    int af = 0, bf = 0;

    if (op == OP_ADD && a && b && a->t == V_STR && b->t == V_STR) {
        char *s = (char *)pa((size_t)a->n + (size_t)b->n + 1);
        if (!s) return NULL;
        if (a->n) memcpy(s, a->s, (size_t)a->n);
        if (b->n) memcpy(s + a->n, b->s, (size_t)b->n);
        s[a->n + b->n] = 0;
        Value *v = val_new(V_STR);
        if (!v) return NULL;
        v->s = s;
        v->n = a->n + b->n;
        return v;
    }
    if (op == OP_ADD && a && b && a->t == V_LIST && b->t == V_LIST) {
        Value *v = v_list();
        if (!v) return NULL;
        for (int i = 0; i < a->items.n; i++) vec_push(&v->items, a->items.v[i]);
        for (int i = 0; i < b->items.n; i++) vec_push(&v->items, b->items.v[i]);
        return v;
    }
    if (op == OP_MUL && a && b && a->t == V_STR &&
        (b->t == V_INT || b->t == V_BOOL)) {
        long long k = b->i;
        if (k < 0) k = 0;
        if (k > 100000) { py_fail(line, "字符串重复次数太大"); return NULL; }
        int total = a->n * (int)k;
        char *s = (char *)pa((size_t)total + 1);
        if (!s) return NULL;
        for (long long i = 0; i < k; i++)
            if (a->n) memcpy(s + (size_t)i * (size_t)a->n, a->s, (size_t)a->n);
        s[total] = 0;
        Value *v = val_new(V_STR);
        if (!v) return NULL;
        v->s = s;
        v->n = total;
        return v;
    }
    if (op == OP_MUL && a && b && b->t == V_STR &&
        (a->t == V_INT || a->t == V_BOOL)) {
        return binop(OP_MUL, b, a, line);
    }

    if (as_num(a, &ai, &ad, &af) != 0 || as_num(b, &bi, &bd, &bf) != 0) {
        if (op == OP_MOD && a && a->t == V_STR && b && b->t == V_STR) {
            py_fail(line, "不支持字符串格式化 (%); 请用 str() 拼接");
            return NULL;
        }
        py_fail(line, "类型错误: 运算符两边必须是数字或字符串");
        return NULL;
    }

    int isf = af || bf;
    switch (op) {
    case OP_ADD: return isf ? v_float(ad + bd) : v_int(ai + bi);
    case OP_SUB: return isf ? v_float(ad - bd) : v_int(ai - bi);
    case OP_MUL: return isf ? v_float(ad * bd) : v_int(ai * bi);
    case OP_DIV:
        if (bd == 0.0) { py_fail(line, "除零错误"); return NULL; }
        return v_float(ad / bd);
    case OP_FLOORDIV: {
        if (bd == 0.0) { py_fail(line, "除零错误"); return NULL; }
        if (isf) {
            double q = ad / bd;
            long long fl = (long long)q;
            if ((double)fl > q) fl--;
            return v_float((double)fl);
        }
        if (bi == 0) { py_fail(line, "除零错误"); return NULL; }
        {
            long long q = ai / bi;
            if ((ai % bi) != 0 && ((ai < 0) != (bi < 0))) q--;
            return v_int(q);
        }
    }
    case OP_MOD: {
        if (bd == 0.0) { py_fail(line, "除零错误"); return NULL; }
        if (isf) {
            double r = ad - bd * (double)(long long)(ad / bd);
            return v_float(r);
        }
        if (bi == 0) { py_fail(line, "除零错误"); return NULL; }
        {
            long long r = ai % bi;
            if (r != 0 && ((r < 0) != (bi < 0))) r += bi;
            return v_int(r);
        }
    }
    case OP_POW: {
        if (!isf) {
            if (bi < 0) return v_float(1.0 / (double)(ai == 0 ? 1 : ai));
            long long r = 1, x = ai, e = bi;
            while (e > 0) {
                if (e & 1) r *= x;
                x *= x;
                e >>= 1;
                if (e > 62) break;
            }
            return v_int(r);
        }
        {
            double r = 1.0, x = ad;
            long long e = (long long)bd;
            if (e < 0) { x = 1.0 / x; e = -e; }
            for (long long i = 0; i < e && i < 100000; i++) r *= x;
            return v_float(r);
        }
    }
    }
    py_fail(line, "不支持的运算符");
    return NULL;
}

static Value *compare_op(int op, Value *a, Value *b, int line) {
    switch (op) {
    case OP_EQ: return v_bool(val_eq(a, b));
    case OP_NE: return v_bool(!val_eq(a, b));
    case OP_IN: return v_bool(seq_contains(b, a));
    case OP_NOTIN: return v_bool(!seq_contains(b, a));
    default: break;
    }

    long long ai, bi; double ad, bd; int af, bf;
    if (as_num(a, &ai, &ad, &af) == 0 && as_num(b, &bi, &bd, &bf) == 0) {
        double x = af ? ad : (double)ai;
        double y = bf ? bd : (double)bi;
        switch (op) {
        case OP_LT: return v_bool(x < y);
        case OP_LE: return v_bool(x <= y);
        case OP_GT: return v_bool(x > y);
        case OP_GE: return v_bool(x >= y);
        }
    }
    if (a && b && a->t == V_STR && b->t == V_STR) {
        int c = str_cmp(a, b);
        switch (op) {
        case OP_LT: return v_bool(c < 0);
        case OP_LE: return v_bool(c <= 0);
        case OP_GT: return v_bool(c > 0);
        case OP_GE: return v_bool(c >= 0);
        }
    }
    (void)line;
    return v_bool(0);
}

/* 下标 */
static Value *index_get(Value *obj, Value *idx, int line) {
    if (!obj || !idx) { py_fail(line, "下标错误"); return NULL; }
    if (obj->t == V_LIST || obj->t == V_TUPLE) {
        if (idx->t != V_INT && idx->t != V_BOOL) { py_fail(line, "列表下标必须是整数"); return NULL; }
        long long i = idx->i;
        if (i < 0) i += obj->items.n;
        if (i < 0 || i >= obj->items.n) { py_fail(line, "列表下标越界"); return NULL; }
        return (Value *)obj->items.v[i];
    }
    if (obj->t == V_STR) {
        if (idx->t != V_INT && idx->t != V_BOOL) { py_fail(line, "字符串下标必须是整数"); return NULL; }
        long long i = idx->i;
        if (i < 0) i += obj->n;
        if (i < 0 || i >= obj->n) { py_fail(line, "字符串下标越界"); return NULL; }
        return v_str_n(obj->s + i, 1);
    }
    if (obj->t == V_DICT) {
        for (int i = 0; i < obj->items.n; i++) {
            DictEnt *e = (DictEnt *)obj->items.v[i];
            if (val_eq(e->k, idx)) return e->v;
        }
        py_fail(line, "字典里没有这个键");
        return NULL;
    }
    py_fail(line, "这个类型不支持下标");
    return NULL;
}

static int index_set(Value *obj, Value *idx, Value *val, int line) {
    if (!obj || !idx) return py_fail(line, "下标错误");
    if (obj->t == V_LIST) {
        if (idx->t != V_INT && idx->t != V_BOOL) return py_fail(line, "列表下标必须是整数");
        long long i = idx->i;
        if (i < 0) i += obj->items.n;
        if (i < 0 || i >= obj->items.n) return py_fail(line, "列表下标越界");
        obj->items.v[i] = val;
        return 0;
    }
    if (obj->t == V_DICT) {
        for (int i = 0; i < obj->items.n; i++) {
            DictEnt *e = (DictEnt *)obj->items.v[i];
            if (val_eq(e->k, idx)) { e->v = val; return 0; }
        }
        DictEnt *e = (DictEnt *)pa(sizeof(DictEnt));
        if (!e) return py_fail(line, "内存不足");
        e->k = idx;
        e->v = val;
        if (vec_push(&obj->items, e) != 0) return py_fail(line, "内存不足");
        return 0;
    }
    return py_fail(line, "这个类型不支持下标赋值");
}

static Value *slice_get(Value *obj, Value *lo, Value *hi, int line) {
    if (!obj) { py_fail(line, "切片错误"); return NULL; }
    int n = 0;
    if (obj->t == V_LIST || obj->t == V_TUPLE) n = obj->items.n;
    else if (obj->t == V_STR) n = obj->n;
    else { py_fail(line, "这个类型不支持切片"); return NULL; }

    int a = 0, b = n;
    if (lo) {
        if (lo->t != V_INT && lo->t != V_BOOL) { py_fail(line, "切片下标必须是整数"); return NULL; }
        a = (int)lo->i;
        if (a < 0) a += n;
        if (a < 0) a = 0;
        if (a > n) a = n;
    }
    if (hi) {
        if (hi->t != V_INT && hi->t != V_BOOL) { py_fail(line, "切片下标必须是整数"); return NULL; }
        b = (int)hi->i;
        if (b < 0) b += n;
        if (b < 0) b = 0;
        if (b > n) b = n;
    }
    if (b < a) b = a;

    if (obj->t == V_STR) return v_str_n(obj->s + a, b - a);
    Value *v = v_list();
    if (!v) return NULL;
    for (int i = a; i < b; i++) vec_push(&v->items, obj->items.v[i]);
    return v;
}

static int env_define(Env *e, const char *name, int n, Value *v) {
    char *copy = py_strndup(name, n);
    if (!copy) return -1;
    if (vec_push(&e->names, copy) != 0) return -1;
    if (vec_push(&e->vals, v) != 0) return -1;
    return 0;
}

/* 内置函数列表 */
static const char *const k_builtins[] = {
    "print", "len", "range", "str", "int", "float", "abs", "min", "max",
    "sum", "type", "sorted", "chr", "ord", "round", "divmod", "repr",
    NULL
};

static int builtin_index(const char *name, int n) {
    for (int i = 0; k_builtins[i]; i++) {
        if ((int)strlen(k_builtins[i]) == n && memcmp(k_builtins[i], name, (size_t)n) == 0)
            return i;
    }
    return -1;
}

static Value *make_builtin(int idx) {
    Value *v = val_new(V_BUILTIN);
    if (!v) return NULL;
    v->bi = idx;
    return v;
}

/* ── 内置函数调用 ── */

static int call_builtin(int idx, Vec *args, int line, Value **out) {
    *out = NULL;
    const char *name = k_builtins[idx];
    int argc = args ? args->n : 0;
    Value *a0 = argc > 0 ? (Value *)args->v[0] : NULL;
    Value *a1 = argc > 1 ? (Value *)args->v[1] : NULL;

    if (strcmp(name, "print") == 0) {
        for (int i = 0; i < argc; i++) {
            char buf[256];
            str_to((Value *)args->v[i], buf, (int)sizeof(buf));
            if (i) PY_OUT(" ");
            PY_OUT(buf);
        }
        PY_OUT("\n");
        *out = v_none();
        return 0;
    }
    if (strcmp(name, "len") == 0) {
        if (!a0) return py_fail(line, "len() 需要一个参数");
        if (a0->t == V_STR) { *out = v_int(a0->n); return 0; }
        if (a0->t == V_LIST || a0->t == V_TUPLE || a0->t == V_DICT) { *out = v_int(a0->items.n); return 0; }
        return py_fail(line, "len() 不支持这个类型");
    }
    if (strcmp(name, "range") == 0) {
        long long start = 0, stop = 0, step = 1;
        if (argc == 1 && a0 && (a0->t == V_INT || a0->t == V_BOOL)) stop = a0->i;
        else if (argc == 2 && a0 && a1) { start = a0->i; stop = a1->i; }
        else if (argc == 3 && a0 && a1 && argc > 2) {
            start = a0->i; stop = a1->i; step = ((Value *)args->v[2])->i;
        } else return py_fail(line, "range() 参数不对");
        if (step == 0) return py_fail(line, "range() 步长不能为 0");
        Value *v = v_list();
        if (!v) return -1;
        long long n = 0;
        for (long long i = start; (step > 0) ? (i < stop) : (i > stop); i += step) {
            if (++n > 200000) return py_fail(line, "range() 太大 (上限 20 万)");
            vec_push(&v->items, v_int(i));
        }
        *out = v;
        return 0;
    }
    if (strcmp(name, "str") == 0) {
        char buf[512];
        if (!a0) { *out = v_str(""); return 0; }
        str_to(a0, buf, (int)sizeof(buf));
        *out = v_str(buf);
        return 0;
    }
    if (strcmp(name, "repr") == 0) {
        char buf[512];
        if (!a0) { *out = v_str("None"); return 0; }
        repr_to(a0, buf, (int)sizeof(buf), 0);
        *out = v_str(buf);
        return 0;
    }
    if (strcmp(name, "int") == 0) {
        if (!a0) { *out = v_int(0); return 0; }
        if (a0->t == V_INT || a0->t == V_BOOL) { *out = v_int(a0->i); return 0; }
        if (a0->t == V_FLOAT) { *out = v_int((long long)a0->f); return 0; }
        if (a0->t == V_STR) {
            long long v = 0;
            int i = 0, neg = 0;
            while (i < a0->n && (a0->s[i] == ' ' || a0->s[i] == '\t')) i++;
            if (i < a0->n && (a0->s[i] == '-' || a0->s[i] == '+')) { neg = a0->s[i] == '-'; i++; }
            int any = 0;
            while (i < a0->n && a0->s[i] >= '0' && a0->s[i] <= '9') {
                v = v * 10 + (a0->s[i] - '0');
                i++;
                any = 1;
            }
            if (!any) return py_fail(line, "int(): 字符串不是数字");
            *out = v_int(neg ? -v : v);
            return 0;
        }
        return py_fail(line, "int() 不支持这个类型");
    }
    if (strcmp(name, "float") == 0) {
        if (!a0) { *out = v_float(0); return 0; }
        if (a0->t == V_FLOAT) { *out = v_float(a0->f); return 0; }
        if (a0->t == V_INT || a0->t == V_BOOL) { *out = v_float((double)a0->i); return 0; }
        if (a0->t == V_STR) {
            double v = 0;
            int i = 0, neg = 0, any = 0;
            while (i < a0->n && (a0->s[i] == ' ' || a0->s[i] == '\t')) i++;
            if (i < a0->n && (a0->s[i] == '-' || a0->s[i] == '+')) { neg = a0->s[i] == '-'; i++; }
            while (i < a0->n && a0->s[i] >= '0' && a0->s[i] <= '9') {
                v = v * 10 + (a0->s[i] - '0');
                i++;
                any = 1;
            }
            if (i < a0->n && a0->s[i] == '.') {
                i++;
                double sc = 0.1;
                while (i < a0->n && a0->s[i] >= '0' && a0->s[i] <= '9') {
                    v += (a0->s[i] - '0') * sc;
                    sc *= 0.1;
                    i++;
                    any = 1;
                }
            }
            if (!any) return py_fail(line, "float(): 字符串不是数字");
            *out = v_float(neg ? -v : v);
            return 0;
        }
        return py_fail(line, "float() 不支持这个类型");
    }
    if (strcmp(name, "abs") == 0) {
        if (!a0) return py_fail(line, "abs() 需要一个参数");
        if (a0->t == V_FLOAT) { *out = v_float(a0->f < 0 ? -a0->f : a0->f); return 0; }
        if (a0->t == V_INT || a0->t == V_BOOL) { *out = v_int(a0->i < 0 ? -a0->i : a0->i); return 0; }
        return py_fail(line, "abs() 需要一个数字");
    }
    if (strcmp(name, "min") == 0 || strcmp(name, "max") == 0) {
        int want_max = (name[1] == 'a');
        Vec *src = args;
        if (argc == 1 && a0 && a0->t == V_LIST) src = &a0->items;
        if (!src || src->n == 0) return py_fail(line, "min()/max() 参数为空");
        Value *best = (Value *)src->v[0];
        for (int i = 1; i < src->n; i++) {
            Value *v = (Value *)src->v[i];
            Value *r = compare_op(want_max ? OP_GT : OP_LT, v, best, line);
            if (!r) return -1;
            if (r->i) best = v;
        }
        *out = best;
        return 0;
    }
    if (strcmp(name, "sum") == 0) {
        Vec *src = args;
        if (argc == 1 && a0 && a0->t == V_LIST) src = &a0->items;
        if (!src) return py_fail(line, "sum() 参数不对");
        long long si = 0;
        double sf = 0;
        int isf = 0;
        for (int i = 0; i < src->n; i++) {
            Value *v = (Value *)src->v[i];
            if (v->t == V_FLOAT) { isf = 1; sf += v->f; }
            else if (v->t == V_INT || v->t == V_BOOL) { si += v->i; sf += (double)v->i; }
            else return py_fail(line, "sum() 只能加数字");
        }
        *out = isf ? v_float(sf) : v_int(si);
        return 0;
    }
    if (strcmp(name, "type") == 0) {
        const char *t = "NoneType";
        if (a0) {
            switch (a0->t) {
            case V_NONE: t = "NoneType"; break;
            case V_BOOL: t = "bool"; break;
            case V_INT: t = "int"; break;
            case V_FLOAT: t = "float"; break;
            case V_STR: t = "str"; break;
            case V_LIST: t = "list"; break;
            case V_DICT: t = "dict"; break;
            case V_FUNC: t = "function"; break;
            case V_BUILTIN: t = "builtin_function"; break;
            }
        }
        *out = v_str(t);
        return 0;
    }
    if (strcmp(name, "sorted") == 0) {
        if (!a0 || a0->t != V_LIST) return py_fail(line, "sorted() 需要一个列表");
        Value *v = v_list();
        if (!v) return -1;
        for (int i = 0; i < a0->items.n; i++) vec_push(&v->items, a0->items.v[i]);
        /* 插入排序, 数据量小够用 */
        for (int i = 1; i < v->items.n; i++) {
            void *key = v->items.v[i];
            int j = i - 1;
            while (j >= 0) {
                Value *r = compare_op(OP_GT, (Value *)v->items.v[j], key, line);
                if (!r) return -1;
                if (!r->i) break;
                v->items.v[j + 1] = v->items.v[j];
                j--;
            }
            v->items.v[j + 1] = key;
        }
        *out = v;
        return 0;
    }
    if (strcmp(name, "chr") == 0) {
        if (!a0) return py_fail(line, "chr() 需要一个参数");
        long long c = a0->i;
        if (c < 0 || c > 255) return py_fail(line, "chr() 只支持 0..255");
        char b[2] = { (char)c, 0 };
        *out = v_str_n(b, 1);
        return 0;
    }
    if (strcmp(name, "ord") == 0) {
        if (!a0 || a0->t != V_STR || a0->n < 1) return py_fail(line, "ord() 需要一个字符");
        *out = v_int((unsigned char)a0->s[0]);
        return 0;
    }
    if (strcmp(name, "round") == 0) {
        if (!a0) return py_fail(line, "round() 需要一个参数");
        int nd = 0;
        if (a1 && (a1->t == V_INT || a1->t == V_BOOL)) nd = (int)a1->i;
        if (nd < 0) nd = 0;
        if (nd > 9) nd = 9;
        double x = (a0->t == V_FLOAT) ? a0->f : (double)a0->i;
        double m = 1.0;
        for (int i = 0; i < nd; i++) m *= 10.0;
        double y = x * m;
        long long yi = (long long)(y < 0 ? y - 0.5 : y + 0.5);
        *out = v_float((double)yi / m);
        return 0;
    }
    if (strcmp(name, "divmod") == 0) {
        if (argc < 2 || !a0 || !a1) return py_fail(line, "divmod() 需要两个参数");
        Value *q = binop(OP_FLOORDIV, a0, a1, line);
        if (!q) return -1;
        Value *r = binop(OP_MOD, a0, a1, line);
        if (!r) return -1;
        Value *v = val_new(V_TUPLE);
        if (!v) return -1;
        vec_push(&v->items, q);
        vec_push(&v->items, r);
        *out = v;
        return 0;
    }

    return py_fail(line, "未知内置函数");
}

/* ── 方法调用 ── */

static int str_find_sub(Value *s, int from, Value *sub) {
    if (!sub || sub->t != V_STR) return -1;
    if (sub->n == 0) return from;
    for (int i = from; i + sub->n <= s->n; i++)
        if (memcmp(s->s + i, sub->s, (size_t)sub->n) == 0) return i;
    return -1;
}

static int call_method(Value *obj, const char *m, int mlen, Vec *args,
                       int line, Value **out) {
    *out = NULL;
    int argc = args ? args->n : 0;
    Value *a0 = argc > 0 ? (Value *)args->v[0] : NULL;
    Value *a1 = argc > 1 ? (Value *)args->v[1] : NULL;

#define MEQ(s) (mlen == (int)strlen(s) && memcmp(m, s, (size_t)mlen) == 0)

    if (obj->t == V_STR) {
        if (MEQ("upper") || MEQ("lower")) {
            int up = (m[0] == 'u');
            char *s = (char *)pa((size_t)obj->n + 1);
            if (!s) return -1;
            for (int i = 0; i < obj->n; i++) {
                char c = obj->s[i];
                if (up && c >= 'a' && c <= 'z') c = (char)(c - 32);
                if (!up && c >= 'A' && c <= 'Z') c = (char)(c + 32);
                s[i] = c;
            }
            s[obj->n] = 0;
            Value *v = val_new(V_STR);
            if (!v) return -1;
            v->s = s; v->n = obj->n;
            *out = v;
            return 0;
        }
        if (MEQ("strip") || MEQ("lstrip") || MEQ("rstrip")) {
            int l = (m[0] == 's' || m[0] == 'l');
            int r = (m[0] == 's' || m[0] == 'r');
            int a = 0, b = obj->n;
            const char *ws = " \t\r\n";
            if (a0 && a0->t == V_STR && a0->n > 0) ws = a0->s;
            if (l) while (a < b && strchr(ws, obj->s[a])) a++;
            if (r) while (b > a && strchr(ws, obj->s[b - 1])) b--;
            *out = v_str_n(obj->s + a, b - a);
            return 0;
        }
        if (MEQ("split")) {
            Value *v = v_list();
            if (!v) return -1;
            const char *sep = " \t\r\n";
            int seplen = 1;
            int use_sep = 0;
            if (a0 && a0->t == V_STR && a0->n > 0) { sep = a0->s; seplen = a0->n; use_sep = 1; }
            if (obj->n == 0) { *out = v; return 0; }
            int i = 0;
            while (i < obj->n) {
                if (!use_sep) {
                    while (i < obj->n && strchr(sep, obj->s[i])) i++;
                    if (i >= obj->n) break;
                    int st = i;
                    while (i < obj->n && !strchr(sep, obj->s[i])) i++;
                    vec_push(&v->items, v_str_n(obj->s + st, i - st));
                } else {
                    int st = i;
                    int j = i;
                    int found = -1;
                    while (j + seplen <= obj->n) {
                        if (memcmp(obj->s + j, sep, (size_t)seplen) == 0) { found = j; break; }
                        j++;
                    }
                    if (found < 0) { i = obj->n; }
                    else i = found + seplen;
                    vec_push(&v->items, v_str_n(obj->s + st, (found < 0 ? obj->n : found) - st));
                    if (found < 0) break;
                }
            }
            *out = v;
            return 0;
        }
        if (MEQ("join")) {
            if (!a0 || a0->t != V_LIST) return py_fail(line, "join() 需要一个列表");
            int total = 0;
            for (int i = 0; i < a0->items.n; i++) {
                Value *it = (Value *)a0->items.v[i];
                if (it->t != V_STR) return py_fail(line, "join() 列表里必须是字符串");
                total += it->n;
                if (i) total += obj->n;
            }
            char *s = (char *)pa((size_t)total + 1);
            if (!s) return -1;
            int p = 0;
            for (int i = 0; i < a0->items.n; i++) {
                Value *it = (Value *)a0->items.v[i];
                if (i && obj->n) { memcpy(s + p, obj->s, (size_t)obj->n); p += obj->n; }
                if (it->n) { memcpy(s + p, it->s, (size_t)it->n); p += it->n; }
            }
            s[p] = 0;
            Value *v = val_new(V_STR);
            if (!v) return -1;
            v->s = s; v->n = p;
            *out = v;
            return 0;
        }
        if (MEQ("replace")) {
            if (!a0 || a0->t != V_STR) return py_fail(line, "replace() 需要两个字符串");
            Value *rep = a1;
            if (rep && rep->t != V_STR) return py_fail(line, "replace() 参数必须是字符串");
            int from = 0, total = 0;
            if (a0->n == 0) { *out = v_str_n(obj->s, obj->n); return 0; }
            while (from <= obj->n) {
                int f = str_find_sub(obj, from, a0);
                if (f < 0) break;
                total += f - from;
                total += rep ? rep->n : 0;
                from = f + a0->n;
            }
            total += obj->n - from;
            char *s = (char *)pa((size_t)total + 1);
            if (!s) return -1;
            int p = 0, q = 0;
            while (q <= obj->n) {
                int f = str_find_sub(obj, q, a0);
                if (f < 0) break;
                if (f > q) { memcpy(s + p, obj->s + q, (size_t)(f - q)); p += f - q; }
                if (rep && rep->n) { memcpy(s + p, rep->s, (size_t)rep->n); p += rep->n; }
                q = f + a0->n;
            }
            if (obj->n > q) { memcpy(s + p, obj->s + q, (size_t)(obj->n - q)); p += obj->n - q; }
            s[p] = 0;
            Value *v = val_new(V_STR);
            if (!v) return -1;
            v->s = s; v->n = p;
            *out = v;
            return 0;
        }
        if (MEQ("find")) {
            if (!a0 || a0->t != V_STR) return py_fail(line, "find() 需要一个字符串");
            int from = 0;
            if (a1 && (a1->t == V_INT || a1->t == V_BOOL)) from = (int)a1->i;
            if (from < 0) from = 0;
            if (from > obj->n) from = obj->n;
            *out = v_int(str_find_sub(obj, from, a0));
            return 0;
        }
        if (MEQ("startswith") || MEQ("endswith")) {
            if (!a0 || a0->t != V_STR) return py_fail(line, "需要字符串参数");
            int hit = 0;
            if (a0->n <= obj->n) {
                if (m[0] == 's')
                    hit = memcmp(obj->s, a0->s, (size_t)a0->n) == 0;
                else
                    hit = memcmp(obj->s + obj->n - a0->n, a0->s, (size_t)a0->n) == 0;
            }
            *out = v_bool(hit);
            return 0;
        }
        if (MEQ("isdigit")) {
            int ok = obj->n > 0;
            for (int i = 0; i < obj->n; i++)
                if (obj->s[i] < '0' || obj->s[i] > '9') { ok = 0; break; }
            *out = v_bool(ok);
            return 0;
        }
        return py_fail(line, "字符串没有这个方法");
    }

    if (obj->t == V_LIST) {
        if (MEQ("append")) {
            if (argc < 1) return py_fail(line, "append() 需要参数");
            if (vec_push(&obj->items, a0) != 0) return py_fail(line, "内存不足");
            *out = v_none();
            return 0;
        }
        if (MEQ("extend")) {
            if (!a0 || a0->t != V_LIST) return py_fail(line, "extend() 需要一个列表");
            for (int i = 0; i < a0->items.n; i++) vec_push(&obj->items, a0->items.v[i]);
            *out = v_none();
            return 0;
        }
        if (MEQ("pop")) {
            if (obj->items.n == 0) return py_fail(line, "pop() 空列表");
            int i = obj->items.n - 1;
            if (a0 && (a0->t == V_INT || a0->t == V_BOOL)) i = (int)a0->i;
            if (i < 0) i += obj->items.n;
            if (i < 0 || i >= obj->items.n) return py_fail(line, "pop() 下标越界");
            void *v = obj->items.v[i];
            for (int k = i; k + 1 < obj->items.n; k++) obj->items.v[k] = obj->items.v[k + 1];
            obj->items.n--;
            *out = (Value *)v;
            return 0;
        }
        if (MEQ("insert")) {
            if (argc < 2 || !a0) return py_fail(line, "insert() 需要两个参数");
            int i = (int)a0->i;
            if (i < 0) i += obj->items.n;
            if (i < 0) i = 0;
            if (i > obj->items.n) i = obj->items.n;
            if (vec_push(&obj->items, a1) != 0) return py_fail(line, "内存不足");
            for (int k = obj->items.n - 1; k > i; k--) obj->items.v[k] = obj->items.v[k - 1];
            obj->items.v[i] = a1;
            *out = v_none();
            return 0;
        }
        if (MEQ("remove")) {
            if (argc < 1) return py_fail(line, "remove() 需要参数");
            for (int i = 0; i < obj->items.n; i++) {
                if (val_eq((Value *)obj->items.v[i], a0)) {
                    for (int k = i; k + 1 < obj->items.n; k++) obj->items.v[k] = obj->items.v[k + 1];
                    obj->items.n--;
                    *out = v_none();
                    return 0;
                }
            }
            return py_fail(line, "remove(): 列表里没有这个值");
        }
        if (MEQ("index")) {
            if (argc < 1) return py_fail(line, "index() 需要参数");
            for (int i = 0; i < obj->items.n; i++)
                if (val_eq((Value *)obj->items.v[i], a0)) { *out = v_int(i); return 0; }
            return py_fail(line, "index(): 没找到");
        }
        if (MEQ("count")) {
            if (argc < 1) return py_fail(line, "count() 需要参数");
            long long c = 0;
            for (int i = 0; i < obj->items.n; i++)
                if (val_eq((Value *)obj->items.v[i], a0)) c++;
            *out = v_int(c);
            return 0;
        }
        if (MEQ("reverse")) {
            for (int i = 0, j = obj->items.n - 1; i < j; i++, j--) {
                void *t = obj->items.v[i];
                obj->items.v[i] = obj->items.v[j];
                obj->items.v[j] = t;
            }
            *out = v_none();
            return 0;
        }
        if (MEQ("sort")) {
            for (int i = 1; i < obj->items.n; i++) {
                void *key = obj->items.v[i];
                int j = i - 1;
                while (j >= 0) {
                    Value *r = compare_op(OP_GT, (Value *)obj->items.v[j], key, line);
                    if (!r) return -1;
                    if (!r->i) break;
                    obj->items.v[j + 1] = obj->items.v[j];
                    j--;
                }
                obj->items.v[j + 1] = key;
            }
            *out = v_none();
            return 0;
        }
        if (MEQ("clear")) {
            obj->items.n = 0;
            *out = v_none();
            return 0;
        }
        return py_fail(line, "列表没有这个方法");
    }

    if (obj->t == V_DICT) {
        if (MEQ("get")) {
            if (argc < 1) return py_fail(line, "get() 需要键");
            for (int i = 0; i < obj->items.n; i++) {
                DictEnt *e = (DictEnt *)obj->items.v[i];
                if (val_eq(e->k, a0)) { *out = e->v; return 0; }
            }
            *out = a1 ? a1 : v_none();
            return 0;
        }
        if (MEQ("keys") || MEQ("values") || MEQ("items")) {
            Value *v = v_list();
            if (!v) return -1;
            for (int i = 0; i < obj->items.n; i++) {
                DictEnt *e = (DictEnt *)obj->items.v[i];
                if (m[0] == 'k') vec_push(&v->items, e->k);
                else if (m[0] == 'v') vec_push(&v->items, e->v);
                else {
                    Value *pair = val_new(V_TUPLE);
                    if (!pair) return -1;
                    vec_push(&pair->items, e->k);
                    vec_push(&pair->items, e->v);
                    vec_push(&v->items, pair);
                }
            }
            *out = v;
            return 0;
        }
        if (MEQ("update")) {
            if (!a0 || a0->t != V_DICT) return py_fail(line, "update() 需要一个字典");
            for (int i = 0; i < a0->items.n; i++) {
                DictEnt *e = (DictEnt *)a0->items.v[i];
                if (index_set(obj, e->k, e->v, line) != 0) return -1;
            }
            *out = v_none();
            return 0;
        }
        if (MEQ("pop")) {
            if (argc < 1) return py_fail(line, "pop() 需要键");
            for (int i = 0; i < obj->items.n; i++) {
                DictEnt *e = (DictEnt *)obj->items.v[i];
                if (val_eq(e->k, a0)) {
                    Value *v = e->v;
                    for (int k = i; k + 1 < obj->items.n; k++) obj->items.v[k] = obj->items.v[k + 1];
                    obj->items.n--;
                    *out = v;
                    return 0;
                }
            }
            return py_fail(line, "pop(): 字典里没有这个键");
        }
        return py_fail(line, "字典没有这个方法");
    }

    return py_fail(line, "这个类型没有方法");
#undef MEQ
}

/* ── 函数调用 ── */

static int call_function(Value *fn, Vec *args, int line, Value **out) {
    *out = NULL;
    if (!fn || fn->t != V_FUNC) return py_fail(line, "不是一个函数");

    Node *def = fn->def;
    Vec *params = def->aux;
    Vec *defaults = def->list;

    if (g_call_depth > 60) return py_fail(line, "递归太深 (上限 60 层)");
    g_call_depth++;

    Env *e = env_new(fn->env);
    if (!e) { g_call_depth--; return -1; }

    int argc = args ? args->n : 0;
    for (int i = 0; i < params->n; i++) {
        Node *pn = (Node *)params->v[i];
        Value *arg = (i < argc) ? (Value *)args->v[i] : NULL;
        if (!arg) {
            Node *d = (defaults && i < defaults->n) ? (Node *)defaults->v[i] : NULL;
            if (!d) { g_call_depth--; return py_fail(line, "参数个数不够"); }
            arg = eval(d, fn->env);
            if (!arg) { g_call_depth--; return -1; }
        }
        if (env_define(e, pn->s, pn->n, arg) != 0) { g_call_depth--; return -1; }
    }

    int save_ctl = g_ctl;
    g_ctl = CTL_NORMAL;
    exec_block((Vec *)def->b, e);
    Value *ret = (g_ctl == CTL_RETURN) ? g_retval : v_none();
    g_ctl = save_ctl;
    g_call_depth--;
    if (g_err) return -1;
    *out = ret;
    return 0;
}

/* ── 表达式求值 ── */

static Value *eval(Node *n, Env *env) {
    if (!n || g_err) return NULL;

    switch (n->kind) {
    case E_INT: {
        if (n->op == 1) return v_bool(n->i != 0);
        return v_int(n->i);
    }
    case E_FLOAT: return v_float(n->f);
    case E_STR: {
        Value *v = val_new(V_STR);
        if (!v) return NULL;
        v->s = n->s;
        v->n = n->n;
        return v;
    }
    case E_NAME: {
        if (n->n == 4 && memcmp(n->s, "None", 4) == 0) return v_none();
        Value *v = env_get(env, n->s, n->n);
        if (v) return v;
        int bi = builtin_index(n->s, n->n);
        if (bi >= 0) return make_builtin(bi);
        {
            char msg[96];
            int k = 0;
            const char *pre = "名字未定义: ";
            while (*pre && k < 70) msg[k++] = *pre++;
            for (int i = 0; i < n->n && k < 90; i++) msg[k++] = n->s[i];
            msg[k] = 0;
            py_fail(n->line, msg);
        }
        return NULL;
    }
    case E_LIST: {
        Value *v = v_list();
        if (!v) return NULL;
        for (int i = 0; i < n->list->n; i++) {
            Value *e = eval((Node *)n->list->v[i], env);
            if (!e) return NULL;
            vec_push(&v->items, e);
        }
        return v;
    }
    case E_TUPLE: {
        Value *v = val_new(V_TUPLE);
        if (!v) return NULL;
        for (int i = 0; i < n->list->n; i++) {
            Value *e = eval((Node *)n->list->v[i], env);
            if (!e) return NULL;
            vec_push(&v->items, e);
        }
        return v;
    }
    case E_DICT: {
        Value *v = v_dict();
        if (!v) return NULL;
        for (int i = 0; i < n->list->n; i++) {
            Value *k = eval((Node *)n->list->v[i], env);
            if (!k) return NULL;
            Value *val = eval((Node *)n->aux->v[i], env);
            if (!val) return NULL;
            if (index_set(v, k, val, n->line) != 0) return NULL;
        }
        return v;
    }
    case E_ATTR: {
        /* 单独出现的方法引用 (没调用): 只支持内置对象上的已知方法名 */
        py_fail(n->line, "方法必须调用, 例如 s.upper()");
        return NULL;
    }
    case E_CALL: {
        Node *callee = n->a;
        if (callee->kind == E_ATTR) {
            Value *obj = eval(callee->a, env);
            if (!obj) return NULL;
            Vec *args = (Vec *)pa(sizeof(Vec));
            if (!args) return NULL;
            for (int i = 0; i < n->list->n; i++) {
                Value *a = eval((Node *)n->list->v[i], env);
                if (!a) return NULL;
                vec_push(args, a);
            }
            Value *out = NULL;
            if (call_method(obj, callee->s, callee->n, args, n->line, &out) != 0) return NULL;
            return out;
        }
        Value *f = eval(callee, env);
        if (!f) return NULL;
        Vec *args = (Vec *)pa(sizeof(Vec));
        if (!args) return NULL;
        for (int i = 0; i < n->list->n; i++) {
            Value *a = eval((Node *)n->list->v[i], env);
            if (!a) return NULL;
            vec_push(args, a);
        }
        Value *out = NULL;
        if (f->t == V_BUILTIN) {
            if (call_builtin(f->bi, args, n->line, &out) != 0) return NULL;
            return out;
        }
        if (f->t == V_FUNC) {
            if (call_function(f, args, n->line, &out) != 0) return NULL;
            return out;
        }
        py_fail(n->line, "这个值不能调用");
        return NULL;
    }
    case E_INDEX: {
        Value *o = eval(n->a, env);
        if (!o) return NULL;
        Value *i = eval(n->b, env);
        if (!i) return NULL;
        return index_get(o, i, n->line);
    }
    case E_SLICE: {
        Value *o = eval(n->a, env);
        if (!o) return NULL;
        Value *lo = n->b ? eval(n->b, env) : NULL;
        if (n->b && !lo) return NULL;
        Value *hi = n->c ? eval(n->c, env) : NULL;
        if (n->c && !hi) return NULL;
        return slice_get(o, lo, hi, n->line);
    }
    case E_BIN: {
        Value *a = eval(n->a, env);
        if (!a) return NULL;
        Value *b = eval(n->b, env);
        if (!b) return NULL;
        return binop(n->op, a, b, n->line);
    }
    case E_UN: {
        Value *a = eval(n->a, env);
        if (!a) return NULL;
        if (n->op == 100) {
            if (a->t != V_INT && a->t != V_BOOL) { py_fail(n->line, "~ 需要整数"); return NULL; }
            return v_int(~a->i);
        }
        if (a->t == V_INT || a->t == V_BOOL) return v_int(-a->i);
        if (a->t == V_FLOAT) return v_float(-a->f);
        py_fail(n->line, "一元 - 需要数字");
        return NULL;
    }
    case E_NOT: {
        Value *a = eval(n->a, env);
        if (!a) return NULL;
        return v_bool(!truthy(a));
    }
    case E_AND: {
        Value *a = eval(n->a, env);
        if (!a) return NULL;
        if (!truthy(a)) return a;
        return eval(n->b, env);
    }
    case E_OR: {
        Value *a = eval(n->a, env);
        if (!a) return NULL;
        if (truthy(a)) return a;
        return eval(n->b, env);
    }
    case E_CMP: {
        Value *prev = eval((Node *)n->list->v[0], env);
        if (!prev) return NULL;
        for (int i = 0; i < n->aux->n; i++) {
            Value *right = eval((Node *)n->list->v[i + 1], env);
            if (!right) return NULL;
            int op = *(int *)n->aux->v[i];
            Value *r = compare_op(op, prev, right, n->line);
            if (!r) return NULL;
            if (!truthy(r)) return v_bool(0);
            prev = right;
        }
        return v_bool(1);
    }
    default:
        py_fail(n->line, "内部错误: 未知节点");
        return NULL;
    }
}

/* ── 语句执行 ── */

static int assign_to(Node *target, Value *val, Env *env, int line) {
    if (target->kind == E_NAME) {
        return env_set(env, target->s, target->n, val);
    }
    if (target->kind == E_INDEX) {
        Value *o = eval(target->a, env);
        if (!o) return -1;
        Value *i = eval(target->b, env);
        if (!i) return -1;
        return index_set(o, i, val, line);
    }
    return py_fail(line, "赋值目标不合法");
}

static int exec_node(Node *n, Env *env) {
    switch (n->kind) {
    case N_EXPR:
        return eval(n->a, env) ? 0 : -1;

    case N_ASSIGN: {
        Value *v = eval(n->b, env);
        if (!v) return -1;
        return assign_to(n->a, v, env, n->line);
    }
    case N_AUG: {
        Value *cur = NULL;
        if (n->a->kind == E_NAME) cur = env_get(env, n->a->s, n->a->n);
        else if (n->a->kind == E_INDEX) {
            Value *o = eval(n->a->a, env);
            if (!o) return -1;
            Value *i = eval(n->a->b, env);
            if (!i) return -1;
            cur = index_get(o, i, n->line);
        }
        if (!cur) return py_fail(n->line, "复合赋值: 变量未定义");
        Value *rhs = eval(n->b, env);
        if (!rhs) return -1;
        Value *res = binop(n->op, cur, rhs, n->line);
        if (!res) return -1;
        return assign_to(n->a, res, env, n->line);
    }
    case N_IF: {
        for (int i = 0; i < n->list->n; i++) {
            Value *c = eval((Node *)n->list->v[i], env);
            if (!c) return -1;
            if (truthy(c)) return exec_block((Vec *)n->aux->v[i], env);
        }
        if (n->a) return exec_block((Vec *)n->a, env);
        return 0;
    }
    case N_WHILE: {
        int guard = 0;
        for (;;) {
            Value *c = eval(n->a, env);
            if (!c) return -1;
            if (!truthy(c)) break;
            int r = exec_block(n->list, env);
            if (g_err) return -1;
            if (r == CTL_BREAK) { g_ctl = CTL_NORMAL; break; }
            if (r == CTL_CONTINUE) { g_ctl = CTL_NORMAL; continue; }
            if (r == CTL_RETURN) { g_ctl = CTL_RETURN; return 0; }
            if (++guard > 5000000) return py_fail(n->line, "while 循环次数过多");
        }
        return 0;
    }
    case N_FOR: {
        Value *seq = eval(n->a, env);
        if (!seq) return -1;
        int cnt = 0;
        if (seq->t == V_LIST || seq->t == V_TUPLE) {
            for (int i = 0; i < seq->items.n; i++) {
                if (env_set(env, n->s, n->n, (Value *)seq->items.v[i]) != 0) return -1;
                int r = exec_block(n->list, env);
                if (g_err) return -1;
                if (r == CTL_BREAK) { g_ctl = CTL_NORMAL; break; }
                if (r == CTL_CONTINUE) { g_ctl = CTL_NORMAL; continue; }
                if (r == CTL_RETURN) { g_ctl = CTL_RETURN; return 0; }
                if (++cnt > 5000000) return py_fail(n->line, "for 循环次数过多");
            }
            return 0;
        }
        if (seq->t == V_STR) {
            for (int i = 0; i < seq->n; i++) {
                if (env_set(env, n->s, n->n, v_str_n(seq->s + i, 1)) != 0) return -1;
                int r = exec_block(n->list, env);
                if (g_err) return -1;
                if (r == CTL_BREAK) { g_ctl = CTL_NORMAL; break; }
                if (r == CTL_CONTINUE) { g_ctl = CTL_NORMAL; continue; }
                if (r == CTL_RETURN) { g_ctl = CTL_RETURN; return 0; }
            }
            return 0;
        }
        if (seq->t == V_DICT) {
            for (int i = 0; i < seq->items.n; i++) {
                DictEnt *e = (DictEnt *)seq->items.v[i];
                if (env_set(env, n->s, n->n, e->k) != 0) return -1;
                int r = exec_block(n->list, env);
                if (g_err) return -1;
                if (r == CTL_BREAK) { g_ctl = CTL_NORMAL; break; }
                if (r == CTL_CONTINUE) { g_ctl = CTL_NORMAL; continue; }
                if (r == CTL_RETURN) { g_ctl = CTL_RETURN; return 0; }
            }
            return 0;
        }
        return py_fail(n->line, "for 只能遍历列表/字符串/字典");
    }
    case N_DEF: {
        Value *f = val_new(V_FUNC);
        if (!f) return -1;
        f->def = n;
        f->env = env;
        return env_define(env, n->s, n->n, f);
    }
    case N_RETURN:
        if (n->a) {
            g_retval = eval(n->a, env);
            if (!g_retval) return -1;
        } else {
            g_retval = v_none();
            if (!g_retval) return -1;
        }
        g_ctl = CTL_RETURN;
        return 0;
    case N_BREAK: g_ctl = CTL_BREAK; return 0;
    case N_CONTINUE: g_ctl = CTL_CONTINUE; return 0;
    case N_PASS: return 0;
    default:
        return py_fail(n->line, "内部错误: 未知语句");
    }
}

static int exec_block(Vec *b, Env *env) {
    if (!b) return 0;
    for (int i = 0; i < b->n; i++) {
        Node *n = (Node *)b->v[i];
        int r = exec_node(n, env);
        if (g_err) return -1;
        if (g_ctl == CTL_RETURN) return CTL_RETURN;
        if (g_ctl == CTL_BREAK || g_ctl == CTL_CONTINUE) return g_ctl;
        if (r != 0) return r;
    }
    return CTL_NORMAL;
}

/* ═══════════════════════════════════════════════════════════════
 *  对外入口
 * ═══════════════════════════════════════════════════════════════ */

static int run_program(Vec *prog, Env *env, const char *name) {
    (void)name;
    g_err = 0;
    g_err_msg[0] = 0;
    g_ctl = CTL_NORMAL;
    g_call_depth = 0;
    g_retval = NULL;

    exec_block(prog, env);

    if (g_err) {
        PY_PRINTF("Traceback (第 %d 行): %s\n", g_err_line, g_err_msg);
        if (g_oom) PY_OUT("解释器内存不足 (对象太多), 脚本已停止\n");
        return -1;
    }
    return 0;
}

int WJZKernel_py_run_source(const char *src, int len, const char *name) {
    if (!src) return -1;
    if (len < 0) len = (int)strlen(src);

    arena_reset();
    g_err = 0;
    g_oom = 0;

    Toks ts;
    memset(&ts, 0, sizeof(ts));
    if (lex(src, len, &ts) != 0) {
        int line = ts.bad_line ? ts.bad_line : 1;
        PY_PRINTF("SyntaxError (第 %d 行): 词法错误 (字符串没闭合 / 非法字符)\n", line);
        arena_reset();
        return -1;
    }

    Vec *prog = parse_program(&ts);
    if (!prog || g_err) {
        PY_PRINTF("SyntaxError (第 %d 行): %s\n",
                  g_err_line ? g_err_line : 1,
                  g_err_msg[0] ? g_err_msg : "语法错误");
        arena_reset();
        return -1;
    }

    (void)name;
    Env *env = env_new(NULL);

    int rc = env ? run_program(prog, env, name) : -1;
    arena_reset();
    return rc;
}

#ifndef WJZPY_HOST
int WJZKernel_py_run_file(const char *path) {
    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0, 0);
    if (fd < 0) {
        PY_PRINTF("python: 打不开 %s\n", path);
        return -2;
    }

    int cap = 64 * 1024, len = 0;
    char *buf = (char *)malloc((size_t)cap + 1);
    if (!buf) { WJZKernel_vfs_close(fd); return -1; }

    for (;;) {
        if (len + 1024 >= cap) {
            int nc = cap * 2;
            if (nc > 1024 * 1024) nc = 1024 * 1024;
            if (nc == cap) break;
            char *nb = (char *)malloc((size_t)nc + 1);
            if (!nb) break;
            memcpy(nb, buf, (size_t)len);
            free(buf);
            buf = nb;
            cap = nc;
        }
        WJZKernel_ssize_t n = WJZKernel_vfs_read(fd, buf + len, (WJZKernel_size_t)(cap - len));
        if (n <= 0) break;
        len += (int)n;
    }
    WJZKernel_vfs_close(fd);
    buf[len] = 0;

    int rc = WJZKernel_py_run_source(buf, len, path);
    free(buf);
    return rc;
}

int WJZKernel_py_demo(void) {
    static const char demo[] =
        "# WJZOS 内置 Python (MiniPy) 演示\n"
        "print('== MiniPy 演示 ==')\n"
        "a = 1 + 2 * 3\n"
        "print('a =', a)\n"
        "name = 'WJZOS'\n"
        "print('hello, ' + name)\n"
        "xs = [3, 1, 2]\n"
        "xs.sort()\n"
        "print('sorted:', xs, 'len =', len(xs))\n"
        "d = {'os': 'WJZOS', 'lang': 'C'}\n"
        "for k in d:\n"
        "    print('  ', k, '=>', d[k])\n"
        "def fib(n):\n"
        "    if n < 2:\n"
        "        return n\n"
        "    return fib(n - 1) + fib(n - 2)\n"
        "print('fib(10) =', fib(10))\n"
        "total = 0\n"
        "for i in range(1, 11):\n"
        "    total += i\n"
        "print('1..10 sum =', total)\n"
        "print('浮点:', 1 / 3, 2 ** 10)\n"
        "if total > 50 and name == 'WJZOS':\n"
        "    print('条件判断 OK')\n"
        "print('== 完 ==')\n";
    return WJZKernel_py_run_source(demo, (int)sizeof(demo) - 1, "<demo>");
}
#endif /* WJZPY_HOST */

/* ═══════════════════════════════════════════════════════════════
 *  主机测试入口
 * ═══════════════════════════════════════════════════════════════ */

#ifdef WJZPY_HOST

static char *read_whole_file(const char *path, int *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0) { fclose(f); return NULL; }
    char *buf = (char *)malloc((size_t)n + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    buf[got] = 0;
    if (out_len) *out_len = (int)got;
    return buf;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        printf("用法: pymini <文件.py> [--twice]\n");
        return 2;
    }
    int len = 0;
    char *src = read_whole_file(argv[1], &len);
    if (!src) { printf("打不开 %s\n", argv[1]); return 2; }
    int rc = WJZKernel_py_run_source(src, len, argv[1]);
    /* --twice: 同一个进程里跑两遍, 用来验证 arena_reset 之后没有悬垂指针
     * (内核里连续执行两个脚本就是这种情形) */
    if (argc > 2 && strcmp(argv[2], "--twice") == 0) {
        printf("--- 第二遍 ---\n");
        rc = WJZKernel_py_run_source(src, len, argv[1]);
    }
    free(src);
    return rc == 0 ? 0 : 1;
}
#endif
