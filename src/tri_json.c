/* tri_json.c -- a small recursive-descent JSON parser (RFC 8259), enough for
   three.js JSON formats. Numbers are parsed with strtod. */
#include "tri_internal.h"
#include "tri_json.h"

typedef struct TriJsonParser {
    const char* p;
    const char* end;
    int         depth;
    bool        failed;
} TriJsonParser;

static void tri__json_skip_ws(TriJsonParser* ps) {
    while (ps->p < ps->end && (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\n' || *ps->p == '\r')) ps->p++;
}

static bool tri__json_fail(TriJsonParser* ps, const char* what) {
    if (!ps->failed) TRI_LOG_ERROR("JSON parse error: %s", what);
    ps->failed = true;
    return false;
}

static void tri__json_put_utf8(char** out, uint32_t cp) {
    char* o = *out;
    if (cp < 0x80) *o++ = (char)cp;
    else if (cp < 0x800) { *o++ = (char)(0xC0 | (cp >> 6)); *o++ = (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { *o++ = (char)(0xE0 | (cp >> 12)); *o++ = (char)(0x80 | ((cp >> 6) & 0x3F)); *o++ = (char)(0x80 | (cp & 0x3F)); }
    else { *o++ = (char)(0xF0 | (cp >> 18)); *o++ = (char)(0x80 | ((cp >> 12) & 0x3F)); *o++ = (char)(0x80 | ((cp >> 6) & 0x3F)); *o++ = (char)(0x80 | (cp & 0x3F)); }
    *out = o;
}

static int tri__json_hex4(const char* s, uint32_t* v) {
    *v = 0;
    for (int i = 0; i < 4; i++) {
        char c = s[i];
        uint32_t d;
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
        else return 0;
        *v = (*v << 4) | d;
    }
    return 1;
}

static char* tri__json_parse_string(TriJsonParser* ps) {
    if (ps->p >= ps->end || *ps->p != '"') { tri__json_fail(ps, "expected string"); return NULL; }
    ps->p++;
    const char* start = ps->p;
    while (ps->p < ps->end && *ps->p != '"') {
        if (*ps->p == '\\') ps->p++;
        ps->p++;
    }
    if (ps->p >= ps->end) { tri__json_fail(ps, "unterminated string"); return NULL; }
    size_t rawLen = (size_t)(ps->p - start);
    char* out = (char*)tri__alloc(rawLen + 1);
    char* o = out;
    for (const char* s = start; s < ps->p; s++) {
        if (*s != '\\') { *o++ = *s; continue; }
        s++;
        switch (*s) {
        case 'n': *o++ = '\n'; break;
        case 't': *o++ = '\t'; break;
        case 'r': *o++ = '\r'; break;
        case 'b': *o++ = '\b'; break;
        case 'f': *o++ = '\f'; break;
        case 'u': {
            uint32_t cp;
            if (s + 4 >= ps->p || !tri__json_hex4(s + 1, &cp)) { tri__json_fail(ps, "bad \\u escape"); tri__free(out); return NULL; }
            s += 4;
            if (cp >= 0xD800 && cp < 0xDC00 && s + 6 < ps->p && s[1] == '\\' && s[2] == 'u') {
                uint32_t lo;
                if (tri__json_hex4(s + 3, &lo) && lo >= 0xDC00 && lo < 0xE000) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    s += 6;
                }
            }
            tri__json_put_utf8(&o, cp); /* never longer than the 6-byte escape */
            break;
        }
        default: *o++ = *s; break; /* \" \\ \/ */
        }
    }
    *o = 0;
    ps->p++; /* closing quote */
    return out;
}

static bool tri__json_value(TriJsonParser* ps, TriJson* out);

static bool tri__json_push(TriJson* parent, int* cap, TriJson* item) {
    if (parent->count == *cap) {
        *cap = *cap ? *cap * 2 : 8;
        TriJson* c = (TriJson*)realloc(parent->children, sizeof(TriJson) * (size_t)*cap);
        if (!c) return false;
        parent->children = c;
    }
    parent->children[parent->count++] = *item;
    return true;
}

static bool tri__json_value(TriJsonParser* ps, TriJson* out) {
    memset(out, 0, sizeof(*out));
    tri__json_skip_ws(ps);
    if (ps->p >= ps->end) return tri__json_fail(ps, "unexpected end");
    if (++ps->depth > 256) return tri__json_fail(ps, "nesting too deep");
    char c = *ps->p;
    bool ok = true;
    if (c == '{' || c == '[') {
        bool isObject = c == '{';
        out->type = isObject ? TRI_JSON_OBJECT : TRI_JSON_ARRAY;
        ps->p++;
        int cap = 0;
        tri__json_skip_ws(ps);
        if (ps->p < ps->end && *ps->p == (isObject ? '}' : ']')) { ps->p++; ps->depth--; return true; }
        for (;;) {
            TriJson item;
            char* key = NULL;
            if (isObject) {
                tri__json_skip_ws(ps);
                key = tri__json_parse_string(ps);
                if (!key) { ok = false; break; }
                tri__json_skip_ws(ps);
                if (ps->p >= ps->end || *ps->p != ':') { tri__free(key); ok = tri__json_fail(ps, "expected ':'"); break; }
                ps->p++;
            }
            if (!tri__json_value(ps, &item)) { tri__free(key); tri__json_free_children(&item); ok = false; break; }
            item.key = key;
            if (!tri__json_push(out, &cap, &item)) { ok = tri__json_fail(ps, "out of memory"); break; }
            tri__json_skip_ws(ps);
            if (ps->p < ps->end && *ps->p == ',') { ps->p++; continue; }
            if (ps->p < ps->end && *ps->p == (isObject ? '}' : ']')) { ps->p++; break; }
            ok = tri__json_fail(ps, "expected ',' or closing bracket");
            break;
        }
    } else if (c == '"') {
        out->type = TRI_JSON_STRING;
        out->string = tri__json_parse_string(ps);
        ok = out->string != NULL;
    } else if (c == 't' && ps->end - ps->p >= 4 && memcmp(ps->p, "true", 4) == 0) {
        out->type = TRI_JSON_BOOL; out->boolean = true; ps->p += 4;
    } else if (c == 'f' && ps->end - ps->p >= 5 && memcmp(ps->p, "false", 5) == 0) {
        out->type = TRI_JSON_BOOL; out->boolean = false; ps->p += 5;
    } else if (c == 'n' && ps->end - ps->p >= 4 && memcmp(ps->p, "null", 4) == 0) {
        out->type = TRI_JSON_NULL; ps->p += 4;
    } else if (c == '-' || (c >= '0' && c <= '9')) {
        char buf[64];
        size_t n = 0;
        while (ps->p + n < ps->end && n < sizeof(buf) - 1 && strchr("+-0123456789.eE", ps->p[n])) { buf[n] = ps->p[n]; n++; }
        buf[n] = 0;
        char* endp = NULL;
        out->type = TRI_JSON_NUMBER;
        out->number = strtod(buf, &endp);
        if (endp == buf) ok = tri__json_fail(ps, "bad number");
        ps->p += endp > buf ? (size_t)(endp - buf) : 1;
    } else {
        ok = tri__json_fail(ps, "unexpected character");
    }
    ps->depth--;
    return ok;
}

void tri__json_free_children(TriJson* j) {
    if (!j) return;
    for (int i = 0; i < j->count; i++) tri__json_free_children(&j->children[i]);
    free(j->children);
    tri__free(j->string);
    tri__free(j->key);
    j->children = NULL;
    j->string = NULL;
    j->key = NULL;
    j->count = 0;
}

TriJson* tri__json_parse(const char* text, size_t len) {
    TriJsonParser ps = { text, text + len, 0, false };
    TriJson* root = (TriJson*)tri__alloc(sizeof(TriJson));
    if (!tri__json_value(&ps, root)) {
        tri__json_free(root);
        return NULL;
    }
    return root;
}

void tri__json_free(TriJson* json) {
    if (!json) return;
    tri__json_free_children(json);
    tri__free(json);
}

const TriJson* tri__json_get(const TriJson* o, const char* key) {
    if (!o || o->type != TRI_JSON_OBJECT) return NULL;
    for (int i = 0; i < o->count; i++)
        if (o->children[i].key && strcmp(o->children[i].key, key) == 0) return &o->children[i];
    return NULL;
}

double tri__json_number(const TriJson* v, double fallback) {
    if (!v) return fallback;
    if (v->type == TRI_JSON_NUMBER) return v->number;
    if (v->type == TRI_JSON_BOOL) return v->boolean ? 1 : 0;
    return fallback;
}

const char* tri__json_string(const TriJson* v, const char* fallback) {
    return v && v->type == TRI_JSON_STRING ? v->string : fallback;
}
