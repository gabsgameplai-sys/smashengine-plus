// sm_json.h — a small JSON reader for traces and test harnesses (not used by the sim).
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef enum JsonType { JSON_NULL, JSON_BOOL, JSON_NUM, JSON_STR, JSON_ARR, JSON_OBJ } JsonType;

typedef struct Json {
    JsonType type;
    double num;
    bool b;
    char *str;              // JSON_STR
    char *key;              // member name when inside an object
    struct Json *kids;      // array elements / object members
    int nkids;
} Json;

Json *json_parse(const char *text);     // NULL on error
void json_free(Json *j);
const Json *json_get(const Json *obj, const char *key);
const Json *json_at(const Json *arr, int i);
double json_num(const Json *j, double dflt);
bool json_bool(const Json *j, bool dflt);
