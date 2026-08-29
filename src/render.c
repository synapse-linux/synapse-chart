// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L

#include "chart_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NODE_WIDTH 280
#define NODE_HEIGHT 140
#define NODE_GAP_X 100
#define NODE_GAP_Y 90
#define CANVAS_MARGIN 80

static void xml_text(FILE *output, const char *text) {
    const unsigned char *cursor = (const unsigned char *)(text ? text : "");
    while (*cursor) {
        switch (*cursor) {
        case '&': fputs("&amp;", output); break;
        case '<': fputs("&lt;", output); break;
        case '>': fputs("&gt;", output); break;
        case '"': fputs("&quot;", output); break;
        case '\'': fputs("&apos;", output); break;
        default:
            if (*cursor >= 0x20 || *cursor == '\t' || *cursor == '\n') fputc(*cursor, output);
        }
        cursor++;
    }
}

static void colors_for(const sc_scene_node *node, const char **fill, const char **stroke,
                       const char **text) {
    *stroke = "#164e63";
    *text = "#ffffff";
    switch (node->style) {
    case SC_SCENE_STYLE_PERSON:
        *fill = "#ffffff"; *stroke = "#64748b"; *text = "#1e293b"; break;
    case SC_SCENE_STYLE_PRIMARY:
        *fill = "#1168bd"; *stroke = "#0b4f91"; break;
    case SC_SCENE_STYLE_SECONDARY:
        *fill = "#438dd5"; *stroke = "#25649e"; break;
    case SC_SCENE_STYLE_TERTIARY:
        *fill = "#85bbf0"; *stroke = "#438dd5"; *text = "#102a43"; break;
    case SC_SCENE_STYLE_GROUP:
        *fill = "#334155"; *stroke = "#64748b"; break;
    case SC_SCENE_STYLE_INFRASTRUCTURE:
    case SC_SCENE_STYLE_NEUTRAL:
        *fill = "#475569"; *stroke = "#94a3b8"; break;
    case SC_SCENE_STYLE_EXTERNAL:
        *fill = "#71717a"; *stroke = "#3f3f46"; break;
    case SC_SCENE_STYLE_NOTE:
        *fill = "#4f46e5"; *stroke = "#818cf8"; break;
    }
}

static void abbreviated(FILE *output, const char *text, size_t limit) {
    size_t length = strlen(text);
    if (length <= limit) {
        xml_text(output, text);
        return;
    }
    char buffer[256];
    if (limit > sizeof(buffer) - 4) limit = sizeof(buffer) - 4;
    memcpy(buffer, text, limit);
    buffer[limit] = '\0';
    while (limit > 0 && ((unsigned char)buffer[limit - 1] & 0xc0U) == 0x80U) buffer[--limit] = '\0';
    xml_text(output, buffer);
    fputs("…", output);
}

static size_t safe_cut(const char *text, size_t wanted) {
    size_t length = strlen(text);
    if (wanted >= length) return length;
    while (wanted > 0 && ((unsigned char)text[wanted] & 0xc0U) == 0x80U) wanted--;
    return wanted;
}

static void draw_node_name(FILE *output, const sc_scene_node *node, int center_x, int top,
                           const char *text_color) {
    size_t length = strlen(node->name);
    size_t cut = length;
    if (length > 26) {
        cut = safe_cut(node->name, 26);
        size_t space = cut;
        while (space > 11 && node->name[space] != ' ') space--;
        if (space > 11) cut = space;
    }
    char first[64];
    if (cut >= sizeof(first)) cut = sizeof(first) - 1;
    memcpy(first, node->name, cut); first[cut] = '\0';
    const char *second = node->name + cut;
    while (*second == ' ') second++;
    int two_lines = *second != '\0';
    fprintf(output, "<text x=\"%d\" y=\"%d\" text-anchor=\"middle\" fill=\"%s\" font-size=\"18\" font-weight=\"700\">",
            center_x, top + (two_lines ? 36 : 50), text_color);
    abbreviated(output, first, 26); fputs("</text>", output);
    if (two_lines) {
        fprintf(output, "<text x=\"%d\" y=\"%d\" text-anchor=\"middle\" fill=\"%s\" font-size=\"18\" font-weight=\"700\">",
                center_x, top + 61, text_color);
        abbreviated(output, second, 26); fputs("</text>", output);
    }
}

static void draw_node(FILE *output, const sc_scene_node *node) {
    const char *fill = "#475569", *stroke = "#64748b", *text = "#ffffff";
    colors_for(node, &fill, &stroke, &text);
    fprintf(output, "<g class=\"node\" id=\"element-");
    xml_text(output, node->id);
    fprintf(output, "\" data-element-id=\"");
    xml_text(output, node->id);
    fprintf(output, "\"><rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"%d\" rx=\"12\" fill=\"%s\" stroke=\"%s\" stroke-width=\"3\"/>",
            node->x, node->y, node->width, node->height, fill, stroke);
    draw_node_name(output, node, node->x + node->width / 2, node->y, text);
    fprintf(output, "<text x=\"%d\" y=\"%d\" text-anchor=\"middle\" fill=\"%s\" font-size=\"14\" opacity=\"0.92\">[",
            node->x + node->width / 2, node->y + 91, text);
    xml_text(output, node->kind);
    fputs("]</text>", output);
    if (node->subtitle[0]) {
        fprintf(output, "<text x=\"%d\" y=\"%d\" text-anchor=\"middle\" fill=\"%s\" font-size=\"13\" opacity=\"0.82\">",
                node->x + node->width / 2, node->y + 118, text);
        abbreviated(output, node->subtitle, 42);
        fputs("</text>", output);
    }
    fputs("</g>", output);
}

static void draw_relationship(FILE *output, const sc_scene_edge *edge,
                              const sc_scene *scene) {
    if (edge->source_index >= scene->node_count || edge->destination_index >= scene->node_count
        || edge->source_index == edge->destination_index) return;
    const sc_scene_node *source = &scene->nodes[edge->source_index];
    const sc_scene_node *destination = &scene->nodes[edge->destination_index];
    int source_center_x = source->x + source->width / 2;
    int source_center_y = source->y + source->height / 2;
    int destination_center_x = destination->x + destination->width / 2;
    int destination_center_y = destination->y + destination->height / 2;
    double delta_x = (double)destination_center_x - source_center_x;
    double delta_y = (double)destination_center_y - source_center_y;
    double abs_x = delta_x < 0 ? -delta_x : delta_x;
    double abs_y = delta_y < 0 ? -delta_y : delta_y;
    double source_scale_x = abs_x > 0 ? (source->width / 2.0) / abs_x : 1e9;
    double source_scale_y = abs_y > 0 ? (source->height / 2.0) / abs_y : 1e9;
    double scale = source_scale_x < source_scale_y ? source_scale_x : source_scale_y;
    int sx = source_center_x + (int)(delta_x * scale);
    int sy = source_center_y + (int)(delta_y * scale);
    int dx = destination_center_x - (int)(delta_x * scale);
    int dy = destination_center_y - (int)(delta_y * scale);
    fprintf(output, "<g class=\"relationship\" data-source=\"");
    xml_text(output, edge->source_id);
    fputs("\" data-destination=\"", output);
    xml_text(output, edge->destination_id);
    fprintf(output, "\"><line x1=\"%d\" y1=\"%d\" x2=\"%d\" y2=\"%d\" stroke=\"#64748b\" stroke-width=\"3\" marker-end=\"url(#arrow)\"/>", sx, sy, dx, dy);
    if (edge->label[0]) {
        fprintf(output, "<text x=\"%d\" y=\"%d\" text-anchor=\"middle\" fill=\"#cbd5e1\" font-size=\"13\" paint-order=\"stroke\" stroke=\"#0f172a\" stroke-width=\"5\">",
                (sx + dx) / 2, (sy + dy) / 2 - 9);
        abbreviated(output, edge->label, 54);
        fputs("</text>", output);
    }
    fputs("</g>", output);
}

char *sc_render_scene_svg(const sc_scene *scene, size_t *size_out,
                          char *error, size_t error_size) {
    if (!scene || scene->node_count == 0) {
        (void)snprintf(error, error_size, "scene has no renderable nodes");
        return NULL;
    }
    int width = 0, height = 0;
    for (size_t i = 0; i < scene->node_count; i++) {
        int right = scene->nodes[i].x + scene->nodes[i].width + CANVAS_MARGIN;
        int bottom = scene->nodes[i].y + scene->nodes[i].height + CANVAS_MARGIN;
        if (right > width) width = right;
        if (bottom > height) height = bottom;
    }
    char *data = NULL;
    size_t size = 0;
    FILE *output = open_memstream(&data, &size);
    if (!output) return NULL;
    fprintf(output, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<svg xmlns=\"http://www.w3.org/2000/svg\" role=\"img\" viewBox=\"0 0 %d %d\" width=\"%d\" height=\"%d\">", width, height, width, height);
    fputs("<defs><marker id=\"arrow\" markerWidth=\"10\" markerHeight=\"10\" refX=\"9\" refY=\"3\" orient=\"auto\"><path d=\"M0,0 L0,6 L9,3 z\" fill=\"#64748b\"/></marker></defs>", output);
    fprintf(output, "<rect width=\"%d\" height=\"%d\" fill=\"#0f172a\"/><text x=\"%d\" y=\"48\" fill=\"#f8fafc\" font-family=\"Noto Sans, sans-serif\" font-size=\"28\" font-weight=\"700\">", width, height, CANVAS_MARGIN);
    xml_text(output, scene->title);
    fputs("</text><g font-family=\"Noto Sans, sans-serif\">", output);
    for (size_t i = 0; i < scene->edge_count; i++)
        draw_relationship(output, &scene->edges[i], scene);
    for (size_t i = 0; i < scene->node_count; i++) draw_node(output, &scene->nodes[i]);
    fputs("</g></svg>\n", output);
    if (fclose(output) != 0 || size > SC_OUTPUT_LIMIT) {
        free(data);
        data = NULL;
        (void)snprintf(error, error_size, "SVG output exceeds limit");
    }
    if (data && size_out) *size_out = size;
    return data;
}

char *sc_render_svg(const sc_model *model, const sc_view *view, size_t *size_out,
                    char *error, size_t error_size) {
    sc_scene scene;
    sc_scene_init(&scene);
    if (sc_scene_build_c4(model, view, &scene, error, error_size) != 0) return NULL;
    const sc_grid_layout layout = {
        .node_width = NODE_WIDTH, .node_height = NODE_HEIGHT,
        .gap_x = NODE_GAP_X, .gap_y = NODE_GAP_Y,
        .origin_x = CANVAS_MARGIN, .origin_y = CANVAS_MARGIN + 80,
        .maximum_columns = 8, .reduce_columns_above = 4
    };
    char *data = NULL;
    if (sc_scene_layout_grid(&scene, &layout, NULL, NULL, error, error_size) == 0)
        data = sc_render_scene_svg(&scene, size_out, error, error_size);
    sc_scene_free(&scene);
    return data;
}

static char *json_for_script(const sc_model *model) {
    size_t raw_size = 0;
    char *raw = sc_model_to_json(model, &raw_size);
    if (!raw) return NULL;
    size_t capacity = raw_size * 6U + 1U;
    if (capacity > SC_OUTPUT_LIMIT) { free(raw); return NULL; }
    char *safe = malloc(capacity);
    if (!safe) { free(raw); return NULL; }
    size_t used = 0;
    for (size_t i = 0; i < raw_size; i++) {
        unsigned char ch = (unsigned char)raw[i];
        const char *escape = NULL;
        if (ch == '<') escape = "\\u003c";
        else if (ch == '>') escape = "\\u003e";
        else if (ch == '&') escape = "\\u0026";
        if (escape) {
            memcpy(safe + used, escape, 6);
            used += 6;
        } else safe[used++] = (char)ch;
    }
    safe[used] = '\0';
    free(raw);
    return safe;
}

static void script_json_string(FILE *output, const char *text) {
    json_object *value = json_object_new_string(text ? text : "");
    const char *serialized = json_object_to_json_string_ext(value, JSON_C_TO_STRING_PLAIN);
    for (const unsigned char *cursor = (const unsigned char *)serialized; *cursor; cursor++) {
        if (*cursor == '<') fputs("\\u003c", output);
        else if (*cursor == '>') fputs("\\u003e", output);
        else if (*cursor == '&') fputs("\\u0026", output);
        else fputc(*cursor, output);
    }
    json_object_put(value);
}

char *sc_render_interactive_html(const sc_model *model, const char *initial_view,
                                 size_t *size_out, char *error, size_t error_size) {
    char *safe_json = json_for_script(model);
    if (!safe_json) { (void)snprintf(error, error_size, "cannot serialize interactive model"); return NULL; }
    char *data = NULL;
    size_t size = 0;
    FILE *output = open_memstream(&data, &size);
    if (!output) { free(safe_json); return NULL; }
    fputs("<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">", output);
    fputs("<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; img-src data:; font-src data:; connect-src 'none'; object-src 'none'; base-uri 'none'; form-action 'none'\">", output);
    fputs("<title>Synapse Chart</title><style>:root{color-scheme:dark;font-family:'Noto Sans',system-ui,sans-serif}*{box-sizing:border-box}body{margin:0;background:#0b1120;color:#e2e8f0;height:100vh;overflow:hidden}header{height:58px;display:flex;align-items:center;gap:10px;padding:9px 14px;background:#111827;border-bottom:1px solid #334155}select,input,button{background:#172033;color:#e2e8f0;border:1px solid #475569;border-radius:8px;padding:8px 10px}input{min-width:220px}button{cursor:pointer}main{height:calc(100vh - 58px);display:grid;grid-template-columns:minmax(0,1fr) 310px}#stage{position:relative;overflow:hidden;background:#0f172a}svg{width:100%;height:100%;touch-action:none}.node{cursor:pointer;transition:opacity .15s}.node.dim,.relationship.dim{opacity:.12}.node.match rect{stroke:#facc15;stroke-width:6}.relationship{transition:opacity .15s}.relationship.active line{stroke:#f8fafc;stroke-width:5}aside{padding:18px;border-left:1px solid #334155;background:#111827;overflow:auto}aside h2{font-size:18px;margin:0 0 12px}aside dt{color:#94a3b8;margin-top:12px;font-size:12px;text-transform:uppercase}aside dd{margin:4px 0;white-space:pre-wrap;overflow-wrap:anywhere}.spacer{flex:1}#status{font-size:12px;color:#94a3b8}@media(max-width:760px){main{grid-template-columns:1fr}aside{position:absolute;right:0;top:58px;bottom:0;width:min(88vw,310px);background:#111827ee}header{overflow-x:auto}}</style></head><body>", output);
    fputs("<header><strong>Synapse Chart</strong><select id=\"view\" aria-label=\"View\"></select><input id=\"search\" type=\"search\" placeholder=\"Search\" aria-label=\"Search\"><button id=\"fit\">Fit</button><button id=\"previous\">◀</button><button id=\"next\">▶</button><span class=\"spacer\"></span><span id=\"status\"></span></header><main><section id=\"stage\" aria-label=\"Interactive chart\"><svg id=\"canvas\" role=\"img\"></svg></section><aside><h2 id=\"detailTitle\">Select an element</h2><dl><dt id=\"kindLabel\">Kind</dt><dd id=\"detailKind\">—</dd><dt id=\"descriptionLabel\">Description</dt><dd id=\"detailDescription\">—</dd><dt id=\"technologyLabel\">Technology</dt><dd id=\"detailTechnology\">—</dd><dt id=\"tagsLabel\">Tags</dt><dd id=\"detailTags\">—</dd></dl></aside></main>", output);
    fputs("<script>'use strict';const DATA=", output);
    fputs(safe_json, output);
    fputs(";const INITIAL=", output);
    script_json_string(output, initial_view ? initial_view : "");
    fputs(";const I18N={\"en-US\":{view:'View',search:'Search',fit:'Fit',select:'Select an element',kind:'Kind',description:'Description',technology:'Technology',tags:'Tags',elements:'elements'},\"it-IT\":{view:'Vista',search:'Cerca',fit:'Adatta',select:'Seleziona un elemento',kind:'Tipo',description:'Descrizione',technology:'Tecnologia',tags:'Tag',elements:'elementi'}};const locale=(navigator.language||'en-US').toLowerCase().startsWith('it')?'it-IT':'en-US',T=I18N[locale];document.documentElement.lang=locale;const $=id=>document.getElementById(id),svg=$('canvas'),NS='http://www.w3.org/2000/svg',elements=new Map(DATA.elements.map(x=>[x.id,x])),relationships=new Map(DATA.relationships.map(x=>[x.id,x]));$('view').ariaLabel=T.view;$('search').placeholder=T.search;$('search').ariaLabel=T.search;$('fit').textContent=T.fit;$('detailTitle').textContent=T.select;$('kindLabel').textContent=T.kind;$('descriptionLabel').textContent=T.description;$('technologyLabel').textContent=T.technology;$('tagsLabel').textContent=T.tags;for(const v of DATA.views){const o=document.createElement('option');o.value=v.key;o.textContent=v.title;$('view').append(o)}let current=DATA.views.find(v=>v.key===INITIAL)||DATA.views[0],step=0,viewBox={x:0,y:0,w:1200,h:800},drag=null;function S(name,attrs={},text=''){const e=document.createElementNS(NS,name);for(const[k,v]of Object.entries(attrs))e.setAttribute(k,String(v));if(text)e.textContent=text;return e}function palette(e){if((e.tags||'').split(',').map(x=>x.trim()).includes('External'))return['#71717a','#3f3f46','#fff'];return({person:['#fff','#64748b','#1e293b'],'software-system':['#1168bd','#0b4f91','#fff'],'software-system-instance':['#1168bd','#0b4f91','#fff'],container:['#438dd5','#25649e','#fff'],'container-instance':['#438dd5','#25649e','#fff'],component:['#85bbf0','#438dd5','#102a43'],'deployment-node':['#334155','#64748b','#fff'],'infrastructure-node':['#475569','#94a3b8','#fff']}[e.kind]||['#475569','#64748b','#fff'])}function nodesFor(v){const ids=[];for(const r of v.elements||[])if(elements.has(r.id)&&!ids.includes(r.id))ids.push(r.id);if(!ids.length)for(const rr of v.relationships||[]){const r=relationships.get(rr.id);if(r){if(elements.has(r.sourceId)&&!ids.includes(r.sourceId))ids.push(r.sourceId);if(elements.has(r.destinationId)&&!ids.includes(r.destinationId))ids.push(r.destinationId)}}return ids.map(id=>elements.get(id))}function layout(nodes){let cols=1;while(cols*cols<nodes.length&&cols<8)cols++;if(cols>4&&nodes.length<cols*(cols-1))cols--;return nodes.map((e,i)=>({e,x:80+(i%cols)*380,y:160+Math.floor(i/cols)*230,w:280,h:140,cols}))}function labelLines(value){if(value.length<=26)return[value];let cut=value.lastIndexOf(' ',26);if(cut<12)cut=26;const first=value.slice(0,cut),tail=value.slice(cut).trim(),second=tail.length>26?tail.slice(0,25)+'…':tail;return[first,second]}function edgePoints(a,b){const ax=a.x+140,ay=a.y+70,bx=b.x+140,by=b.y+70,dx=bx-ax,dy=by-ay,sx=Math.abs(dx)>0?140/Math.abs(dx):1e9,sy=Math.abs(dy)>0?70/Math.abs(dy):1e9,t=Math.min(sx,sy);return{sx:ax+dx*t,sy:ay+dy*t,dx:bx-dx*t,dy:by-dy*t}}function setVB(){svg.setAttribute('viewBox',`${viewBox.x} ${viewBox.y} ${viewBox.w} ${viewBox.h}`)}", output);
    fputs("function render(){svg.replaceChildren();const defs=S('defs'),marker=S('marker',{id:'arrow',markerWidth:10,markerHeight:10,refX:9,refY:3,orient:'auto'});marker.append(S('path',{d:'M0,0 L0,6 L9,3 z',fill:'#64748b'}));defs.append(marker);svg.append(defs);const placed=layout(nodesFor(current)),byId=new Map(placed.map(x=>[x.e.id,x]));let cols=placed[0]?.cols||1,rows=Math.ceil(placed.length/cols);viewBox={x:0,y:0,w:cols*380+60,h:rows*230+170};for(const rr of current.relationships||[]){const r=relationships.get(rr.id),a=r&&byId.get(r.sourceId),b=r&&byId.get(r.destinationId);if(!a||!b||a===b)continue;const p=edgePoints(a,b),g=S('g',{class:'relationship','data-source':r.sourceId,'data-destination':r.destinationId,'data-order':rr.order||r.order||0});g.append(S('line',{x1:p.sx,y1:p.sy,x2:p.dx,y2:p.dy,stroke:'#64748b','stroke-width':3,'marker-end':'url(#arrow)'}));if(r.description)g.append(S('text',{x:(p.sx+p.dx)/2,y:(p.sy+p.dy)/2-9,'text-anchor':'middle',fill:'#cbd5e1','font-size':13,'paint-order':'stroke',stroke:'#0f172a','stroke-width':5},r.description.slice(0,70)));svg.append(g)}for(const n of placed){const[c,s,t]=palette(n.e),g=S('g',{class:'node','data-id':n.e.id,tabindex:0,role:'button'});g.append(S('rect',{x:n.x,y:n.y,width:n.w,height:n.h,rx:12,fill:c,stroke:s,'stroke-width':3}));const nameLines=labelLines(n.e.name);nameLines.forEach((line,index)=>g.append(S('text',{x:n.x+140,y:n.y+(nameLines.length>1?36+index*25:50),'text-anchor':'middle',fill:t,'font-size':18,'font-weight':700},line)));g.append(S('text',{x:n.x+140,y:n.y+91,'text-anchor':'middle',fill:t,'font-size':14,opacity:.92},`[${n.e.kind}]`));if(n.e.technology)g.append(S('text',{x:n.x+140,y:n.y+118,'text-anchor':'middle',fill:t,'font-size':13,opacity:.82},n.e.technology.slice(0,42)));g.addEventListener('click',()=>select(n.e.id));g.addEventListener('dblclick',()=>drill(n.e.id));g.addEventListener('keydown',e=>{if(e.key==='Enter')drill(n.e.id)});svg.append(g)}step=0;applyStep();setVB();$('status').textContent=`${placed.length} ${T.elements} · ${current.kind}`;filter()}", output);
    fputs("function select(id){const e=elements.get(id);$('detailTitle').textContent=e.name;$('detailKind').textContent=e.kind;$('detailDescription').textContent=e.description||'—';$('detailTechnology').textContent=e.technology||'—';$('detailTags').textContent=e.tags||'—';for(const n of svg.querySelectorAll('.node'))n.classList.toggle('dim',n.dataset.id!==id);for(const r of svg.querySelectorAll('.relationship')){const active=r.dataset.source===id||r.dataset.destination===id;r.classList.toggle('active',active);r.classList.toggle('dim',!active)}}function drill(id){const target=DATA.views.find(v=>v.scopeId===id);if(target){current=target;$('view').value=target.key;render()}}function filter(){const q=$('search').value.trim().toLowerCase();for(const n of svg.querySelectorAll('.node')){const e=elements.get(n.dataset.id),match=!q||[e.name,e.description,e.technology,e.tags].some(x=>(x||'').toLowerCase().includes(q));n.classList.toggle('match',!!q&&match);if(q)n.classList.toggle('dim',!match)}}", output);
    fputs("function applyStep(){const dynamic=current.kind==='dynamic',rels=[...svg.querySelectorAll('.relationship')];$('previous').disabled=!dynamic;$('next').disabled=!dynamic;if(!dynamic){for(const r of rels)r.classList.remove('dim','active');return}const orders=rels.map(r=>Number(r.dataset.order)||0).filter(Boolean).sort((a,b)=>a-b);if(!orders.length)return;if(step<0)step=0;if(step>=orders.length)step=orders.length-1;const active=orders[step];for(const r of rels){const yes=Number(r.dataset.order)===active;r.classList.toggle('active',yes);r.classList.toggle('dim',!yes)}}", output);
    fputs("$('view').addEventListener('change',()=>{current=DATA.views.find(v=>v.key===$('view').value)||DATA.views[0];render()});$('search').addEventListener('input',filter);$('fit').addEventListener('click',render);$('previous').addEventListener('click',()=>{step--;applyStep()});$('next').addEventListener('click',()=>{step++;applyStep()});svg.addEventListener('wheel',e=>{e.preventDefault();const factor=e.deltaY>0?1.12:.89,cx=viewBox.x+viewBox.w/2,cy=viewBox.y+viewBox.h/2;viewBox.w*=factor;viewBox.h*=factor;viewBox.x=cx-viewBox.w/2;viewBox.y=cy-viewBox.h/2;setVB()},{passive:false});svg.addEventListener('pointerdown',e=>{drag={x:e.clientX,y:e.clientY,vx:viewBox.x,vy:viewBox.y};svg.setPointerCapture(e.pointerId)});svg.addEventListener('pointermove',e=>{if(!drag)return;viewBox.x=drag.vx-(e.clientX-drag.x)*viewBox.w/svg.clientWidth;viewBox.y=drag.vy-(e.clientY-drag.y)*viewBox.h/svg.clientHeight;setVB()});svg.addEventListener('pointerup',()=>drag=null);$('view').value=current.key;render();</script></body></html>\n", output);
    free(safe_json);
    if (fclose(output) != 0 || size > SC_OUTPUT_LIMIT) {
        free(data);
        data = NULL;
        (void)snprintf(error, error_size, "interactive HTML exceeds output limit");
    }
    if (data && size_out) *size_out = size;
    return data;
}

static const char *scene_style_name(sc_scene_style style) {
    switch (style) {
    case SC_SCENE_STYLE_PERSON: return "person";
    case SC_SCENE_STYLE_PRIMARY: return "primary";
    case SC_SCENE_STYLE_SECONDARY: return "secondary";
    case SC_SCENE_STYLE_TERTIARY: return "tertiary";
    case SC_SCENE_STYLE_GROUP: return "group";
    case SC_SCENE_STYLE_INFRASTRUCTURE: return "infrastructure";
    case SC_SCENE_STYLE_EXTERNAL: return "external";
    case SC_SCENE_STYLE_NOTE: return "note";
    case SC_SCENE_STYLE_NEUTRAL: return "neutral";
    }
    return "neutral";
}

static char *scene_json_for_script(const sc_scene *scene) {
    json_object *root = json_object_new_object();
    json_object *nodes = json_object_new_array();
    json_object *edges = json_object_new_array();
    if (!root || !nodes || !edges) goto fail;
    json_object_object_add(root, "schema", json_object_new_string("synapse.chart.scene/v1"));
    json_object_object_add(root, "family", json_object_new_string(scene->family));
    json_object_object_add(root, "title", json_object_new_string(scene->title));
    json_object_object_add(root, "kind", json_object_new_string(scene->kind));
    for (size_t i = 0; i < scene->node_count; i++) {
        const sc_scene_node *node = &scene->nodes[i];
        json_object *item = json_object_new_object();
        if (!item) goto fail;
        json_object_object_add(item, "id", json_object_new_string(node->id));
        json_object_object_add(item, "name", json_object_new_string(node->name));
        json_object_object_add(item, "description", json_object_new_string(node->description));
        json_object_object_add(item, "subtitle", json_object_new_string(node->subtitle));
        json_object_object_add(item, "tags", json_object_new_string(node->tags));
        json_object_object_add(item, "kind", json_object_new_string(node->kind));
        json_object_object_add(item, "style",
                               json_object_new_string(scene_style_name(node->style)));
        json_object_object_add(item, "x", json_object_new_int(node->x));
        json_object_object_add(item, "y", json_object_new_int(node->y));
        json_object_object_add(item, "width", json_object_new_int(node->width));
        json_object_object_add(item, "height", json_object_new_int(node->height));
        json_object_array_add(nodes, item);
    }
    for (size_t i = 0; i < scene->edge_count; i++) {
        const sc_scene_edge *edge = &scene->edges[i];
        json_object *item = json_object_new_object();
        if (!item) goto fail;
        json_object_object_add(item, "source", json_object_new_string(edge->source_id));
        json_object_object_add(item, "destination",
                               json_object_new_string(edge->destination_id));
        json_object_object_add(item, "label", json_object_new_string(edge->label));
        json_object_array_add(edges, item);
    }
    json_object_object_add(root, "nodes", nodes); nodes = NULL;
    json_object_object_add(root, "edges", edges); edges = NULL;
    const char *raw = json_object_to_json_string_ext(
        root, JSON_C_TO_STRING_PLAIN | JSON_C_TO_STRING_NOSLASHESCAPE);
    size_t raw_size = strlen(raw);
    if (raw_size > SC_OUTPUT_LIMIT / 6U) goto fail;
    char *safe = malloc(raw_size * 6U + 1U);
    if (!safe) goto fail;
    size_t used = 0;
    for (size_t i = 0; i < raw_size; i++) {
        const char *escape = raw[i] == '<' ? "\\u003c"
                             : raw[i] == '>' ? "\\u003e"
                             : raw[i] == '&' ? "\\u0026" : NULL;
        if (escape) { memcpy(safe + used, escape, 6U); used += 6U; }
        else safe[used++] = raw[i];
    }
    safe[used] = '\0';
    json_object_put(root);
    return safe;
fail:
    if (edges) json_object_put(edges);
    if (nodes) json_object_put(nodes);
    if (root) json_object_put(root);
    return NULL;
}

char *sc_render_scene_interactive_html(const sc_scene *scene, size_t *size_out,
                                       char *error, size_t error_size) {
    if (!scene || scene->node_count == 0) {
        (void)snprintf(error, error_size, "scene has no interactive nodes");
        return NULL;
    }
    char *safe_json = scene_json_for_script(scene);
    if (!safe_json) {
        (void)snprintf(error, error_size, "cannot serialize interactive scene");
        return NULL;
    }
    char *data = NULL;
    size_t size = 0;
    FILE *output = open_memstream(&data, &size);
    if (!output) { free(safe_json); return NULL; }
    fputs("<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">", output);
    fputs("<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'none'; object-src 'none'; base-uri 'none'; form-action 'none'\">", output);
    fputs("<title>Synapse Knowledge Graph</title><style>:root{color-scheme:dark;font-family:'Noto Sans',system-ui,sans-serif}*{box-sizing:border-box}body{margin:0;background:#0b1120;color:#e2e8f0;height:100vh;overflow:hidden}header{height:58px;display:flex;align-items:center;gap:10px;padding:9px 14px;background:#111827;border-bottom:1px solid #334155}input,button{background:#172033;color:#e2e8f0;border:1px solid #475569;border-radius:8px;padding:8px 10px}input{min-width:240px}button{cursor:pointer}main{height:calc(100vh - 58px);display:grid;grid-template-columns:minmax(0,1fr) 320px}#stage{overflow:hidden;background:#0f172a}svg{width:100%;height:100%;touch-action:none}.node{cursor:pointer}.node.dim,.relationship.dim{opacity:.1}.node.match rect{stroke:#facc15;stroke-width:6}.relationship.active line{stroke:#f8fafc;stroke-width:5}aside{padding:18px;border-left:1px solid #334155;background:#111827;overflow:auto}aside dt{color:#94a3b8;margin-top:12px;font-size:12px;text-transform:uppercase}aside dd{margin:4px 0;white-space:pre-wrap;overflow-wrap:anywhere}.spacer{flex:1}#status{color:#94a3b8;font-size:12px}@media(max-width:760px){main{grid-template-columns:1fr}aside{position:absolute;right:0;top:58px;bottom:0;width:min(88vw,320px);background:#111827ee}}</style></head><body>", output);
    fputs("<header><strong>Synapse Knowledge Graph</strong><input id=\"search\" type=\"search\" placeholder=\"Search notes\" aria-label=\"Search notes\"><button id=\"fit\">Fit</button><span class=\"spacer\"></span><span id=\"status\"></span></header><main><section id=\"stage\" aria-label=\"Interactive knowledge graph\"><svg id=\"canvas\" role=\"img\"></svg></section><aside><h2 id=\"detailTitle\">Select a note</h2><dl><dt>Path</dt><dd id=\"detailPath\">—</dd><dt>Tags</dt><dd id=\"detailTags\">—</dd></dl></aside></main><script>'use strict';const DATA=", output);
    fputs(safe_json, output);
    fputs(";const $=id=>document.getElementById(id),svg=$('canvas'),NS='http://www.w3.org/2000/svg',nodes=new Map(DATA.nodes.map(x=>[x.id,x]));let box={x:0,y:0,w:1200,h:800},drag=null;function S(name,attrs={},text=''){const e=document.createElementNS(NS,name);for(const[k,v]of Object.entries(attrs))e.setAttribute(k,String(v));if(text)e.textContent=text;return e}function setBox(){svg.setAttribute('viewBox',`${box.x} ${box.y} ${box.w} ${box.h}`)}function palette(style){return style==='note'?['#4f46e5','#818cf8','#fff']:['#475569','#94a3b8','#fff']}function points(a,b){const ax=a.x+a.width/2,ay=a.y+a.height/2,bx=b.x+b.width/2,by=b.y+b.height/2,dx=bx-ax,dy=by-ay,sx=Math.abs(dx)>0?a.width/2/Math.abs(dx):1e9,sy=Math.abs(dy)>0?a.height/2/Math.abs(dy):1e9,t=Math.min(sx,sy);return{sx:ax+dx*t,sy:ay+dy*t,dx:bx-dx*t,dy:by-dy*t}}function select(id){const n=nodes.get(id);$('detailTitle').textContent=n.name;$('detailPath').textContent=n.description||n.id;$('detailTags').textContent=n.tags||'—';for(const e of svg.querySelectorAll('.node'))e.classList.toggle('dim',e.dataset.id!==id);for(const e of svg.querySelectorAll('.relationship')){const active=e.dataset.source===id||e.dataset.destination===id;e.classList.toggle('active',active);e.classList.toggle('dim',!active)}}function filter(){const q=$('search').value.trim().toLowerCase();for(const e of svg.querySelectorAll('.node')){const n=nodes.get(e.dataset.id),match=!q||[n.name,n.description,n.tags].some(x=>(x||'').toLowerCase().includes(q));e.classList.toggle('match',!!q&&match);if(q)e.classList.toggle('dim',!match)}}function render(){svg.replaceChildren();const defs=S('defs'),marker=S('marker',{id:'arrow',markerWidth:10,markerHeight:10,refX:9,refY:3,orient:'auto'});marker.append(S('path',{d:'M0,0 L0,6 L9,3 z',fill:'#64748b'}));defs.append(marker);svg.append(defs);let right=0,bottom=0;for(const edge of DATA.edges){const a=nodes.get(edge.source),b=nodes.get(edge.destination);if(!a||!b)continue;const p=points(a,b),g=S('g',{class:'relationship','data-source':edge.source,'data-destination':edge.destination});g.append(S('line',{x1:p.sx,y1:p.sy,x2:p.dx,y2:p.dy,stroke:'#64748b','stroke-width':3,'marker-end':'url(#arrow)'}));if(edge.label)g.append(S('text',{x:(p.sx+p.dx)/2,y:(p.sy+p.dy)/2-8,'text-anchor':'middle',fill:'#cbd5e1','font-size':12,'paint-order':'stroke',stroke:'#0f172a','stroke-width':5},edge.label));svg.append(g)}for(const n of DATA.nodes){const[c,s,t]=palette(n.style),g=S('g',{class:'node','data-id':n.id,tabindex:0,role:'button'});g.append(S('rect',{x:n.x,y:n.y,width:n.width,height:n.height,rx:12,fill:c,stroke:s,'stroke-width':3}));g.append(S('text',{x:n.x+n.width/2,y:n.y+50,'text-anchor':'middle',fill:t,'font-size':18,'font-weight':700},n.name.length>30?n.name.slice(0,29)+'…':n.name));g.append(S('text',{x:n.x+n.width/2,y:n.y+91,'text-anchor':'middle',fill:t,'font-size':14,opacity:.92},'[note]'));g.addEventListener('click',()=>select(n.id));g.addEventListener('keydown',e=>{if(e.key==='Enter')select(n.id)});svg.append(g);right=Math.max(right,n.x+n.width+80);bottom=Math.max(bottom,n.y+n.height+80)}box={x:0,y:0,w:Math.max(800,right),h:Math.max(600,bottom)};setBox();$('status').textContent=`${DATA.nodes.length} notes · ${DATA.edges.length} edges`;filter()}$('search').addEventListener('input',filter);$('fit').addEventListener('click',render);svg.addEventListener('wheel',e=>{e.preventDefault();const f=e.deltaY>0?1.12:.89,cx=box.x+box.w/2,cy=box.y+box.h/2;box.w*=f;box.h*=f;box.x=cx-box.w/2;box.y=cy-box.h/2;setBox()},{passive:false});svg.addEventListener('pointerdown',e=>{drag={x:e.clientX,y:e.clientY,bx:box.x,by:box.y};svg.setPointerCapture(e.pointerId)});svg.addEventListener('pointermove',e=>{if(!drag)return;box.x=drag.bx-(e.clientX-drag.x)*box.w/svg.clientWidth;box.y=drag.by-(e.clientY-drag.y)*box.h/svg.clientHeight;setBox()});svg.addEventListener('pointerup',()=>drag=null);render();</script></body></html>\n", output);
    free(safe_json);
    if (fclose(output) != 0 || size > SC_OUTPUT_LIMIT) {
        free(data);
        data = NULL;
        (void)snprintf(error, error_size, "interactive scene HTML exceeds output limit");
    }
    if (data && size_out) *size_out = size;
    return data;
}
