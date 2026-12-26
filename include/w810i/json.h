/* Короткие помощники к JSON из lh (lh/core/web/json). До первого вызова нужен host_default(). */
#ifndef JSON_H
#define JSON_H
#include <lh/core/web/json.h>
#include <stdbool.h>

typedef lh_web_json_node_t Json;
/* Все чтения принимают NULL: json_text(json_get(json_get(j, "error"), "desc")). */
Json *json_object(void);                         /* пустой объект */
Json *json_parse(const char *text);              /* NULL — это не JSON */
void json_free(Json *j);
Json *json_get(Json *object, const char *name);  /* поле или NULL */
Json *json_put(Json *object, const char *name);  /* то же поле, а если его нет — новое; значение задают lh_web_json_node_set_* */
void json_put_text(Json *object, const char *name, const char *text);
void json_push_text(Json *array, const char *text);
void json_remove(Json *object, const char *name);
bool json_is(const Json *j, lh_web_json_kind_t kind);
const char *json_text(const Json *j);            /* строка или NULL */
char *json_print(const Json *j, int indent);     /* indent 0 — в одну строку; освобождать free */
#endif
