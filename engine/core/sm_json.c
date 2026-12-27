// sm_json.c — see sm_json.h. Tools-only; uses libc freely.
#include "sm_json.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

typedef struct P { const char *s; bool err; } P;

static void ws(P *p) { while (*p->s && isspace((unsigned char)*p->s)) p->s++; }

static bool parse(P *p, Json *out);

static char *pstr(P *p)
{
    if (*p->s != '"') { p->err = true; return NULL; }
    p->s++;
    size_t cap = 16, n = 0;
    char *b = malloc(cap);
    while (*p->s && *p->s != '"') {
        char c = *p->s++;
        if (c == '\\' && *p->s) {
            c = *p->s++;
            if (c == 'n') c = '\n';
            else if (c == 't') c = '\t';
            else if (c == 'u') { p->s += 4; c = '?'; }
        }
        if (n + 1 >= cap) b = realloc(b, cap *= 2);
        b[n++] = c;
    }
    if (*p->s != '"') { p->err = true; free(b); return NULL; }
    p->s++;
    b[n] = 0;
    return b;
}

static void push(Json *parent, Json *kid, int *cap)
{
    if (parent->nkids == *cap) {
        *cap = *cap ? *cap * 2 : 8;
        parent->kids = realloc(parent->kids, sizeof(Json) * (size_t)*cap);
    }
    parent->kids[parent->nkids++] = *kid;
}

static bool parse(P *p, Json *out)
{
    memset(out, 0, sizeof *out);
    ws(p);
    char c = *p->s;
    if (c == '{' || c == '[') {
        bool obj = c == '{';
        int cap = 0;
        out->type = obj ? JSON_OBJ : JSON_ARR;
        p->s++;
        ws(p);
        if (*p->s == (obj ? '}' : ']')) { p->s++; return true; }
        for (;;) {
            Json kid;
            char *key = NULL;
            if (obj) {
                ws(p);
                key = pstr(p);
                ws(p);
                if (p->err || *p->s != ':') { p->err = true; free(key); return false; }
                p->s++;
            }
            if (!parse(p, &kid)) { free(key); return false; }
            kid.key = key;
            push(out, &kid, &cap);
            ws(p);
            if (*p->s == ',') { p->s++; continue; }
            if (*p->s == (obj ? '}' : ']')) { p->s++; return true; }
            p->err = true;
            return false;
        }
    }
    if (c == '"') { out->type = JSON_STR; out->str = pstr(p); return !p->err; }
    if (!strncmp(p->s, "true", 4)) { out->type = JSON_BOOL; out->b = true; p->s += 4; return true; }
    if (!strncmp(p->s, "false", 5)) { out->type = JSON_BOOL; p->s += 5; return true; }
    if (!strncmp(p->s, "null", 4)) { out->type = JSON_NULL; p->s += 4; return true; }
    char *end;
    out->num = strtod(p->s, &end);
    if (end == p->s) { p->err = true; return false; }
    out->type = JSON_NUM;
    p->s = end;
    return true;
}

static void free_kids(Json *j)
{
    for (int i = 0; i < j->nkids; i++) { free_kids(&j->kids[i]); free(j->kids[i].key); free(j->kids[i].str); }
    free(j->kids);
}

Json *json_parse(const char *text)
{
    P p = { text, false };
    Json *j = malloc(sizeof *j);
    if (!parse(&p, j)) { free_kids(j); free(j); return NULL; }
    return j;
}

void json_free(Json *j)
{
    if (!j) return;
    free_kids(j);
    free(j->str);
    free(j);
}

const Json *json_get(const Json *obj, const char *key)
{
    if (!obj || obj->type != JSON_OBJ) return NULL;
    for (int i = 0; i < obj->nkids; i++) if (obj->kids[i].key && !strcmp(obj->kids[i].key, key)) return &obj->kids[i];
    return NULL;
}

const Json *json_at(const Json *arr, int i)
{
    if (!arr || arr->type != JSON_ARR || i < 0 || i >= arr->nkids) return NULL;
    return &arr->kids[i];
}

double json_num(const Json *j, double dflt)
{
    if (!j) return dflt;
    if (j->type == JSON_NUM) return j->num;
    if (j->type == JSON_BOOL) return j->b ? 1 : 0;
    return dflt;
}

bool json_bool(const Json *j, bool dflt) { return (j && j->type == JSON_BOOL) ? j->b : dflt; }
