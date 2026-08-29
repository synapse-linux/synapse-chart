# Architecture

```text
Structurizr JSON/DSL/.synchart     synapse.knowledge.graph/v1
              │                                 │
       typed C4 adapter                 typed knowledge adapter
              └──────────────┬──────────────────┘
                             ▼
                     downstream scene
                    grid / force layout
                  ┌──────────┼──────────┐
                  ▼          ▼          ▼
            native C TUI  static SVG  interactive HTML
```

The C17 process owns validation, normalization, layout and output publication.
The C4 adapters preserve C4 element and view kinds rather than treating them as
arbitrary nodes. A downstream `sc_scene` projection carries bounded presentation
nodes, edges, semantic styles and geometry to the SVG and native TUI renderers.
It is not a replacement domain model: future chart families retain distinct
typed schemas and only map into the shared scene after their own validation.
The existing multi-view C4 HTML renderer still consumes its normalized C4
projection so view switching and drill-down remain unchanged. The knowledge
HTML renderer consumes the downstream scene directly. The DSL adapter is line-,
token-, depth- and count-bounded. It
performs no includes, external resolution, plugin loading or execution; unsafe
directives and unknown semantic statements fail closed. Ignored property/style
blocks cannot affect commands or renderer code. Future chart adapters receive
their own schema majors and normalize only at the downstream scene boundary.

The ncursesw terminal renderer consumes the validated downstream scene while
retaining the typed C4 model for view selection and scoped drill-down. It
performs no subprocess launch or source mutation and remains usable without
Wayland or a browser. It provides bounded view/node navigation, panning, search,
details and dynamic steps. Its human presentation is deterministic `en_US`
regardless of the session locale.

The optional interactive artifact embeds normalized model data plus fixed
first-party CSS/JavaScript. It has no external resources or network capability.
Untrusted model strings reach SVG as escaped XML and the browser DOM as
`textContent`. Generated presentation is not an authority for editing sources.

A `.synchart` bundle is a compiled, non-executable C4 interchange artifact. It
is strictly read: only regular `manifest.json` and `model.json` entries are
allowed; duplicates, unknown schemas and unexpected entries fail closed.
Knowledge graphs remain derived JSON in this phase and cannot be built into a
`.synchart` bundle.

Knowledge force layout is deterministic and iteration-bounded. It uses a stable
node order, fixed sunflower initialization, bounded repulsion/attraction and
coordinate clamps for up to 512 nodes. Larger graphs use a deterministic grid
fallback rather than unbounded quadratic work. The renderer never reads a vault
or executes `.obsidian` content.
