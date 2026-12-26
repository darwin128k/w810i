#include "w810i/json.h"
#include <string.h>

static lh_str_view_t view(const char *text)
{
    lh_str_view_t v;
    lh_str_view_init_by_size(&v, text, strlen(text));
    return v;
}
Json *json_object(void)
{
    Json *j = lh_web_json_node_create();
    lh_web_json_node_set_object(j);
    return j;
}
Json *json_parse(const char *text)
{
    if (!text) { return NULL; }
    lh_web_json_reader_t reader;
    lh_web_json_reader_init(&reader, view(text));
    Json *j = lh_web_json_node_create();
    if (lh_web_json_reader_read(&reader, j)) { return j; }
    json_free(j);
    return NULL;
}
void json_free(Json *j) { if (j) { lh_web_json_node_destroy(j); } }
bool json_is(const Json *j, lh_web_json_kind_t kind) { return j && lh_web_json_node_has_kind(j, kind); }
Json *json_get(Json *object, const char *name) { return object ? lh_web_json_node_get_member_mut(object, view(name)) : NULL; }
Json *json_put(Json *object, const char *name)
{
    Json *j = json_get(object, name);
    if (!j) { lh_web_json_node_add_member(object, view(name), j = lh_web_json_node_create()); }
    return j;
}
void json_put_text(Json *object, const char *name, const char *text) { lh_web_json_node_set_str(json_put(object, name), view(text)); }
void json_push_text(Json *array, const char *text)
{
    Json *j = lh_web_json_node_create();
    lh_web_json_node_set_str(j, view(text));
    lh_web_json_node_push_back(array, j);
}
void json_remove(Json *object, const char *name) { lh_web_json_node_remove_member(object, view(name)); }
const char *json_text(const Json *j)
{
    return json_is(j, lh_web_json_kind_string) ? lh_str_get_data(lh_web_json_node_get_text(j)) : NULL;
}
char *json_print(const Json *j, int indent)
{
    lh_str_t out;
    lh_web_json_writer_t writer;
    lh_str_init(&out);
    lh_web_json_writer_init(&writer, &out, indent);
    lh_web_json_writer_write(&writer, j);
    char *text = strdup(lh_str_get_data(&out));
    lh_str_deinit(&out);
    return text;
}
