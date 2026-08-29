// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L

#include "chart_internal.h"

#include <errno.h>
#include <json-c/json.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <synapse/core.h>

#define SC_KNOWLEDGE_INPUT_LIMIT (64U * 1024U * 1024U)
#define SC_KNOWLEDGE_ID_LIMIT 4096U
#define SC_KNOWLEDGE_TAGS_LIMIT 4096U
#define SC_KNOWLEDGE_REFERENCE_LIMIT 65536U

static void set_error(char *error, size_t size, const char *format, ...) {
    if (!error || size == 0) return;
    va_list arguments;
    va_start(arguments, format);
    (void)vsnprintf(error, size, format, arguments);
    va_end(arguments);
}

static int utf8_valid(const unsigned char *data, size_t size, int reject_controls) {
    size_t i = 0;
    while (i < size) {
        unsigned char ch = data[i++];
        if (ch < 0x80U) {
            if (ch == 0 || (reject_controls && (ch < 0x20U || ch == 0x7fU))) return 0;
            continue;
        }
        unsigned length;
        uint32_t code;
        if ((ch & 0xe0U) == 0xc0U) { length = 2; code = ch & 0x1fU; if (code < 2) return 0; }
        else if ((ch & 0xf0U) == 0xe0U) { length = 3; code = ch & 0x0fU; }
        else if ((ch & 0xf8U) == 0xf0U) { length = 4; code = ch & 0x07U; }
        else return 0;
        if (i + length - 1U > size) return 0;
        for (unsigned j = 1; j < length; j++) {
            unsigned char next = data[i++];
            if ((next & 0xc0U) != 0x80U) return 0;
            code = (code << 6) | (next & 0x3fU);
        }
        if ((length == 3 && code < 0x800U) || (length == 4 && code < 0x10000U)
            || code > 0x10ffffU || (code >= 0xd800U && code <= 0xdfffU)) return 0;
    }
    return 1;
}

static int valid_hash(const char *value) {
    if (!value || strlen(value) != 64U) return 0;
    for (size_t i = 0; i < 64U; i++)
        if (!((value[i] >= '0' && value[i] <= '9')
              || (value[i] >= 'a' && value[i] <= 'f'))) return 0;
    return 1;
}

static const char *json_string(json_object *owner, const char *key, size_t limit,
                               int controls) {
    json_object *value = NULL;
    if (!json_object_object_get_ex(owner, key, &value)
        || !json_object_is_type(value, json_type_string)) return NULL;
    const char *text = json_object_get_string(value);
    size_t size = (size_t)json_object_get_string_len(value);
    if (size > limit || !utf8_valid((const unsigned char *)text, size, controls)) return NULL;
    return text;
}

static int json_size(json_object *owner, const char *key, size_t maximum, size_t *result) {
    json_object *value = NULL;
    if (!json_object_object_get_ex(owner, key, &value)
        || !json_object_is_type(value, json_type_int)) return -1;
    int64_t number = json_object_get_int64(value);
    if (number < 0 || (uint64_t)number > maximum) return -1;
    *result = (size_t)number;
    return 0;
}

static char *copy_text(const char *text, size_t limit) {
    size_t size = strlen(text);
    if (size > limit) return NULL;
    char *copy = malloc(size + 1U);
    if (copy) memcpy(copy, text, size + 1U);
    return copy;
}

static int valid_note_id(const char *id) {
    size_t size = strlen(id);
    if (size == 0 || size > SC_KNOWLEDGE_ID_LIMIT || id[0] == '/'
        || id[size - 1U] == '/' || strchr(id, '\\')) return 0;
    const char *cursor = id;
    while (*cursor) {
        const char *end = strchr(cursor, '/');
        size_t part = end ? (size_t)(end - cursor) : strlen(cursor);
        if (part == 0 || (part == 1 && cursor[0] == '.')
            || (part == 2 && cursor[0] == '.' && cursor[1] == '.')) return 0;
        cursor = end ? end + 1 : cursor + part;
    }
    return 1;
}

static char *join_tags(json_object *array, char *error, size_t error_size) {
    if (!array || !json_object_is_type(array, json_type_array)
        || json_object_array_length(array) > SC_MAX_VIEW_REFS) return NULL;
    size_t total = 0, count = json_object_array_length(array);
    for (size_t i = 0; i < count; i++) {
        json_object *item = json_object_array_get_idx(array, i);
        if (!item || !json_object_is_type(item, json_type_string)) return NULL;
        const char *value = json_object_get_string(item);
        size_t size = (size_t)json_object_get_string_len(item);
        if (size > SC_TAGS_LIMIT || !utf8_valid((const unsigned char *)value, size, 1)
            || total + (total ? 1U : 0U) + size > SC_KNOWLEDGE_TAGS_LIMIT) {
            set_error(error, error_size, "knowledge node tags exceed bound");
            return NULL;
        }
        total += (total ? 1U : 0U) + size;
    }
    char *joined = calloc(total + 1U, 1U);
    if (!joined) return NULL;
    size_t used = 0;
    for (size_t i = 0; i < count; i++) {
        const char *value = json_object_get_string(json_object_array_get_idx(array, i));
        size_t size = strlen(value);
        if (used) joined[used++] = ',';
        memcpy(joined + used, value, size);
        used += size;
    }
    return joined;
}

void sc_knowledge_graph_init(sc_knowledge_graph *graph) {
    if (graph) memset(graph, 0, sizeof(*graph));
}

void sc_knowledge_graph_free(sc_knowledge_graph *graph) {
    if (!graph) return;
    for (size_t i = 0; i < graph->node_count; i++) {
        free(graph->nodes[i].id);
        free(graph->nodes[i].title);
        free(graph->nodes[i].tags);
    }
    free(graph->scope);
    free(graph->nodes);
    free(graph->edges);
    sc_knowledge_graph_init(graph);
}

static int node_index(const sc_knowledge_graph *graph, const char *id) {
    size_t left = 0, right = graph->node_count;
    while (left < right) {
        size_t middle = left + (right - left) / 2U;
        int order = strcmp(graph->nodes[middle].id, id);
        if (order == 0) return (int)middle;
        if (order < 0) left = middle + 1U;
        else right = middle;
    }
    return -1;
}

static int parse_nodes(json_object *array, sc_knowledge_graph *graph,
                       char *error, size_t error_size) {
    if (!json_object_is_type(array, json_type_array)) return -1;
    size_t count = json_object_array_length(array);
    if (count == 0 || count > SC_MAX_ELEMENTS) return -1;
    graph->nodes = calloc(count, sizeof(*graph->nodes));
    if (!graph->nodes) return -1;
    graph->node_count = count;
    for (size_t i = 0; i < count; i++) {
        json_object *item = json_object_array_get_idx(array, i);
        json_object *aliases = NULL, *tags = NULL;
        const char *id = item ? json_string(item, "id", SC_KNOWLEDGE_ID_LIMIT, 1) : NULL;
        const char *title = item ? json_string(item, "title", SC_TITLE_LIMIT, 1) : NULL;
        const char *hash = item ? json_string(item, "sourceSha256", 64, 1) : NULL;
        const char *status = item ? json_string(item, "status", 16, 1) : NULL;
        size_t source_bytes = 0;
        if (!id || !title || !hash || !status || !valid_note_id(id) || !valid_hash(hash)
            || (strcmp(status, "parsed") != 0 && strcmp(status, "invalid") != 0)
            || (i && strcmp(graph->nodes[i - 1U].id, id) >= 0)
            || json_size(item, "sourceBytes", UINT32_MAX, &source_bytes) != 0
            || !json_object_object_get_ex(item, "aliases", &aliases)
            || !json_object_is_type(aliases, json_type_array)
            || json_object_array_length(aliases) > SC_MAX_VIEW_REFS
            || !json_object_object_get_ex(item, "tags", &tags)) {
            set_error(error, error_size, "knowledge graph contains an invalid or unsorted node");
            return -1;
        }
        for (size_t a = 0; a < json_object_array_length(aliases); a++) {
            json_object *alias = json_object_array_get_idx(aliases, a);
            if (!alias || !json_object_is_type(alias, json_type_string)
                || (size_t)json_object_get_string_len(alias) > SC_NAME_LIMIT
                || !utf8_valid((const unsigned char *)json_object_get_string(alias),
                               (size_t)json_object_get_string_len(alias), 1)) {
                set_error(error, error_size, "knowledge alias exceeds bound");
                return -1;
            }
        }
        graph->nodes[i].id = copy_text(id, SC_KNOWLEDGE_ID_LIMIT);
        graph->nodes[i].title = copy_text(title, SC_TITLE_LIMIT);
        graph->nodes[i].tags = join_tags(tags, error, error_size);
        graph->nodes[i].source_bytes = source_bytes;
        graph->nodes[i].parsed = strcmp(status, "parsed") == 0;
        if (!graph->nodes[i].id || !graph->nodes[i].title || !graph->nodes[i].tags)
            return -1;
        memcpy(graph->nodes[i].source_sha256, hash, 65U);
    }
    return 0;
}

static int parse_edges(json_object *array, sc_knowledge_graph *graph,
                       char *error, size_t error_size) {
    if (!json_object_is_type(array, json_type_array)) return -1;
    size_t count = json_object_array_length(array);
    if (count > SC_MAX_RELATIONSHIPS) return -1;
    graph->edges = calloc(count ? count : 1U, sizeof(*graph->edges));
    if (!graph->edges) return -1;
    graph->edge_count = count;
    size_t previous_source = 0, previous_destination = 0;
    for (size_t i = 0; i < count; i++) {
        json_object *item = json_object_array_get_idx(array, i);
        const char *source = item ? json_string(item, "source", SC_KNOWLEDGE_ID_LIMIT, 1) : NULL;
        const char *destination = item
                                  ? json_string(item, "destination", SC_KNOWLEDGE_ID_LIMIT, 1)
                                  : NULL;
        size_t occurrences = 0;
        int source_index = source ? node_index(graph, source) : -1;
        int destination_index = destination ? node_index(graph, destination) : -1;
        if (!source || !destination || source_index < 0 || destination_index < 0
            || source_index == destination_index
            || json_size(item, "count", SC_KNOWLEDGE_REFERENCE_LIMIT, &occurrences) != 0
            || occurrences == 0
            || (i && ((size_t)source_index < previous_source
                      || ((size_t)source_index == previous_source
                          && (size_t)destination_index <= previous_destination)))) {
            set_error(error, error_size, "knowledge graph contains an invalid or unsorted edge");
            return -1;
        }
        sc_knowledge_edge *edge = &graph->edges[i];
        edge->source_index = (size_t)source_index;
        edge->destination_index = (size_t)destination_index;
        edge->count = occurrences;
        if (occurrences > 1U)
            (void)snprintf(edge->label, sizeof(edge->label), "%zu links", occurrences);
        previous_source = edge->source_index;
        previous_destination = edge->destination_index;
    }
    return 0;
}

static json_object *parse_root(const char *data, size_t size) {
    if (size == 0 || size > INT32_MAX) return NULL;
    json_tokener *tokener = json_tokener_new_ex(128);
    if (!tokener) return NULL;
    json_object *root = json_tokener_parse_ex(tokener, data, (int)size);
    enum json_tokener_error status = json_tokener_get_error(tokener);
    size_t consumed = json_tokener_get_parse_end(tokener);
    while (consumed < size && (data[consumed] == ' ' || data[consumed] == '\t'
                              || data[consumed] == '\r' || data[consumed] == '\n')) consumed++;
    json_tokener_free(tokener);
    if (status != json_tokener_success || !root || consumed != size
        || !json_object_is_type(root, json_type_object)) {
        if (root) json_object_put(root);
        return NULL;
    }
    return root;
}

int sc_knowledge_graph_try_load(const char *path, sc_knowledge_graph *graph,
                                char *error, size_t error_size) {
    struct stat status;
    if (lstat(path, &status) != 0 || !S_ISREG(status.st_mode) || status.st_size < 0
        || (uint64_t)status.st_size > SC_KNOWLEDGE_INPUT_LIMIT) return 1;
    size_t size = 0;
    char *data = synapse_read_file(path, SC_KNOWLEDGE_INPUT_LIMIT, &size);
    if (!data || size != (size_t)status.st_size) { free(data); return 1; }
    json_object *root = parse_root(data, size);
    free(data);
    if (!root) return 1;
    const char *schema = json_string(root, "schema", 128, 1);
    if (!schema || strcmp(schema, "synapse.knowledge.graph/v1") != 0) {
        json_object_put(root);
        return 1;
    }
    sc_knowledge_graph_init(graph);
    const char *hash = json_string(root, "vaultSha256", 64, 1);
    const char *scope = json_string(root, "scope", SC_KNOWLEDGE_ID_LIMIT, 1);
    json_object *summary = NULL, *nodes = NULL, *edges = NULL, *unresolved = NULL;
    size_t expected_nodes = 0, expected_edges = 0, expected_unresolved = 0, depth = 0;
    int valid = hash && valid_hash(hash) && scope
                && json_size(root, "depth", 8U, &depth) == 0
                && ((scope[0] == '\0' && depth == 0U)
                    || (scope[0] != '\0' && valid_note_id(scope)))
                && json_object_object_get_ex(root, "summary", &summary)
                && json_object_is_type(summary, json_type_object)
                && json_size(summary, "nodes", SC_MAX_ELEMENTS, &expected_nodes) == 0
                && json_size(summary, "edges", SC_MAX_RELATIONSHIPS, &expected_edges) == 0
                && json_size(summary, "unresolved", SC_KNOWLEDGE_REFERENCE_LIMIT,
                             &expected_unresolved) == 0
                && json_object_object_get_ex(root, "nodes", &nodes)
                && json_object_object_get_ex(root, "edges", &edges)
                && json_object_object_get_ex(root, "unresolved", &unresolved)
                && json_object_is_type(unresolved, json_type_array)
                && json_object_array_length(unresolved) == expected_unresolved;
    if (!valid || parse_nodes(nodes, graph, error, error_size) != 0
        || parse_edges(edges, graph, error, error_size) != 0
        || graph->node_count != expected_nodes || graph->edge_count != expected_edges
        || (scope[0] && node_index(graph, scope) < 0)) {
        if (!error[0]) set_error(error, error_size, "invalid synapse.knowledge.graph/v1 input");
        sc_knowledge_graph_free(graph);
        json_object_put(root);
        return -1;
    }
    graph->scope = copy_text(scope, SC_KNOWLEDGE_ID_LIMIT);
    if (!graph->scope) {
        sc_knowledge_graph_free(graph);
        json_object_put(root);
        return -1;
    }
    memcpy(graph->vault_sha256, hash, 65U);
    graph->depth = (unsigned)depth;
    graph->unresolved_count = expected_unresolved;
    json_object_put(root);
    return 0;
}

int sc_scene_build_knowledge(const sc_knowledge_graph *graph, sc_scene *scene,
                             char *error, size_t error_size) {
    if (!graph || !scene || graph->node_count == 0) {
        set_error(error, error_size, "knowledge graph has no renderable notes");
        return -1;
    }
    sc_scene_init(scene);
    scene->nodes = calloc(graph->node_count, sizeof(*scene->nodes));
    scene->edges = calloc(graph->edge_count ? graph->edge_count : 1U,
                          sizeof(*scene->edges));
    if (!scene->nodes || !scene->edges) {
        sc_scene_free(scene);
        return -1;
    }
    scene->family = "knowledge-graph";
    scene->key = "global";
    scene->title = "Knowledge Graph";
    scene->kind = "knowledge-graph";
    scene->scope_id = "";
    scene->node_count = graph->node_count;
    scene->edge_count = graph->edge_count;
    for (size_t i = 0; i < graph->node_count; i++) {
        const sc_knowledge_node *note = &graph->nodes[i];
        scene->nodes[i] = (sc_scene_node){
            .id = note->id,
            .name = note->title,
            .description = note->id,
            .subtitle = "",
            .tags = note->tags,
            .kind = note->parsed ? "note" : "invalid-note",
            .style = note->parsed ? SC_SCENE_STYLE_NOTE : SC_SCENE_STYLE_EXTERNAL
        };
    }
    for (size_t i = 0; i < graph->edge_count; i++) {
        const sc_knowledge_edge *edge = &graph->edges[i];
        scene->edges[i] = (sc_scene_edge){
            .id = "",
            .source_id = graph->nodes[edge->source_index].id,
            .destination_id = graph->nodes[edge->destination_index].id,
            .label = edge->label,
            .tags = "",
            .source_index = edge->source_index,
            .destination_index = edge->destination_index,
            .order = 0
        };
    }
    return 0;
}
