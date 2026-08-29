// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L

#include "chart_internal.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SC_LAYOUT_COORDINATE_LIMIT 10000000

static int has_tag(const char *tags, const char *wanted) {
    if (!tags || !wanted) return 0;
    size_t wanted_size = strlen(wanted);
    const char *cursor = tags;
    while (*cursor) {
        while (*cursor == ' ' || *cursor == ',') cursor++;
        const char *end = cursor;
        while (*end && *end != ',') end++;
        const char *trim = end;
        while (trim > cursor && trim[-1] == ' ') trim--;
        if ((size_t)(trim - cursor) == wanted_size
            && strncmp(cursor, wanted, wanted_size) == 0) return 1;
        cursor = *end ? end + 1 : end;
    }
    return 0;
}

static sc_scene_style c4_style(const sc_element *element) {
    if (has_tag(element->tags, "External")) return SC_SCENE_STYLE_EXTERNAL;
    switch (element->kind) {
    case SC_ELEMENT_PERSON: return SC_SCENE_STYLE_PERSON;
    case SC_ELEMENT_SOFTWARE_SYSTEM:
    case SC_ELEMENT_SOFTWARE_SYSTEM_INSTANCE: return SC_SCENE_STYLE_PRIMARY;
    case SC_ELEMENT_CONTAINER:
    case SC_ELEMENT_CONTAINER_INSTANCE: return SC_SCENE_STYLE_SECONDARY;
    case SC_ELEMENT_COMPONENT: return SC_SCENE_STYLE_TERTIARY;
    case SC_ELEMENT_DEPLOYMENT_NODE: return SC_SCENE_STYLE_GROUP;
    case SC_ELEMENT_INFRASTRUCTURE_NODE: return SC_SCENE_STYLE_INFRASTRUCTURE;
    }
    return SC_SCENE_STYLE_NEUTRAL;
}

void sc_scene_init(sc_scene *scene) {
    if (scene) memset(scene, 0, sizeof(*scene));
}

void sc_scene_free(sc_scene *scene) {
    if (!scene) return;
    free(scene->nodes);
    free(scene->edges);
    sc_scene_init(scene);
}

static int scene_node_index(const sc_scene *scene, const char *id) {
    if (!scene || !id) return -1;
    for (size_t i = 0; i < scene->node_count; i++)
        if (scene->nodes[i].id && strcmp(scene->nodes[i].id, id) == 0) return (int)i;
    return -1;
}

static int add_c4_node(sc_scene *scene, size_t capacity, const sc_element *element) {
    if (!element || !element->id[0] || scene_node_index(scene, element->id) >= 0) return 0;
    if (scene->node_count >= capacity) return -1;
    scene->nodes[scene->node_count++] = (sc_scene_node){
        .id = element->id,
        .name = element->name,
        .description = element->description,
        .subtitle = element->technology,
        .tags = element->tags,
        .kind = sc_element_kind_name(element->kind),
        .style = c4_style(element)
    };
    return 0;
}

int sc_scene_build_c4(const sc_model *model, const sc_view *view, sc_scene *scene,
                      char *error, size_t error_size) {
    if (!model || !view || !scene) {
        if (error && error_size) (void)snprintf(error, error_size, "C4 scene input is missing");
        return -1;
    }
    sc_scene_init(scene);
    size_t capacity = view->element_count;
    if (capacity == 0 && view->relationship_count <= SC_MAX_VIEW_REFS / 2U)
        capacity = view->relationship_count * 2U;
    if (capacity == 0 || capacity > SC_MAX_VIEW_REFS) capacity = SC_MAX_VIEW_REFS;
    scene->nodes = calloc(capacity, sizeof(*scene->nodes));
    if (!scene->nodes) return -1;
    scene->family = "c4";
    scene->key = view->key;
    scene->title = view->title;
    scene->kind = sc_view_kind_name(view->kind);
    scene->scope_id = view->scope_id;

    for (size_t i = 0; i < view->element_count; i++) {
        const sc_element *element = sc_find_element(model, view->elements[i].id);
        if (add_c4_node(scene, capacity, element) != 0) goto bound_error;
    }
    if (scene->node_count == 0) {
        for (size_t i = 0; i < view->relationship_count; i++) {
            const sc_relationship *relationship =
                sc_find_relationship(model, view->relationships[i].id);
            if (!relationship) continue;
            if (add_c4_node(scene, capacity,
                            sc_find_element(model, relationship->source_id)) != 0
                || add_c4_node(scene, capacity,
                               sc_find_element(model, relationship->destination_id)) != 0)
                goto bound_error;
        }
    }
    if (scene->node_count == 0) {
        if (error && error_size)
            (void)snprintf(error, error_size, "view has no renderable elements");
        sc_scene_free(scene);
        return -1;
    }

    size_t edge_capacity = view->relationship_count ? view->relationship_count : 1U;
    scene->edges = calloc(edge_capacity, sizeof(*scene->edges));
    if (!scene->edges) {
        sc_scene_free(scene);
        return -1;
    }
    for (size_t i = 0; i < view->relationship_count; i++) {
        const sc_relationship *relationship =
            sc_find_relationship(model, view->relationships[i].id);
        if (!relationship) continue;
        int source = scene_node_index(scene, relationship->source_id);
        int destination = scene_node_index(scene, relationship->destination_id);
        if (source < 0 || destination < 0) continue;
        scene->edges[scene->edge_count++] = (sc_scene_edge){
            .id = relationship->id,
            .source_id = relationship->source_id,
            .destination_id = relationship->destination_id,
            .label = relationship->description,
            .tags = relationship->tags,
            .source_index = (size_t)source,
            .destination_index = (size_t)destination,
            .order = view->relationships[i].order
                     ? view->relationships[i].order : relationship->order
        };
    }
    return 0;

bound_error:
    if (error && error_size)
        (void)snprintf(error, error_size, "view exceeds scene node bound");
    sc_scene_free(scene);
    return -1;
}

int sc_scene_layout_grid(sc_scene *scene, const sc_grid_layout *layout,
                         size_t *columns_out, size_t *rows_out,
                         char *error, size_t error_size) {
    if (!scene || !layout || scene->node_count == 0 || layout->node_width <= 0
        || layout->node_height <= 0 || layout->gap_x < 0 || layout->gap_y < 0
        || layout->origin_x < 0 || layout->origin_y < 0
        || layout->maximum_columns == 0) {
        if (error && error_size) (void)snprintf(error, error_size, "grid layout is invalid");
        return -1;
    }
    size_t columns = 1;
    while (columns <= SIZE_MAX / columns && columns * columns < scene->node_count
           && columns < layout->maximum_columns) columns++;
    if (columns > layout->reduce_columns_above
        && scene->node_count < columns * (columns - 1U)) columns--;
    size_t rows = (scene->node_count + columns - 1U) / columns;
    for (size_t i = 0; i < scene->node_count; i++) {
        size_t column = i % columns;
        size_t row = i / columns;
        int64_t x = (int64_t)layout->origin_x
                    + (int64_t)column * (layout->node_width + layout->gap_x);
        int64_t y = (int64_t)layout->origin_y
                    + (int64_t)row * (layout->node_height + layout->gap_y);
        if (x > SC_LAYOUT_COORDINATE_LIMIT || y > SC_LAYOUT_COORDINATE_LIMIT) {
            if (error && error_size)
                (void)snprintf(error, error_size, "grid layout coordinate exceeds bound");
            return -1;
        }
        scene->nodes[i].x = (int)x;
        scene->nodes[i].y = (int)y;
        scene->nodes[i].width = layout->node_width;
        scene->nodes[i].height = layout->node_height;
    }
    if (columns_out) *columns_out = columns;
    if (rows_out) *rows_out = rows;
    return 0;
}
