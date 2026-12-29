<!-- SPDX-License-Identifier: MIT -->
# ADR 0002: Downstream Typed `sc_scene` Layer and Deterministic Sunflower/Grid Knowledge Layout

- **Status**: Accepted
- **Date**: 2026-08-26
- **Scope**: `src/chart_internal.h`, `src/scene.c`, `src/knowledge.c`, `src/render.c`, `src/tui.c`

## Context

Synapse Chart renders both C4 architecture models (`synapse.chart.model/v1`) and
separately owned Synapse Knowledge vault graphs (`synapse.knowledge.graph/v1`),
and must leave room for future chart families (sequence, state, ER, quantitative)
without flattening domain semantics into an untyped generic graph. At the same
time, SVG, TUI, and Knowledge interactive HTML share geometric layout and
presentation primitives, while Knowledge graphs can scale from a handful of
notes to thousands of nodes where quadratic force simulation would stall.

## Decision

1. **Preserve separate typed domain models**: `sc_model` (C4) and
   `sc_knowledge_graph` (`synapse.knowledge.graph/v1`) are validated independently
   under exact-major contracts. Knowledge rendering validates `vaultSha256`,
   `scope`/`depth` (`≤ 8`), sorted unique relative note IDs (rejecting
   traversal, leading/trailing `/`, and `\`), sorted unique non-self-loop edges,
   and exact summary counts. It never scans or mutates vaults or executes
   `.obsidian` content.
2. **Project into a bounded downstream `sc_scene` (`src/scene.c`)**: Both
   domain adapters map into `sc_scene` (`nodes`, `edges`, semantic
   `sc_scene_style`, and bounded coordinates clamped to `10,000,000`) for static
   SVG, native TUI, and Knowledge interactive HTML (`synapse.chart.scene/v1`).
   Multi-view C4 interactive HTML continues consuming `synapse.chart.model/v1`
   so view switching, dynamic steps, and scoped drill-down retain full C4
   semantics.
3. **Deterministic bounded layouts (`src/scene.c`)**:
   - **C4 SVG / TUI**: deterministic grid layout (`sc_scene_layout_grid`).
   - **Knowledge SVG / HTML (`sc_scene_layout_force`)**: for `node_count <= 512`,
     uses golden-angle (`2.39996322972865332` rad) sunflower initialization,
     120 iterations (`< 64` nodes) or 80 iterations (`64..512` nodes) of
     repulsion/attraction/gravity with cooling, followed by up to 96
     overlap-separation passes (`36 px` padding). For `node_count > 512`, falls
     back deterministically to a 32-column grid layout to bound worst-case CPU
     cost.

## Consequences

- **Positive**: Byte-identical SVG and HTML exports across runs; domain rules
  stay isolated per chart family (e.g., Knowledge graphs reject C4 `--view`
  selectors and `build` into `.synchart`); worst-case force layout runtime is
  strictly bounded.
- **Negative / Trade-offs**: Two HTML projection paths exist in `src/render.c`
  (C4 consumes `synapse.chart.model/v1`, Knowledge consumes
  `synapse.chart.scene/v1`); Knowledge graphs with `> 512` notes switch from
  organic force placement to a grid.
