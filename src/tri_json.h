/* tri_json.h -- a small JSON DOM parser for trident's loaders (internal). */
#ifndef TRI_JSON_H
#define TRI_JSON_H
#include <stddef.h>
#include <stdbool.h>

typedef enum TriJsonType { TRI_JSON_NULL, TRI_JSON_BOOL, TRI_JSON_NUMBER, TRI_JSON_STRING, TRI_JSON_ARRAY, TRI_JSON_OBJECT } TriJsonType;

typedef struct TriJson {
    TriJsonType     type;
    bool            boolean;
    double          number;
    char*           string;     /* STRING value */
    char*           key;        /* set on object members */
    struct TriJson* children;   /* ARRAY items / OBJECT members */
    int             count;
} TriJson;

/* Parses `text` (length `len`). Returns NULL and logs on error. Free with tri__json_free. */
TriJson*       tri__json_parse(const char* text, size_t len);
void           tri__json_free(TriJson* json);
void           tri__json_free_children(TriJson* json);
const TriJson* tri__json_get(const TriJson* object, const char* key); /* NULL if missing */
double         tri__json_number(const TriJson* v, double fallback);
const char*    tri__json_string(const TriJson* v, const char* fallback);
#endif
