/* MiniCC M14c - recursive-descent JSON parser + AST evaluator.
 *
 * 100% original MIT code.  Exercises objects, arrays, UTF-8 \uXXXX escapes,
 * surrogate pairs, fractional/exponent numbers, booleans, null, deep nesting
 * and syntax-error rejection.  Numbers are accumulated as exact millionths
 * so the report is independent of the host floating-point library.
 */
#include "rw_common.h"
#include <stdlib.h>

typedef enum {
    J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ
} JKind;

typedef struct JVal JVal;
typedef struct JMember JMember;

struct JMember {
    char *key;
    JVal *val;
    JMember *next;
};

struct JVal {
    JKind kind;
    int boolean;
    long long micro;        /* number * 1,000,000, exact for this corpus */
    char *str;
    int str_len;
    JVal **items;
    int n_items;
    JMember *members;
    int n_members;
};

typedef struct {
    const char *p;
    int err;
    int depth;
} JParser;

static void *j_alloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    return p;
}

static JVal *j_new(JKind kind)
{
    JVal *v = (JVal *)j_alloc(sizeof(*v));
    if (!v)
        return NULL;
    memset(v, 0, sizeof(*v));
    v->kind = kind;
    return v;
}

static void j_skip(JParser *ps)
{
    while (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\n' ||
           *ps->p == '\r')
        ps->p++;
}

static int j_hex(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static int j_u4(JParser *ps, unsigned int *out)
{
    unsigned int v = 0;
    int i;
    for (i = 0; i < 4; i++) {
        int h = j_hex((unsigned char)ps->p[i]);
        if (h < 0)
            return 0;
        v = (v << 4) | (unsigned int)h;
    }
    ps->p += 4;
    *out = v;
    return 1;
}

static int utf8_put(char *out, int *len, unsigned int cp)
{
    if (cp <= 0x7F) {
        out[(*len)++] = (char)cp;
    } else if (cp <= 0x7FF) {
        out[(*len)++] = (char)(0xC0 | (cp >> 6));
        out[(*len)++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        out[(*len)++] = (char)(0xE0 | (cp >> 12));
        out[(*len)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[(*len)++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp <= 0x10FFFF) {
        out[(*len)++] = (char)(0xF0 | (cp >> 18));
        out[(*len)++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[(*len)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[(*len)++] = (char)(0x80 | (cp & 0x3F));
    } else {
        return 0;
    }
    return 1;
}

static char *j_parse_string(JParser *ps, int *out_len)
{
    char *out = (char *)j_alloc((size_t)strlen(ps->p) + 8u);
    int len = 0;
    int cap = (int)strlen(ps->p) + 8;

    if (!out) {
        ps->err = 1;
        return NULL;
    }
    if (*ps->p != '"') {
        ps->err = 2;
        free(out);
        return NULL;
    }
    ps->p++;
    while (*ps->p && *ps->p != '"') {
        unsigned char c = (unsigned char)*ps->p++;
        if (len + 8 >= cap) {
            char *n = (char *)realloc(out, (size_t)cap * 2u);
            if (!n) {
                ps->err = 3;
                free(out);
                return NULL;
            }
            out = n;
            cap *= 2;
        }
        if (c != '\\') {
            out[len++] = (char)c;
            continue;
        }
        c = (unsigned char)*ps->p++;
        switch (c) {
        case '"': out[len++] = '"'; break;
        case '\\': out[len++] = '\\'; break;
        case '/': out[len++] = '/'; break;
        case 'b': out[len++] = '\b'; break;
        case 'f': out[len++] = '\f'; break;
        case 'n': out[len++] = '\n'; break;
        case 'r': out[len++] = '\r'; break;
        case 't': out[len++] = '\t'; break;
        case 'u': {
            unsigned int cp;
            if (!j_u4(ps, &cp)) {
                ps->err = 4;
                free(out);
                return NULL;
            }
            if (cp >= 0xD800 && cp <= 0xDBFF) {
                unsigned int lo;
                if (ps->p[0] != '\\' || ps->p[1] != 'u') {
                    ps->err = 5;
                    free(out);
                    return NULL;
                }
                ps->p += 2;
                if (!j_u4(ps, &lo) || lo < 0xDC00 || lo > 0xDFFF) {
                    ps->err = 5;
                    free(out);
                    return NULL;
                }
                cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
            } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                ps->err = 5;
                free(out);
                return NULL;
            }
            if (!utf8_put(out, &len, cp)) {
                ps->err = 6;
                free(out);
                return NULL;
            }
            break;
        }
        default:
            ps->err = 7;
            free(out);
            return NULL;
        }
    }
    if (*ps->p != '"') {
        ps->err = 8;
        free(out);
        return NULL;
    }
    ps->p++;
    out[len] = '\0';
    *out_len = len;
    return out;
}

static JVal *j_parse_value(JParser *ps);

static JVal *j_parse_number(JParser *ps)
{
    int neg = 0;
    unsigned long long mant = 0;
    int frac = 0;
    int exp = 0;
    int eneg = 0;
    int scale;
    long long val;
    JVal *v;

    if (*ps->p == '-') {
        neg = 1;
        ps->p++;
    }
    if (*ps->p < '0' || *ps->p > '9') {
        ps->err = 9;
        return NULL;
    }
    while (*ps->p >= '0' && *ps->p <= '9') {
        mant = mant * 10u + (unsigned)(*ps->p - '0');
        ps->p++;
    }
    if (*ps->p == '.') {
        ps->p++;
        if (*ps->p < '0' || *ps->p > '9') {
            ps->err = 10;
            return NULL;
        }
        while (*ps->p >= '0' && *ps->p <= '9') {
            mant = mant * 10u + (unsigned)(*ps->p - '0');
            frac++;
            ps->p++;
        }
    }
    if (*ps->p == 'e' || *ps->p == 'E') {
        ps->p++;
        if (*ps->p == '+' || *ps->p == '-') {
            eneg = (*ps->p == '-');
            ps->p++;
        }
        if (*ps->p < '0' || *ps->p > '9') {
            ps->err = 11;
            return NULL;
        }
        while (*ps->p >= '0' && *ps->p <= '9') {
            if (exp < 10000)
                exp = exp * 10 + (*ps->p - '0');
            ps->p++;
        }
        if (eneg)
            exp = -exp;
    }
    scale = exp - frac + 6;
    val = (long long)mant;
    if (scale > 0) {
        while (scale-- > 0)
            val *= 10;
    } else {
        while (scale++ < 0)
            val /= 10;
    }
    if (neg)
        val = -val;
    v = j_new(J_NUM);
    if (!v) {
        ps->err = 12;
        return NULL;
    }
    v->micro = val;
    return v;
}

static JVal *j_parse_array(JParser *ps)
{
    JVal *v = j_new(J_ARR);
    int cap = 8;

    if (!v) {
        ps->err = 12;
        return NULL;
    }
    v->items = (JVal **)j_alloc((size_t)cap * sizeof(JVal *));
    if (!v->items) {
        ps->err = 12;
        return NULL;
    }
    ps->p++; /* [ */
    j_skip(ps);
    if (*ps->p == ']') {
        ps->p++;
        return v;
    }
    for (;;) {
        JVal *item;
        j_skip(ps);
        item = j_parse_value(ps);
        if (ps->err)
            return v;
        if (v->n_items == cap) {
            JVal **n = (JVal **)realloc(v->items,
                                       (size_t)cap * 2u * sizeof(JVal *));
            if (!n) {
                ps->err = 12;
                return v;
            }
            v->items = n;
            cap *= 2;
        }
        v->items[v->n_items++] = item;
        j_skip(ps);
        if (*ps->p == ',') {
            ps->p++;
            j_skip(ps);
            continue;
        }
        if (*ps->p == ']') {
            ps->p++;
            return v;
        }
        ps->err = 13;
        return v;
    }
}

static JVal *j_parse_object(JParser *ps)
{
    JVal *v = j_new(J_OBJ);
    JMember **tail;

    if (!v) {
        ps->err = 12;
        return NULL;
    }
    tail = &v->members;
    ps->p++; /* { */
    j_skip(ps);
    if (*ps->p == '}') {
        ps->p++;
        return v;
    }
    for (;;) {
        JMember *m;
        char *key;
        int klen = 0;
        JVal *val;

        j_skip(ps);
        key = j_parse_string(ps, &klen);
        if (ps->err)
            return v;
        j_skip(ps);
        if (*ps->p != ':') {
            ps->err = 14;
            free(key);
            return v;
        }
        ps->p++;
        val = j_parse_value(ps);
        if (ps->err) {
            free(key);
            return v;
        }
        m = (JMember *)j_alloc(sizeof(*m));
        if (!m) {
            ps->err = 12;
            free(key);
            return v;
        }
        m->key = key;
        m->val = val;
        m->next = NULL;
        *tail = m;
        tail = &m->next;
        v->n_members++;
        j_skip(ps);
        if (*ps->p == ',') {
            ps->p++;
            continue;
        }
        if (*ps->p == '}') {
            ps->p++;
            return v;
        }
        ps->err = 15;
        return v;
    }
}

static JVal *j_parse_value(JParser *ps)
{
    j_skip(ps);
    if (++ps->depth > 200) {
        ps->err = 16;
        return NULL;
    }
    if (*ps->p == '{')
        return j_parse_object(ps);
    if (*ps->p == '[')
        return j_parse_array(ps);
    if (*ps->p == '"') {
        int len = 0;
        char *s = j_parse_string(ps, &len);
        JVal *v;
        if (ps->err)
            return NULL;
        v = j_new(J_STR);
        if (!v) {
            ps->err = 12;
            free(s);
            return NULL;
        }
        v->str = s;
        v->str_len = len;
        return v;
    }
    if (*ps->p == 't' && ps->p[1] == 'r' && ps->p[2] == 'u' &&
        ps->p[3] == 'e') {
        JVal *v = j_new(J_BOOL);
        ps->p += 4;
        if (v)
            v->boolean = 1;
        return v;
    }
    if (*ps->p == 'f' && ps->p[1] == 'a' && ps->p[2] == 'l' &&
        ps->p[3] == 's' && ps->p[4] == 'e') {
        JVal *v = j_new(J_BOOL);
        ps->p += 5;
        return v;
    }
    if (*ps->p == 'n' && ps->p[1] == 'u' && ps->p[2] == 'l' &&
        ps->p[3] == 'l') {
        ps->p += 4;
        return j_new(J_NULL);
    }
    if (*ps->p == '-' || (*ps->p >= '0' && *ps->p <= '9'))
        return j_parse_number(ps);
    ps->err = 17;
    return NULL;
}

static JVal *j_parse(const char *text, int *err)
{
    JParser ps;
    JVal *v;

    ps.p = text;
    ps.err = 0;
    ps.depth = 0;
    v = j_parse_value(&ps);
    j_skip(&ps);
    if (!ps.err && *ps.p != '\0')
        ps.err = 18;
    *err = ps.err;
    return v;
}

typedef struct {
    int objects, arrays, strings, numbers, booleans, nulls;
    int max_depth;
    int str_chars;
    long long sum_micro;
    uint32_t chk;
} JStat;

static uint32_t j_mix(JStat *st, uint32_t v)
{
    int i;
    for (i = 0; i < 4; i++) {
        st->chk ^= (v >> (i * 8)) & 0xFFu;
        st->chk *= 16777619u;
    }
    return st->chk;
}

static void j_eval(JVal *v, JStat *st, int depth)
{
    if (!v)
        return;
    if (depth > st->max_depth)
        st->max_depth = depth;
    j_mix(st, (uint32_t)v->kind + 1u);
    switch (v->kind) {
    case J_NULL:
        st->nulls++;
        break;
    case J_BOOL:
        st->booleans++;
        j_mix(st, v->boolean ? 0x11u : 0x10u);
        break;
    case J_NUM:
        st->numbers++;
        st->sum_micro += v->micro;
        j_mix(st, (uint32_t)v->micro);
        j_mix(st, (uint32_t)((unsigned long long)v->micro >> 32));
        break;
    case J_STR: {
        int i;
        st->strings++;
        st->str_chars += v->str_len;
        for (i = 0; i < v->str_len; i++)
            j_mix(st, (unsigned char)v->str[i]);
        break;
    }
    case J_ARR: {
        int i;
        st->arrays++;
        for (i = 0; i < v->n_items; i++)
            j_eval(v->items[i], st, depth + 1);
        break;
    }
    case J_OBJ: {
        JMember *m;
        st->objects++;
        for (m = v->members; m; m = m->next) {
            int i;
            for (i = 0; m->key[i]; i++)
                j_mix(st, (unsigned char)m->key[i]);
            j_eval(m->val, st, depth + 1);
        }
        break;
    }
    default:
        break;
    }
}

static void j_report(const char *tag, const char *text)
{
    JStat st;
    JVal *v;
    int err = 0;

    memset(&st, 0, sizeof(st));
    st.chk = 2166136261u;
    v = j_parse(text, &err);
    if (err) {
        rw_out("JSONERR|%s|%d\n", tag, err);
        return;
    }
    j_eval(v, &st, 0);
    rw_out("JSON|%s|obj=%d|arr=%d|str=%d|num=%d|bool=%d|null=%d|"
           "depth=%d|chars=%d|sum=%lld|chk=%08x\n",
           tag, st.objects, st.arrays, st.strings, st.numbers,
           st.booleans, st.nulls, st.max_depth, st.str_chars,
           st.sum_micro, (unsigned int)st.chk);
}

static void j_hexstr(const char *tag, const char *text)
{
    JVal *v;
    int err = 0;
    int i;

    v = j_parse(text, &err);
    if (err || !v || v->kind != J_STR) {
        rw_out("JSONHEX|%s|ERR\n", tag);
        return;
    }
    rw_out("JSONHEX|%s|", tag);
    for (i = 0; i < v->str_len; i++)
        rw_out("%02x", (unsigned int)(unsigned char)v->str[i]);
    rw_out("\n");
}

int main(void)
{
    static const char doc1[] =
        "{\"name\":\"MiniOS\",\"version\":3.54,"
        "\"features\":[\"c23\",\"ump1\",\"umpz\"],"
        "\"nested\":{\"a\":[1,2,3,{\"deep\":[true,false,null]}],"
        "\"neg\":-42,\"frac\":-0.125,\"exp\":1.25e3},"
        "\"empty_obj\":{},\"empty_arr\":[],"
        "\"quote\":\"a\\\"b\\\\c\\/d\\b\\f\\n\\r\\t\"}";
    static const char doc2[] =
        "[1,2,3,4,5,6,7,8,9,10,"
        "11,12,13,14,15,16,17,18,19,20,"
        "21,22,23,24,25,26,27,28,29,30]";
    static const char uni1[] = "\"A\\u00e9\\u20ac\\uD83D\\uDE00Z\"";
    static const char uni2[] = "\"\\u0000\\u007f\\u0080\\u07ff\\u0800\\uffff\"";
    static const char bad1[] = "{\"a\":[1,2,}";
    static const char bad2[] = "[1 2]";
    static const char bad3[] = "{\"a\":1}extra";
    static const char bad4[] = "\"unterminated";
    static const char bad5[] = "[1,2,3]";

    rw_out("__MINICC_BEGIN__\n");
    j_report("doc1", doc1);
    j_report("doc2", doc2);
    j_hexstr("uni1", uni1);
    j_hexstr("uni2", uni2);
    j_report("bad1", bad1);
    j_report("bad2", bad2);
    j_report("bad3", bad3);
    j_report("bad4", bad4);
    j_report("bad5", bad5);
    rw_out("__MINICC_END__\n");
    return 0;
}
