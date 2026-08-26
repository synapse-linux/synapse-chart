// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L

#include "chart_internal.h"

#include <archive.h>
#include <archive_entry.h>
#include <errno.h>
#include <fcntl.h>
#include <openssl/evp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <synapse/core.h>

static void set_error(char *error, size_t size, const char *format, ...) {
    if (!error || size == 0) return;
    va_list arguments;
    va_start(arguments, format);
    (void)vsnprintf(error, size, format, arguments);
    va_end(arguments);
}

static int grow_array(void **pointer, size_t *capacity, size_t count, size_t item_size,
                      size_t maximum) {
    if (count < *capacity) return 0;
    if (count >= maximum) {
        errno = E2BIG;
        return -1;
    }
    size_t next = *capacity ? *capacity * 2U : 32U;
    if (next > maximum) next = maximum;
    if (next <= count || next > SIZE_MAX / item_size) {
        errno = EOVERFLOW;
        return -1;
    }
    void *grown = realloc(*pointer, next * item_size);
    if (!grown) return -1;
    memset((char *)grown + (*capacity * item_size), 0, (next - *capacity) * item_size);
    *pointer = grown;
    *capacity = next;
    return 0;
}

void sc_model_init(sc_model *model) {
    memset(model, 0, sizeof(*model));
}

void sc_model_free(sc_model *model) {
    if (!model) return;
    for (size_t i = 0; i < model->view_count; i++) {
        free(model->views[i].elements);
        free(model->views[i].relationships);
    }
    free(model->views);
    free(model->relationships);
    free(model->elements);
    sc_model_init(model);
}

const char *sc_element_kind_name(sc_element_kind kind) {
    switch (kind) {
    case SC_ELEMENT_PERSON: return "person";
    case SC_ELEMENT_SOFTWARE_SYSTEM: return "software-system";
    case SC_ELEMENT_CONTAINER: return "container";
    case SC_ELEMENT_COMPONENT: return "component";
    case SC_ELEMENT_DEPLOYMENT_NODE: return "deployment-node";
    case SC_ELEMENT_INFRASTRUCTURE_NODE: return "infrastructure-node";
    case SC_ELEMENT_CONTAINER_INSTANCE: return "container-instance";
    case SC_ELEMENT_SOFTWARE_SYSTEM_INSTANCE: return "software-system-instance";
    }
    return "unknown";
}

const char *sc_view_kind_name(sc_view_kind kind) {
    switch (kind) {
    case SC_VIEW_SYSTEM_CONTEXT: return "system-context";
    case SC_VIEW_CONTAINER: return "container";
    case SC_VIEW_COMPONENT: return "component";
    case SC_VIEW_DYNAMIC: return "dynamic";
    case SC_VIEW_DEPLOYMENT: return "deployment";
    }
    return "unknown";
}

static int parse_element_kind(const char *text, sc_element_kind *kind) {
    for (int i = SC_ELEMENT_PERSON; i <= SC_ELEMENT_SOFTWARE_SYSTEM_INSTANCE; i++) {
        if (strcmp(text, sc_element_kind_name((sc_element_kind)i)) == 0) {
            *kind = (sc_element_kind)i;
            return 0;
        }
    }
    return -1;
}

static int parse_view_kind(const char *text, sc_view_kind *kind) {
    for (int i = SC_VIEW_SYSTEM_CONTEXT; i <= SC_VIEW_DEPLOYMENT; i++) {
        if (strcmp(text, sc_view_kind_name((sc_view_kind)i)) == 0) {
            *kind = (sc_view_kind)i;
            return 0;
        }
    }
    return -1;
}

const sc_element *sc_find_element(const sc_model *model, const char *id) {
    for (size_t i = 0; i < model->element_count; i++) {
        if (strcmp(model->elements[i].id, id) == 0) return &model->elements[i];
    }
    return NULL;
}

const sc_relationship *sc_find_relationship(const sc_model *model, const char *id) {
    for (size_t i = 0; i < model->relationship_count; i++) {
        if (strcmp(model->relationships[i].id, id) == 0) return &model->relationships[i];
    }
    return NULL;
}

const sc_view *sc_find_view(const sc_model *model, const char *key) {
    for (size_t i = 0; i < model->view_count; i++) {
        if (strcmp(model->views[i].key, key) == 0) return &model->views[i];
    }
    return NULL;
}

static int copy_text(char *destination, size_t capacity, const char *source, size_t source_length,
                     const char *field, char *error, size_t error_size) {
    if (!source) source = "";
    if (source_length >= capacity || memchr(source, '\0', source_length) != NULL) {
        set_error(error, error_size, "%s exceeds its bound or contains NUL", field);
        return -1;
    }
    memcpy(destination, source, source_length);
    destination[source_length] = '\0';
    return 0;
}

static int json_text(json_object *object, const char *key, char *destination, size_t capacity,
                     int required, char *error, size_t error_size) {
    json_object *value = NULL;
    if (!json_object_object_get_ex(object, key, &value) || json_object_is_type(value, json_type_null)) {
        if (required) {
            set_error(error, error_size, "missing string field: %s", key);
            return -1;
        }
        destination[0] = '\0';
        return 0;
    }
    if (!json_object_is_type(value, json_type_string)) {
        set_error(error, error_size, "field is not a string: %s", key);
        return -1;
    }
    const char *text = json_object_get_string(value);
    size_t length = (size_t)json_object_get_string_len(value);
    if (required && length == 0) {
        set_error(error, error_size, "empty required string field: %s", key);
        return -1;
    }
    return copy_text(destination, capacity, text, length, key, error, error_size);
}

static int json_integer(json_object *object, const char *key, int fallback, int *result,
                        char *error, size_t error_size) {
    json_object *value = NULL;
    if (!json_object_object_get_ex(object, key, &value) || json_object_is_type(value, json_type_null)) {
        *result = fallback;
        return 0;
    }
    int64_t number = 0;
    if (json_object_is_type(value, json_type_int)) {
        number = json_object_get_int64(value);
    } else if (json_object_is_type(value, json_type_string)) {
        const char *text = json_object_get_string(value);
        char *end = NULL;
        errno = 0;
        long long parsed = strtoll(text, &end, 10);
        if (errno != 0 || !text[0] || !end || *end != '\0') {
            set_error(error, error_size, "field is not an integer: %s", key);
            return -1;
        }
        number = (int64_t)parsed;
    } else {
        set_error(error, error_size, "field is not an integer: %s", key);
        return -1;
    }
    if (number < -10000000 || number > 10000000) {
        set_error(error, error_size, "integer field out of bounds: %s", key);
        return -1;
    }
    *result = (int)number;
    return 0;
}

static int add_element(sc_model *model, const sc_element *candidate, char *error, size_t error_size) {
    if (sc_find_element(model, candidate->id)) {
        set_error(error, error_size, "duplicate element id: %s", candidate->id);
        return -1;
    }
    if (grow_array((void **)&model->elements, &model->element_capacity, model->element_count,
                   sizeof(*model->elements), SC_MAX_ELEMENTS) != 0) {
        set_error(error, error_size, "too many elements or allocation failure");
        return -1;
    }
    model->elements[model->element_count++] = *candidate;
    return 0;
}

static int add_relationship(sc_model *model, const sc_relationship *candidate,
                            char *error, size_t error_size) {
    if (sc_find_relationship(model, candidate->id)) return 0;
    if (grow_array((void **)&model->relationships, &model->relationship_capacity,
                   model->relationship_count, sizeof(*model->relationships),
                   SC_MAX_RELATIONSHIPS) != 0) {
        set_error(error, error_size, "too many relationships or allocation failure");
        return -1;
    }
    model->relationships[model->relationship_count++] = *candidate;
    return 0;
}

static int parse_relationships(json_object *owner, sc_model *model, char *error,
                               size_t error_size) {
    json_object *array = NULL;
    if (!json_object_object_get_ex(owner, "relationships", &array)
        || json_object_is_type(array, json_type_null)) return 0;
    if (!json_object_is_type(array, json_type_array)) {
        set_error(error, error_size, "relationships is not an array");
        return -1;
    }
    size_t count = json_object_array_length(array);
    if (count > SC_MAX_RELATIONSHIPS) {
        set_error(error, error_size, "relationship array exceeds limit");
        return -1;
    }
    for (size_t i = 0; i < count; i++) {
        json_object *item = json_object_array_get_idx(array, i);
        if (!item || !json_object_is_type(item, json_type_object)) {
            set_error(error, error_size, "relationship entry is not an object");
            return -1;
        }
        sc_relationship relationship = {0};
        if (json_text(item, "id", relationship.id, sizeof(relationship.id), 1, error, error_size)
            || json_text(item, "sourceId", relationship.source_id,
                         sizeof(relationship.source_id), 1, error, error_size)
            || json_text(item, "destinationId", relationship.destination_id,
                         sizeof(relationship.destination_id), 1, error, error_size)
            || json_text(item, "description", relationship.description,
                         sizeof(relationship.description), 0, error, error_size)
            || json_text(item, "technology", relationship.technology,
                         sizeof(relationship.technology), 0, error, error_size)
            || json_text(item, "tags", relationship.tags, sizeof(relationship.tags),
                         0, error, error_size)
            || json_integer(item, "order", 0, &relationship.order, error, error_size)) return -1;
        if (add_relationship(model, &relationship, error, error_size) != 0) return -1;
    }
    return 0;
}

static int parse_element(json_object *object, sc_element_kind kind, const char *parent_id,
                         sc_model *model, char *error, size_t error_size);

static int parse_element_array(json_object *owner, const char *key, sc_element_kind kind,
                               const char *parent_id, sc_model *model, char *error,
                               size_t error_size) {
    json_object *array = NULL;
    if (!json_object_object_get_ex(owner, key, &array) || json_object_is_type(array, json_type_null)) return 0;
    if (!json_object_is_type(array, json_type_array)) {
        set_error(error, error_size, "%s is not an array", key);
        return -1;
    }
    size_t count = json_object_array_length(array);
    if (count > SC_MAX_ELEMENTS) {
        set_error(error, error_size, "%s exceeds element limit", key);
        return -1;
    }
    for (size_t i = 0; i < count; i++) {
        json_object *item = json_object_array_get_idx(array, i);
        if (!item || !json_object_is_type(item, json_type_object)
            || parse_element(item, kind, parent_id, model, error, error_size) != 0) return -1;
    }
    return 0;
}

static int parse_element(json_object *object, sc_element_kind kind, const char *parent_id,
                         sc_model *model, char *error, size_t error_size) {
    sc_element element = {.kind = kind};
    if (json_text(object, "id", element.id, sizeof(element.id), 1, error, error_size)
        || json_text(object, "name", element.name, sizeof(element.name),
                     kind != SC_ELEMENT_CONTAINER_INSTANCE
                     && kind != SC_ELEMENT_SOFTWARE_SYSTEM_INSTANCE, error, error_size)
        || json_text(object, "description", element.description, sizeof(element.description),
                     0, error, error_size)
        || json_text(object, "technology", element.technology, sizeof(element.technology),
                     0, error, error_size)
        || json_text(object, "tags", element.tags, sizeof(element.tags), 0, error, error_size)) return -1;
    if (parent_id && copy_text(element.parent_id, sizeof(element.parent_id), parent_id,
                               strlen(parent_id), "parentId", error, error_size) != 0) return -1;
    const char *reference_key = NULL;
    if (kind == SC_ELEMENT_CONTAINER_INSTANCE) reference_key = "containerId";
    else if (kind == SC_ELEMENT_SOFTWARE_SYSTEM_INSTANCE) reference_key = "softwareSystemId";
    if (reference_key && json_text(object, reference_key, element.referenced_id,
                                   sizeof(element.referenced_id), 1, error, error_size) != 0) return -1;
    if (add_element(model, &element, error, error_size) != 0) return -1;
    if (parse_relationships(object, model, error, error_size) != 0) return -1;

    if (kind == SC_ELEMENT_SOFTWARE_SYSTEM) {
        if (parse_element_array(object, "containers", SC_ELEMENT_CONTAINER, element.id,
                                model, error, error_size) != 0) return -1;
    } else if (kind == SC_ELEMENT_CONTAINER) {
        if (parse_element_array(object, "components", SC_ELEMENT_COMPONENT, element.id,
                                model, error, error_size) != 0) return -1;
    }
    return 0;
}

static int parse_deployment_node(json_object *object, const char *parent_id, sc_model *model,
                                 char *error, size_t error_size) {
    if (parse_element(object, SC_ELEMENT_DEPLOYMENT_NODE, parent_id, model, error, error_size) != 0)
        return -1;
    char id[SC_ID_LIMIT + 1];
    if (json_text(object, "id", id, sizeof(id), 1, error, error_size) != 0) return -1;
    if (parse_element_array(object, "containerInstances", SC_ELEMENT_CONTAINER_INSTANCE, id,
                            model, error, error_size) != 0
        || parse_element_array(object, "softwareSystemInstances",
                               SC_ELEMENT_SOFTWARE_SYSTEM_INSTANCE, id,
                               model, error, error_size) != 0
        || parse_element_array(object, "infrastructureNodes",
                               SC_ELEMENT_INFRASTRUCTURE_NODE, id,
                               model, error, error_size) != 0) return -1;
    json_object *children = NULL;
    if (!json_object_object_get_ex(object, "children", &children)
        || json_object_is_type(children, json_type_null)) return 0;
    if (!json_object_is_type(children, json_type_array)) {
        set_error(error, error_size, "deployment children is not an array");
        return -1;
    }
    size_t count = json_object_array_length(children);
    for (size_t i = 0; i < count; i++) {
        json_object *child = json_object_array_get_idx(children, i);
        if (!child || !json_object_is_type(child, json_type_object)
            || parse_deployment_node(child, id, model, error, error_size) != 0) return -1;
    }
    return 0;
}

static int add_view(sc_model *model, sc_view *view, char *error, size_t error_size) {
    if (sc_find_view(model, view->key)) {
        set_error(error, error_size, "duplicate view key: %s", view->key);
        return -1;
    }
    if (grow_array((void **)&model->views, &model->view_capacity, model->view_count,
                   sizeof(*model->views), SC_MAX_VIEWS) != 0) {
        set_error(error, error_size, "too many views or allocation failure");
        return -1;
    }
    model->views[model->view_count++] = *view;
    memset(view, 0, sizeof(*view));
    return 0;
}

static int parse_view(json_object *object, sc_view_kind kind, sc_model *model,
                      char *error, size_t error_size) {
    sc_view view = {.kind = kind};
    const char *scope_key = kind == SC_VIEW_CONTAINER ? "softwareSystemId"
                           : kind == SC_VIEW_COMPONENT ? "containerId"
                           : kind == SC_VIEW_SYSTEM_CONTEXT ? "softwareSystemId" : NULL;
    if (json_text(object, "key", view.key, sizeof(view.key), 1, error, error_size)
        || json_text(object, "title", view.title, sizeof(view.title), 0, error, error_size)
        || json_text(object, "description", view.description, sizeof(view.description),
                     0, error, error_size)
        || json_text(object, "environment", view.environment, sizeof(view.environment),
                     0, error, error_size)) goto fail;
    if (!view.title[0]) {
        if (copy_text(view.title, sizeof(view.title), view.key, strlen(view.key),
                      "title", error, error_size) != 0) goto fail;
    }
    if (scope_key && json_text(object, scope_key, view.scope_id, sizeof(view.scope_id),
                               0, error, error_size) != 0) goto fail;

    json_object *elements = NULL;
    if (json_object_object_get_ex(object, "elements", &elements)
        && !json_object_is_type(elements, json_type_null)) {
        if (!json_object_is_type(elements, json_type_array)) {
            set_error(error, error_size, "view elements is not an array");
            goto fail;
        }
        size_t count = json_object_array_length(elements);
        if (count > SC_MAX_VIEW_REFS) {
            set_error(error, error_size, "view element count exceeds limit");
            goto fail;
        }
        view.elements = calloc(count ? count : 1, sizeof(*view.elements));
        if (!view.elements) goto fail;
        for (size_t i = 0; i < count; i++) {
            json_object *item = json_object_array_get_idx(elements, i);
            if (!item || !json_object_is_type(item, json_type_object)
                || json_text(item, "id", view.elements[i].id,
                             sizeof(view.elements[i].id), 1, error, error_size)
                || json_integer(item, "x", 0, &view.elements[i].x, error, error_size)
                || json_integer(item, "y", 0, &view.elements[i].y, error, error_size)
                || json_integer(item, "width", 0, &view.elements[i].width, error, error_size)
                || json_integer(item, "height", 0, &view.elements[i].height, error, error_size)) goto fail;
        }
        view.element_count = count;
    }

    json_object *relationships = NULL;
    if (json_object_object_get_ex(object, "relationships", &relationships)
        && !json_object_is_type(relationships, json_type_null)) {
        if (!json_object_is_type(relationships, json_type_array)) {
            set_error(error, error_size, "view relationships is not an array");
            goto fail;
        }
        size_t count = json_object_array_length(relationships);
        if (count > SC_MAX_VIEW_REFS) {
            set_error(error, error_size, "view relationship count exceeds limit");
            goto fail;
        }
        view.relationships = calloc(count ? count : 1, sizeof(*view.relationships));
        if (!view.relationships) goto fail;
        for (size_t i = 0; i < count; i++) {
            json_object *item = json_object_array_get_idx(relationships, i);
            if (!item || !json_object_is_type(item, json_type_object)
                || json_text(item, "id", view.relationships[i].id,
                             sizeof(view.relationships[i].id), 1, error, error_size)
                || json_integer(item, "order", (int)i + 1, &view.relationships[i].order,
                                error, error_size)) goto fail;
        }
        view.relationship_count = count;
    }
    if (add_view(model, &view, error, error_size) != 0) goto fail;
    return 0;
fail:
    free(view.elements);
    free(view.relationships);
    if (!error[0]) set_error(error, error_size, "failed to parse view");
    return -1;
}

static int parse_view_array(json_object *views, const char *key, sc_view_kind kind,
                            sc_model *model, char *error, size_t error_size) {
    json_object *array = NULL;
    if (!json_object_object_get_ex(views, key, &array) || json_object_is_type(array, json_type_null))
        return 0;
    if (!json_object_is_type(array, json_type_array)) {
        set_error(error, error_size, "%s is not an array", key);
        return -1;
    }
    size_t count = json_object_array_length(array);
    if (count > SC_MAX_VIEWS) {
        set_error(error, error_size, "%s exceeds view limit", key);
        return -1;
    }
    for (size_t i = 0; i < count; i++) {
        json_object *item = json_object_array_get_idx(array, i);
        if (!item || !json_object_is_type(item, json_type_object)
            || parse_view(item, kind, model, error, error_size) != 0) return -1;
    }
    return 0;
}

static json_object *parse_json_root(const char *data, size_t size, char *error,
                                    size_t error_size) {
    json_tokener *tokener = json_tokener_new_ex(128);
    if (!tokener) {
        set_error(error, error_size, "cannot allocate JSON parser");
        return NULL;
    }
    json_object *root = json_tokener_parse_ex(tokener, data, (int)size);
    enum json_tokener_error status = json_tokener_get_error(tokener);
    size_t consumed = json_tokener_get_parse_end(tokener);
    if (status != json_tokener_success || !root) {
        set_error(error, error_size, "invalid JSON: %s", json_tokener_error_desc(status));
        if (root) json_object_put(root);
        json_tokener_free(tokener);
        return NULL;
    }
    while (consumed < size && (data[consumed] == ' ' || data[consumed] == '\t'
                              || data[consumed] == '\r' || data[consumed] == '\n')) consumed++;
    if (consumed != size || !json_object_is_type(root, json_type_object)) {
        set_error(error, error_size, consumed != size ? "trailing data after JSON" : "JSON root is not an object");
        json_object_put(root);
        json_tokener_free(tokener);
        return NULL;
    }
    json_tokener_free(tokener);
    return root;
}

static int resolve_instances_and_validate(sc_model *model, char *error, size_t error_size) {
    for (size_t i = 0; i < model->element_count; i++) {
        sc_element *element = &model->elements[i];
        if (element->referenced_id[0]) {
            const sc_element *reference = sc_find_element(model, element->referenced_id);
            if (!reference) {
                set_error(error, error_size, "instance %s references missing element %s",
                          element->id, element->referenced_id);
                return -1;
            }
            if (!element->name[0]
                && copy_text(element->name, sizeof(element->name), reference->name,
                             strlen(reference->name), "instance name", error, error_size) != 0) return -1;
            if (!element->description[0]) {
                if (copy_text(element->description, sizeof(element->description),
                              reference->description, strlen(reference->description),
                              "instance description", error, error_size) != 0) return -1;
            }
            if (!element->technology[0]) {
                if (copy_text(element->technology, sizeof(element->technology),
                              reference->technology, strlen(reference->technology),
                              "instance technology", error, error_size) != 0) return -1;
            }
        }
    }
    for (size_t i = 0; i < model->relationship_count; i++) {
        sc_relationship *relationship = &model->relationships[i];
        if (!sc_find_element(model, relationship->source_id)
            || !sc_find_element(model, relationship->destination_id)) {
            set_error(error, error_size, "relationship %s has a missing endpoint", relationship->id);
            return -1;
        }
    }
    for (size_t i = 0; i < model->view_count; i++) {
        sc_view *view = &model->views[i];
        for (size_t j = 0; j < view->element_count; j++) {
            if (!sc_find_element(model, view->elements[j].id)) {
                set_error(error, error_size, "view %s references missing element %s",
                          view->key, view->elements[j].id);
                return -1;
            }
        }
        for (size_t j = 0; j < view->relationship_count; j++) {
            if (!sc_find_relationship(model, view->relationships[j].id)) {
                set_error(error, error_size, "view %s references missing relationship %s",
                          view->key, view->relationships[j].id);
                return -1;
            }
        }
    }
    if (model->element_count == 0 || model->view_count == 0) {
        set_error(error, error_size, "model must contain at least one element and one view");
        return -1;
    }
    return 0;
}

int sc_model_from_structurizr_json(const char *data, size_t size, sc_model *model,
                                  char *error, size_t error_size) {
    json_object *root = parse_json_root(data, size, error, error_size);
    if (!root) return -1;
    json_object *model_object = NULL;
    json_object *views = NULL;
    int result = -1;
    if (json_text(root, "name", model->name, sizeof(model->name), 1, error, error_size)
        || json_text(root, "description", model->description, sizeof(model->description),
                     0, error, error_size)) goto done;
    if (!json_object_object_get_ex(root, "model", &model_object)
        || !json_object_is_type(model_object, json_type_object)) {
        set_error(error, error_size, "missing Structurizr model object");
        goto done;
    }
    if (parse_element_array(model_object, "people", SC_ELEMENT_PERSON, "", model,
                            error, error_size) != 0
        || parse_element_array(model_object, "softwareSystems", SC_ELEMENT_SOFTWARE_SYSTEM,
                               "", model, error, error_size) != 0) goto done;
    json_object *deployment_nodes = NULL;
    if (json_object_object_get_ex(model_object, "deploymentNodes", &deployment_nodes)
        && !json_object_is_type(deployment_nodes, json_type_null)) {
        if (!json_object_is_type(deployment_nodes, json_type_array)) {
            set_error(error, error_size, "deploymentNodes is not an array");
            goto done;
        }
        size_t count = json_object_array_length(deployment_nodes);
        for (size_t i = 0; i < count; i++) {
            json_object *node = json_object_array_get_idx(deployment_nodes, i);
            if (!node || !json_object_is_type(node, json_type_object)
                || parse_deployment_node(node, "", model, error, error_size) != 0) goto done;
        }
    }
    if (!json_object_object_get_ex(root, "views", &views)
        || !json_object_is_type(views, json_type_object)) {
        set_error(error, error_size, "missing Structurizr views object");
        goto done;
    }
    if (parse_view_array(views, "systemContextViews", SC_VIEW_SYSTEM_CONTEXT, model, error, error_size)
        || parse_view_array(views, "containerViews", SC_VIEW_CONTAINER, model, error, error_size)
        || parse_view_array(views, "componentViews", SC_VIEW_COMPONENT, model, error, error_size)
        || parse_view_array(views, "dynamicViews", SC_VIEW_DYNAMIC, model, error, error_size)
        || parse_view_array(views, "deploymentViews", SC_VIEW_DEPLOYMENT, model, error, error_size)) goto done;
    if (resolve_instances_and_validate(model, error, error_size) != 0) goto done;
    result = 0;
done:
    json_object_put(root);
    return result;
}

static json_object *new_string(const char *value) {
    return json_object_new_string(value ? value : "");
}

char *sc_model_to_json(const sc_model *model, size_t *size_out) {
    json_object *root = json_object_new_object();
    json_object *elements = json_object_new_array();
    json_object *relationships = json_object_new_array();
    json_object *views = json_object_new_array();
    if (!root || !elements || !relationships || !views) goto fail;
    json_object_object_add(root, "schema", new_string("synapse.chart.model/v1"));
    json_object_object_add(root, "kind", new_string("c4"));
    json_object_object_add(root, "name", new_string(model->name));
    json_object_object_add(root, "description", new_string(model->description));
    json_object_object_add(root, "sourceSha256", new_string(model->source_sha256));
    for (size_t i = 0; i < model->element_count; i++) {
        const sc_element *element = &model->elements[i];
        json_object *item = json_object_new_object();
        json_object_object_add(item, "id", new_string(element->id));
        json_object_object_add(item, "kind", new_string(sc_element_kind_name(element->kind)));
        json_object_object_add(item, "name", new_string(element->name));
        json_object_object_add(item, "description", new_string(element->description));
        json_object_object_add(item, "technology", new_string(element->technology));
        json_object_object_add(item, "tags", new_string(element->tags));
        json_object_object_add(item, "parentId", new_string(element->parent_id));
        json_object_object_add(item, "referencedId", new_string(element->referenced_id));
        json_object_array_add(elements, item);
    }
    for (size_t i = 0; i < model->relationship_count; i++) {
        const sc_relationship *relationship = &model->relationships[i];
        json_object *item = json_object_new_object();
        json_object_object_add(item, "id", new_string(relationship->id));
        json_object_object_add(item, "sourceId", new_string(relationship->source_id));
        json_object_object_add(item, "destinationId", new_string(relationship->destination_id));
        json_object_object_add(item, "description", new_string(relationship->description));
        json_object_object_add(item, "technology", new_string(relationship->technology));
        json_object_object_add(item, "tags", new_string(relationship->tags));
        json_object_object_add(item, "order", json_object_new_int(relationship->order));
        json_object_array_add(relationships, item);
    }
    for (size_t i = 0; i < model->view_count; i++) {
        const sc_view *view = &model->views[i];
        json_object *item = json_object_new_object();
        json_object *element_refs = json_object_new_array();
        json_object *relationship_refs = json_object_new_array();
        json_object_object_add(item, "key", new_string(view->key));
        json_object_object_add(item, "kind", new_string(sc_view_kind_name(view->kind)));
        json_object_object_add(item, "title", new_string(view->title));
        json_object_object_add(item, "description", new_string(view->description));
        json_object_object_add(item, "scopeId", new_string(view->scope_id));
        json_object_object_add(item, "environment", new_string(view->environment));
        for (size_t j = 0; j < view->element_count; j++) {
            json_object *reference = json_object_new_object();
            json_object_object_add(reference, "id", new_string(view->elements[j].id));
            json_object_object_add(reference, "x", json_object_new_int(view->elements[j].x));
            json_object_object_add(reference, "y", json_object_new_int(view->elements[j].y));
            json_object_object_add(reference, "width", json_object_new_int(view->elements[j].width));
            json_object_object_add(reference, "height", json_object_new_int(view->elements[j].height));
            json_object_array_add(element_refs, reference);
        }
        for (size_t j = 0; j < view->relationship_count; j++) {
            json_object *reference = json_object_new_object();
            json_object_object_add(reference, "id", new_string(view->relationships[j].id));
            json_object_object_add(reference, "order", json_object_new_int(view->relationships[j].order));
            json_object_array_add(relationship_refs, reference);
        }
        json_object_object_add(item, "elements", element_refs);
        json_object_object_add(item, "relationships", relationship_refs);
        json_object_array_add(views, item);
    }
    json_object_object_add(root, "elements", elements);
    json_object_object_add(root, "relationships", relationships);
    json_object_object_add(root, "views", views);
    const char *serialized = json_object_to_json_string_ext(
        root, JSON_C_TO_STRING_PLAIN | JSON_C_TO_STRING_NOSLASHESCAPE);
    size_t size = strlen(serialized);
    char *copy = malloc(size + 1);
    if (!copy) goto fail_root;
    memcpy(copy, serialized, size + 1);
    if (size_out) *size_out = size;
    json_object_put(root);
    return copy;
fail:
    if (elements) json_object_put(elements);
    if (relationships) json_object_put(relationships);
    if (views) json_object_put(views);
fail_root:
    if (root) json_object_put(root);
    return NULL;
}

int sc_model_from_normalized_json(const char *data, size_t size, sc_model *model,
                                  char *error, size_t error_size) {
    json_object *root = parse_json_root(data, size, error, error_size);
    if (!root) return -1;
    int result = -1;
    char schema[64], kind_text[32];
    if (json_text(root, "schema", schema, sizeof(schema), 1, error, error_size)
        || strcmp(schema, "synapse.chart.model/v1") != 0) {
        if (!error[0]) set_error(error, error_size, "unsupported model schema");
        goto done;
    }
    if (json_text(root, "kind", kind_text, sizeof(kind_text), 1, error, error_size)
        || strcmp(kind_text, "c4") != 0
        || json_text(root, "name", model->name, sizeof(model->name), 1, error, error_size)
        || json_text(root, "description", model->description, sizeof(model->description), 0, error, error_size)
        || json_text(root, "sourceSha256", model->source_sha256, sizeof(model->source_sha256), 0, error, error_size)) goto done;

    json_object *elements = NULL;
    if (!json_object_object_get_ex(root, "elements", &elements)
        || !json_object_is_type(elements, json_type_array)) {
        set_error(error, error_size, "normalized model has no elements array");
        goto done;
    }
    if (json_object_array_length(elements) > SC_MAX_ELEMENTS) {
        set_error(error, error_size, "normalized element count exceeds limit");
        goto done;
    }
    for (size_t i = 0; i < json_object_array_length(elements); i++) {
        json_object *item = json_object_array_get_idx(elements, i);
        sc_element element = {0};
        char element_kind[48];
        if (!item || !json_object_is_type(item, json_type_object)
            || json_text(item, "id", element.id, sizeof(element.id), 1, error, error_size)
            || json_text(item, "kind", element_kind, sizeof(element_kind), 1, error, error_size)
            || parse_element_kind(element_kind, &element.kind) != 0
            || json_text(item, "name", element.name, sizeof(element.name), 1, error, error_size)
            || json_text(item, "description", element.description, sizeof(element.description), 0, error, error_size)
            || json_text(item, "technology", element.technology, sizeof(element.technology), 0, error, error_size)
            || json_text(item, "tags", element.tags, sizeof(element.tags), 0, error, error_size)
            || json_text(item, "parentId", element.parent_id, sizeof(element.parent_id), 0, error, error_size)
            || json_text(item, "referencedId", element.referenced_id, sizeof(element.referenced_id), 0, error, error_size)) {
            if (!error[0]) set_error(error, error_size, "invalid normalized element");
            goto done;
        }
        if (add_element(model, &element, error, error_size) != 0) goto done;
    }
    json_object *relationships = NULL;
    if (!json_object_object_get_ex(root, "relationships", &relationships)
        || !json_object_is_type(relationships, json_type_array)) {
        set_error(error, error_size, "normalized model has no relationships array");
        goto done;
    }
    if (json_object_array_length(relationships) > SC_MAX_RELATIONSHIPS) {
        set_error(error, error_size, "normalized relationship count exceeds limit");
        goto done;
    }
    for (size_t i = 0; i < json_object_array_length(relationships); i++) {
        json_object *item = json_object_array_get_idx(relationships, i);
        sc_relationship relationship = {0};
        if (!item || !json_object_is_type(item, json_type_object)
            || json_text(item, "id", relationship.id, sizeof(relationship.id), 1, error, error_size)
            || json_text(item, "sourceId", relationship.source_id, sizeof(relationship.source_id), 1, error, error_size)
            || json_text(item, "destinationId", relationship.destination_id, sizeof(relationship.destination_id), 1, error, error_size)
            || json_text(item, "description", relationship.description, sizeof(relationship.description), 0, error, error_size)
            || json_text(item, "technology", relationship.technology, sizeof(relationship.technology), 0, error, error_size)
            || json_text(item, "tags", relationship.tags, sizeof(relationship.tags), 0, error, error_size)
            || json_integer(item, "order", 0, &relationship.order, error, error_size)
            || add_relationship(model, &relationship, error, error_size) != 0) goto done;
    }
    json_object *views = NULL;
    if (!json_object_object_get_ex(root, "views", &views) || !json_object_is_type(views, json_type_array)) {
        set_error(error, error_size, "normalized model has no views array");
        goto done;
    }
    if (json_object_array_length(views) > SC_MAX_VIEWS) {
        set_error(error, error_size, "normalized view count exceeds limit");
        goto done;
    }
    for (size_t i = 0; i < json_object_array_length(views); i++) {
        json_object *item = json_object_array_get_idx(views, i);
        sc_view view = {0};
        char view_kind[48];
        if (!item || !json_object_is_type(item, json_type_object)
            || json_text(item, "key", view.key, sizeof(view.key), 1, error, error_size)
            || json_text(item, "kind", view_kind, sizeof(view_kind), 1, error, error_size)
            || parse_view_kind(view_kind, &view.kind) != 0
            || json_text(item, "title", view.title, sizeof(view.title), 1, error, error_size)
            || json_text(item, "description", view.description, sizeof(view.description), 0, error, error_size)
            || json_text(item, "scopeId", view.scope_id, sizeof(view.scope_id), 0, error, error_size)
            || json_text(item, "environment", view.environment, sizeof(view.environment), 0, error, error_size)) {
            if (!error[0]) set_error(error, error_size, "invalid normalized view");
            goto done;
        }
        json_object *refs = NULL;
        if (!json_object_object_get_ex(item, "elements", &refs) || !json_object_is_type(refs, json_type_array)) {
            set_error(error, error_size, "normalized view elements missing");
            goto view_fail;
        }
        view.element_count = json_object_array_length(refs);
        if (view.element_count > SC_MAX_VIEW_REFS) goto view_fail;
        view.elements = calloc(view.element_count ? view.element_count : 1, sizeof(*view.elements));
        if (!view.elements) goto view_fail;
        for (size_t j = 0; j < view.element_count; j++) {
            json_object *ref = json_object_array_get_idx(refs, j);
            if (!ref || json_text(ref, "id", view.elements[j].id, sizeof(view.elements[j].id), 1, error, error_size)
                || json_integer(ref, "x", 0, &view.elements[j].x, error, error_size)
                || json_integer(ref, "y", 0, &view.elements[j].y, error, error_size)
                || json_integer(ref, "width", 0, &view.elements[j].width, error, error_size)
                || json_integer(ref, "height", 0, &view.elements[j].height, error, error_size)) goto view_fail;
        }
        if (!json_object_object_get_ex(item, "relationships", &refs) || !json_object_is_type(refs, json_type_array)) {
            set_error(error, error_size, "normalized view relationships missing");
            goto view_fail;
        }
        view.relationship_count = json_object_array_length(refs);
        if (view.relationship_count > SC_MAX_VIEW_REFS) goto view_fail;
        view.relationships = calloc(view.relationship_count ? view.relationship_count : 1,
                                    sizeof(*view.relationships));
        if (!view.relationships) goto view_fail;
        for (size_t j = 0; j < view.relationship_count; j++) {
            json_object *ref = json_object_array_get_idx(refs, j);
            if (!ref || json_text(ref, "id", view.relationships[j].id,
                                  sizeof(view.relationships[j].id), 1, error, error_size)
                || json_integer(ref, "order", (int)j + 1, &view.relationships[j].order,
                                error, error_size)) goto view_fail;
        }
        if (add_view(model, &view, error, error_size) != 0) goto view_fail;
        continue;
view_fail:
        free(view.elements);
        free(view.relationships);
        if (!error[0]) set_error(error, error_size, "invalid normalized view");
        goto done;
    }
    if (resolve_instances_and_validate(model, error, error_size) != 0) goto done;
    result = 0;
done:
    json_object_put(root);
    return result;
}

int sc_sha256_hex(const void *data, size_t size, char out[65]) {
    EVP_MD_CTX *context = EVP_MD_CTX_new();
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digest_size = 0;
    if (!context) return -1;
    int ok = EVP_DigestInit_ex(context, EVP_sha256(), NULL) == 1
             && EVP_DigestUpdate(context, data, size) == 1
             && EVP_DigestFinal_ex(context, digest, &digest_size) == 1;
    EVP_MD_CTX_free(context);
    if (!ok || digest_size != 32) return -1;
    for (unsigned int i = 0; i < digest_size; i++) (void)snprintf(out + i * 2, 3, "%02x", digest[i]);
    out[64] = '\0';
    return 0;
}

static int read_archive_entry_exact(struct archive *archive, char *buffer, size_t size) {
    size_t used = 0;
    while (used < size) {
        la_ssize_t count = archive_read_data(archive, buffer + used, size - used);
        if (count <= 0) return -1;
        used += (size_t)count;
    }
    char extra;
    return archive_read_data(archive, &extra, 1) == 0 ? 0 : -1;
}

static int read_bundle(const char *path, char **model_data, size_t *model_size,
                       char *error, size_t error_size) {
    struct archive *archive = archive_read_new();
    if (!archive) return -1;
    archive_read_support_format_zip(archive);
    if (archive_read_open_filename(archive, path, 10240) != ARCHIVE_OK) {
        set_error(error, error_size, "cannot open synchart bundle: %s", archive_error_string(archive));
        archive_read_free(archive);
        return -1;
    }
    int seen_manifest = 0, seen_model = 0;
    char expected_model_hash[65] = {0};
    struct archive_entry *entry = NULL;
    while (archive_read_next_header(archive, &entry) == ARCHIVE_OK) {
        const char *name = archive_entry_pathname(entry);
        la_int64_t declared = archive_entry_size(entry);
        if (!name || declared < 0 || (uint64_t)declared > SC_INPUT_LIMIT
            || archive_entry_filetype(entry) != AE_IFREG) {
            set_error(error, error_size, "invalid synchart entry");
            goto fail;
        }
        if (strcmp(name, "manifest.json") == 0) {
            if (seen_manifest++) { set_error(error, error_size, "duplicate manifest"); goto fail; }
            char *manifest = malloc((size_t)declared + 1);
            if (!manifest) goto fail;
            if (read_archive_entry_exact(archive, manifest, (size_t)declared) != 0) {
                free(manifest); set_error(error, error_size, "truncated or oversized manifest"); goto fail;
            }
            manifest[declared] = '\0';
            json_object *root = parse_json_root(manifest, (size_t)declared, error, error_size);
            free(manifest);
            if (!root) goto fail;
            char schema[64], kind[32];
            int invalid = json_text(root, "schema", schema, sizeof(schema), 1, error, error_size)
                          || json_text(root, "kind", kind, sizeof(kind), 1, error, error_size)
                          || json_text(root, "modelSha256", expected_model_hash,
                                       sizeof(expected_model_hash), 1, error, error_size)
                          || strlen(expected_model_hash) != 64
                          || strcmp(schema, "synapse.chart.bundle/v1") != 0 || strcmp(kind, "c4") != 0;
            json_object_put(root);
            if (invalid) { if (!error[0]) set_error(error, error_size, "unsupported synchart manifest"); goto fail; }
        } else if (strcmp(name, "model.json") == 0) {
            if (seen_model++) { set_error(error, error_size, "duplicate model"); goto fail; }
            *model_data = malloc((size_t)declared + 1);
            if (!*model_data) goto fail;
            if (read_archive_entry_exact(archive, *model_data, (size_t)declared) != 0) {
                set_error(error, error_size, "truncated or oversized model"); goto fail;
            }
            (*model_data)[declared] = '\0';
            *model_size = (size_t)declared;
        } else {
            set_error(error, error_size, "unexpected synchart entry: %s", name);
            goto fail;
        }
    }
    if (!seen_manifest || !seen_model) {
        set_error(error, error_size, "incomplete synchart bundle");
        goto fail;
    }
    {
        char actual_model_hash[65];
        if (sc_sha256_hex(*model_data, *model_size, actual_model_hash) != 0
            || strcmp(actual_model_hash, expected_model_hash) != 0) {
            set_error(error, error_size, "synchart model hash mismatch");
            goto fail;
        }
    }
    archive_read_free(archive);
    return 0;
fail:
    free(*model_data);
    *model_data = NULL;
    *model_size = 0;
    archive_read_free(archive);
    return -1;
}

int sc_model_load(const char *path, sc_model *model, char *error, size_t error_size) {
    struct stat status;
    if (lstat(path, &status) != 0 || !S_ISREG(status.st_mode)) {
        set_error(error, error_size, "input must be a regular non-symlink file");
        return -1;
    }
    if (status.st_size < 2 || (uint64_t)status.st_size > SC_OUTPUT_LIMIT) {
        set_error(error, error_size, "input size is outside the supported bound");
        return -1;
    }
    FILE *file = fopen(path, "rb");
    if (!file) { set_error(error, error_size, "cannot open input"); return -1; }
    unsigned char magic[4] = {0};
    size_t magic_size = fread(magic, 1, sizeof(magic), file);
    fclose(file);
    char *data = NULL;
    size_t size = 0;
    int result;
    if (magic_size == 4 && magic[0] == 'P' && magic[1] == 'K' && magic[2] == 3 && magic[3] == 4) {
        if (read_bundle(path, &data, &size, error, error_size) != 0) return -1;
        result = sc_model_from_normalized_json(data, size, model, error, error_size);
        free(data);
        return result;
    }
    if ((uint64_t)status.st_size > SC_INPUT_LIMIT) {
        set_error(error, error_size, "source input exceeds 16 MiB");
        return -1;
    }
    data = synapse_read_file(path, SC_INPUT_LIMIT, &size);
    if (!data || size != (size_t)status.st_size) {
        free(data);
        set_error(error, error_size, "cannot read complete input");
        return -1;
    }
    if (sc_sha256_hex(data, size, model->source_sha256) != 0) {
        free(data);
        set_error(error, error_size, "cannot hash input");
        return -1;
    }
    const char *extension = strrchr(path, '.');
    if (extension && strcmp(extension, ".dsl") == 0) {
        result = sc_model_from_structurizr_dsl(data, size, model, error, error_size);
        free(data);
        return result;
    }
    json_object *probe = parse_json_root(data, size, error, error_size);
    if (!probe) { free(data); return -1; }
    json_object *schema = NULL;
    int normalized = json_object_object_get_ex(probe, "schema", &schema)
                     && json_object_is_type(schema, json_type_string)
                     && strcmp(json_object_get_string(schema), "synapse.chart.model/v1") == 0;
    json_object_put(probe);
    error[0] = '\0';
    result = normalized ? sc_model_from_normalized_json(data, size, model, error, error_size)
                        : sc_model_from_structurizr_json(data, size, model, error, error_size);
    free(data);
    return result;
}

static int parent_directory(const char *path, char *directory, size_t size) {
    const char *slash = strrchr(path, '/');
    if (!slash) {
        if (size < 2) return -1;
        strcpy(directory, ".");
        return 0;
    }
    size_t length = slash == path ? 1U : (size_t)(slash - path);
    if (length >= size) return -1;
    memcpy(directory, path, length);
    directory[length] = '\0';
    return 0;
}

int sc_publish_file(const char *path, const void *data, size_t size, unsigned mode,
                    char *error, size_t error_size) {
    if (!path || !*path || size > SC_OUTPUT_LIMIT) {
        set_error(error, error_size, "invalid output path or size");
        return -1;
    }
    struct stat existing;
    if (lstat(path, &existing) == 0 || errno != ENOENT) {
        set_error(error, error_size, "output already exists or cannot be inspected");
        return -1;
    }
    char directory[SYNAPSE_PATH_MAX];
    if (parent_directory(path, directory, sizeof(directory)) != 0
        || synapse_mkdir_p(directory, 0755) != 0) {
        set_error(error, error_size, "cannot create output directory");
        return -1;
    }
    char temporary[SYNAPSE_PATH_MAX];
    int written = snprintf(temporary, sizeof(temporary), "%s/.synapse-chart-%ld-XXXXXX",
                           directory, (long)getpid());
    if (written < 0 || (size_t)written >= sizeof(temporary)) {
        set_error(error, error_size, "output path is too long");
        return -1;
    }
    int descriptor = mkstemp(temporary);
    if (descriptor < 0) { set_error(error, error_size, "cannot create output temporary"); return -1; }
    int result = -1;
    if (fchmod(descriptor, (mode_t)mode) != 0) goto done;
    const unsigned char *cursor = data;
    size_t remaining = size;
    while (remaining) {
        ssize_t count = write(descriptor, cursor, remaining);
        if (count < 0) { if (errno == EINTR) continue; goto done; }
        cursor += (size_t)count;
        remaining -= (size_t)count;
    }
    if (fsync(descriptor) != 0 || close(descriptor) != 0) { descriptor = -1; goto done; }
    descriptor = -1;
    if (link(temporary, path) != 0) goto done;
    if (unlink(temporary) != 0) { unlink(path); goto done; }
    int dirfd = open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirfd >= 0) { (void)fsync(dirfd); close(dirfd); }
    result = 0;
done:
    if (descriptor >= 0) close(descriptor);
    if (result != 0) {
        int saved = errno;
        unlink(temporary);
        set_error(error, error_size, "cannot atomically publish output: %s", strerror(saved));
    }
    return result;
}

static int archive_entry_write(struct archive *archive, const char *name, const char *data,
                               size_t size, time_t timestamp) {
    struct archive_entry *entry = archive_entry_new();
    if (!entry) return -1;
    archive_entry_set_pathname(entry, name);
    archive_entry_set_filetype(entry, AE_IFREG);
    archive_entry_set_perm(entry, 0644);
    archive_entry_set_uid(entry, 0);
    archive_entry_set_gid(entry, 0);
    archive_entry_set_uname(entry, "");
    archive_entry_set_gname(entry, "");
    archive_entry_set_mtime(entry, timestamp, 0);
    archive_entry_set_size(entry, (la_int64_t)size);
    int ok = archive_write_header(archive, entry) == ARCHIVE_OK
             && archive_write_data(archive, data, size) == (la_ssize_t)size;
    archive_entry_free(entry);
    return ok ? 0 : -1;
}

int sc_bundle_write(const char *path, const sc_model *model, const char *model_json,
                    size_t model_size, char *error, size_t error_size) {
    char model_hash[65];
    if (sc_sha256_hex(model_json, model_size, model_hash) != 0) {
        set_error(error, error_size, "cannot hash normalized model");
        return -1;
    }
    json_object *manifest = json_object_new_object();
    json_object_object_add(manifest, "schema", new_string("synapse.chart.bundle/v1"));
    json_object_object_add(manifest, "kind", new_string("c4"));
    json_object_object_add(manifest, "renderer", new_string("synapse-chart"));
    json_object_object_add(manifest, "rendererVersion", new_string(SC_VERSION));
    json_object_object_add(manifest, "modelSchema", new_string("synapse.chart.model/v1"));
    json_object_object_add(manifest, "sourceSha256", new_string(model->source_sha256));
    json_object_object_add(manifest, "modelSha256", new_string(model_hash));
    json_object_object_add(manifest, "views", json_object_new_int64((int64_t)model->view_count));
    const char *manifest_text = json_object_to_json_string_ext(manifest, JSON_C_TO_STRING_PLAIN);
    size_t manifest_size = strlen(manifest_text);
    size_t capacity = model_size + manifest_size + 65536U;
    if (capacity > SC_OUTPUT_LIMIT) { json_object_put(manifest); set_error(error, error_size, "bundle exceeds output limit"); return -1; }
    unsigned char *buffer = malloc(capacity);
    if (!buffer) { json_object_put(manifest); return -1; }
    size_t used = 0;
    struct archive *archive = archive_write_new();
    if (!archive || archive_write_set_format_zip(archive) != ARCHIVE_OK
        || archive_write_set_format_option(archive, "zip", "compression", "store") != ARCHIVE_OK
        || archive_write_open_memory(archive, buffer, capacity, &used) != ARCHIVE_OK) {
        set_error(error, error_size, "cannot initialize synchart bundle");
        if (archive) archive_write_free(archive);
        free(buffer);
        json_object_put(manifest);
        return -1;
    }
    time_t timestamp = 0;
    const char *epoch = getenv("SOURCE_DATE_EPOCH");
    if (epoch && *epoch) {
        char *end = NULL;
        long long parsed = strtoll(epoch, &end, 10);
        if (end && *end == '\0' && parsed >= 0) timestamp = (time_t)parsed;
    }
    int failed = archive_entry_write(archive, "manifest.json", manifest_text, manifest_size, timestamp)
                 || archive_entry_write(archive, "model.json", model_json, model_size, timestamp)
                 || archive_write_close(archive) != ARCHIVE_OK;
    archive_write_free(archive);
    json_object_put(manifest);
    if (failed) { free(buffer); set_error(error, error_size, "cannot create synchart entries"); return -1; }
    int result = sc_publish_file(path, buffer, used, 0644, error, error_size);
    free(buffer);
    return result;
}
