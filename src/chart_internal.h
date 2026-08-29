// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef SYNAPSE_CHART_INTERNAL_H
#define SYNAPSE_CHART_INTERNAL_H

#include <json-c/json.h>
#include <stddef.h>

#define SC_VERSION "0.1.0-alpha.1"
#define SC_INPUT_LIMIT (16U * 1024U * 1024U)
#define SC_OUTPUT_LIMIT (64U * 1024U * 1024U)
#define SC_MAX_ELEMENTS 4096U
#define SC_MAX_RELATIONSHIPS 16384U
#define SC_MAX_VIEWS 512U
#define SC_MAX_VIEW_REFS 8192U
#define SC_ID_LIMIT 96U
#define SC_NAME_LIMIT 256U
#define SC_DESCRIPTION_LIMIT 4096U
#define SC_TECHNOLOGY_LIMIT 512U
#define SC_TAGS_LIMIT 1024U
#define SC_KEY_LIMIT 160U
#define SC_TITLE_LIMIT 512U

typedef enum {
    SC_ELEMENT_PERSON,
    SC_ELEMENT_SOFTWARE_SYSTEM,
    SC_ELEMENT_CONTAINER,
    SC_ELEMENT_COMPONENT,
    SC_ELEMENT_DEPLOYMENT_NODE,
    SC_ELEMENT_INFRASTRUCTURE_NODE,
    SC_ELEMENT_CONTAINER_INSTANCE,
    SC_ELEMENT_SOFTWARE_SYSTEM_INSTANCE
} sc_element_kind;

typedef enum {
    SC_VIEW_SYSTEM_CONTEXT,
    SC_VIEW_CONTAINER,
    SC_VIEW_COMPONENT,
    SC_VIEW_DYNAMIC,
    SC_VIEW_DEPLOYMENT
} sc_view_kind;

typedef struct {
    char id[SC_ID_LIMIT + 1];
    char name[SC_NAME_LIMIT + 1];
    char description[SC_DESCRIPTION_LIMIT + 1];
    char technology[SC_TECHNOLOGY_LIMIT + 1];
    char tags[SC_TAGS_LIMIT + 1];
    char parent_id[SC_ID_LIMIT + 1];
    char referenced_id[SC_ID_LIMIT + 1];
    sc_element_kind kind;
} sc_element;

typedef struct {
    char id[SC_ID_LIMIT + 1];
    char source_id[SC_ID_LIMIT + 1];
    char destination_id[SC_ID_LIMIT + 1];
    char description[SC_DESCRIPTION_LIMIT + 1];
    char technology[SC_TECHNOLOGY_LIMIT + 1];
    char tags[SC_TAGS_LIMIT + 1];
    int order;
} sc_relationship;

typedef struct {
    char id[SC_ID_LIMIT + 1];
    int x;
    int y;
    int width;
    int height;
} sc_view_element;

typedef struct {
    char id[SC_ID_LIMIT + 1];
    int order;
} sc_view_relationship;

typedef struct {
    char key[SC_KEY_LIMIT + 1];
    char title[SC_TITLE_LIMIT + 1];
    char description[SC_DESCRIPTION_LIMIT + 1];
    char scope_id[SC_ID_LIMIT + 1];
    char environment[SC_NAME_LIMIT + 1];
    sc_view_kind kind;
    sc_view_element *elements;
    size_t element_count;
    sc_view_relationship *relationships;
    size_t relationship_count;
} sc_view;

typedef struct {
    char name[SC_NAME_LIMIT + 1];
    char description[SC_DESCRIPTION_LIMIT + 1];
    char source_sha256[65];
    sc_element *elements;
    size_t element_count;
    size_t element_capacity;
    sc_relationship *relationships;
    size_t relationship_count;
    size_t relationship_capacity;
    sc_view *views;
    size_t view_count;
    size_t view_capacity;
} sc_model;

typedef enum {
    SC_SCENE_STYLE_PERSON,
    SC_SCENE_STYLE_PRIMARY,
    SC_SCENE_STYLE_SECONDARY,
    SC_SCENE_STYLE_TERTIARY,
    SC_SCENE_STYLE_GROUP,
    SC_SCENE_STYLE_INFRASTRUCTURE,
    SC_SCENE_STYLE_EXTERNAL,
    SC_SCENE_STYLE_NOTE,
    SC_SCENE_STYLE_NEUTRAL
} sc_scene_style;

typedef struct {
    const char *id;
    const char *name;
    const char *description;
    const char *subtitle;
    const char *tags;
    const char *kind;
    sc_scene_style style;
    int x;
    int y;
    int width;
    int height;
} sc_scene_node;

typedef struct {
    const char *id;
    const char *source_id;
    const char *destination_id;
    const char *label;
    const char *tags;
    size_t source_index;
    size_t destination_index;
    int order;
} sc_scene_edge;

typedef struct {
    const char *family;
    const char *key;
    const char *title;
    const char *kind;
    const char *scope_id;
    sc_scene_node *nodes;
    size_t node_count;
    sc_scene_edge *edges;
    size_t edge_count;
} sc_scene;

typedef struct {
    char *id;
    char *title;
    char *tags;
    char source_sha256[65];
    size_t source_bytes;
    int parsed;
} sc_knowledge_node;

typedef struct {
    size_t source_index;
    size_t destination_index;
    size_t count;
    char label[48];
} sc_knowledge_edge;

typedef struct {
    char vault_sha256[65];
    char *scope;
    unsigned depth;
    sc_knowledge_node *nodes;
    size_t node_count;
    sc_knowledge_edge *edges;
    size_t edge_count;
    size_t unresolved_count;
} sc_knowledge_graph;

typedef struct {
    int node_width;
    int node_height;
    int gap_x;
    int gap_y;
    int origin_x;
    int origin_y;
    size_t maximum_columns;
    size_t reduce_columns_above;
} sc_grid_layout;

void sc_model_init(sc_model *model);
void sc_model_free(sc_model *model);
int sc_model_load(const char *path, sc_model *model, char *error, size_t error_size);
int sc_model_from_structurizr_json(const char *data, size_t size, sc_model *model,
                                  char *error, size_t error_size);
int sc_model_from_structurizr_dsl(const char *data, size_t size, sc_model *model,
                                  char *error, size_t error_size);
int sc_model_from_normalized_json(const char *data, size_t size, sc_model *model,
                                  char *error, size_t error_size);
char *sc_model_to_json(const sc_model *model, size_t *size_out);
const sc_element *sc_find_element(const sc_model *model, const char *id);
const sc_relationship *sc_find_relationship(const sc_model *model, const char *id);
const sc_view *sc_find_view(const sc_model *model, const char *key);
const char *sc_element_kind_name(sc_element_kind kind);
const char *sc_view_kind_name(sc_view_kind kind);

void sc_scene_init(sc_scene *scene);
void sc_scene_free(sc_scene *scene);
int sc_scene_build_c4(const sc_model *model, const sc_view *view, sc_scene *scene,
                      char *error, size_t error_size);
int sc_scene_layout_grid(sc_scene *scene, const sc_grid_layout *layout,
                         size_t *columns_out, size_t *rows_out,
                         char *error, size_t error_size);
int sc_scene_layout_force(sc_scene *scene, int node_width, int node_height,
                          char *error, size_t error_size);

void sc_knowledge_graph_init(sc_knowledge_graph *graph);
void sc_knowledge_graph_free(sc_knowledge_graph *graph);
int sc_knowledge_graph_try_load(const char *path, sc_knowledge_graph *graph,
                                char *error, size_t error_size);
int sc_scene_build_knowledge(const sc_knowledge_graph *graph, sc_scene *scene,
                             char *error, size_t error_size);

int sc_bundle_write(const char *path, const sc_model *model, const char *model_json,
                    size_t model_size, char *error, size_t error_size);
int sc_publish_file(const char *path, const void *data, size_t size, unsigned mode,
                    char *error, size_t error_size);
int sc_sha256_hex(const void *data, size_t size, char out[65]);

char *sc_render_svg(const sc_model *model, const sc_view *view, size_t *size_out,
                    char *error, size_t error_size);
char *sc_render_scene_svg(const sc_scene *scene, size_t *size_out,
                          char *error, size_t error_size);
char *sc_render_scene_interactive_html(const sc_scene *scene, size_t *size_out,
                                       char *error, size_t error_size);
char *sc_render_interactive_html(const sc_model *model, const char *initial_view,
                                 size_t *size_out, char *error, size_t error_size);
int sc_run_tui(const sc_model *model, const sc_view *initial_view,
               char *error, size_t error_size);
int sc_run_scene_tui(sc_scene *scene, char *error, size_t error_size);

#endif
