// SPDX-License-Identifier: MIT
workspace "Synapse Chart" "Console-first C17 C4 and Knowledge Graph compiler and renderer." {
  !identifiers hierarchical

  model {
    operator = person "Operator / Developer" "Inspects, compiles, exports, and views C4 and Knowledge diagrams via CLI or TUI."

    sources = softwareSystem "Structurizr Workspaces & .synchart" "User-owned workspace.json, safe-profile .dsl, normalized model JSON, or .synchart bundles." {
      tags "External"
    }

    knowledge = softwareSystem "Synapse Knowledge" "Separately owned vault tool emitting exact-major synapse.knowledge.graph/v1 JSON." {
      tags "External"
    }

    desktop = softwareSystem "Desktop MIME, Foot & xdg-open" "Host terminal emulator (foot), Synapse Files fixed argv, and optional xdg-open browser dispatch." {
      tags "External"
    }

    storage = softwareSystem "Local Filesystem & Runtime Dir" "Caller-owned output directories and private mode-0700 XDG_RUNTIME_DIR staging." {
      tags "External"
    }

    chart = softwareSystem "Synapse Chart" "First-party C17 CLI and ncursesw TUI compiling and rendering C4 and Knowledge graphs without a JVM or PlantUML." {
      cli = container "CLI Dispatcher & Runtime Launcher" "Parses inspect, build, view, tui, and export subcommands and launches optional xdg-open via direct argv." "C17 (src/main.c)"
      c4Adapter = container "C4 Importer & Bundle Codec" "Parses Structurizr JSON, safe-profile DSL, normalized JSON, and deterministic .synchart ZIP bundles." "C17, json-c, libarchive, libcrypto (src/model.c, src/dsl.c)"
      knowledgeAdapter = container "Knowledge Graph Adapter" "Validates exact-major synapse.knowledge.graph/v1 payloads without reading or mutating vaults." "C17, json-c (src/knowledge.c)"
      sceneEngine = container "Downstream Scene & Layout Engine" "Projects typed domain models into sc_scene and runs deterministic grid or bounded sunflower force layout." "C17, libm (src/scene.c)"
      tuiRenderer = container "Native ncursesw TUI" "Browser-independent interactive terminal viewer with deterministic en_US UI and control-byte sanitization." "C17, ncursesw (src/tui.c)"
      artifactRenderer = container "SVG & Offline HTML Renderers" "Produces XML-escaped static SVG and CSP-locked DOM-safe offline interactive HTML." "C17, json-c (src/render.c)"
    }

    deploymentEnvironment "Workstation" {
      deploymentNode "Linux Workstation (x86-64-baseline)" "Hardened C17 ELF executable and shared system libraries." "Linux" {
        containerInstance chart.cli
        containerInstance chart.c4Adapter
        containerInstance chart.knowledgeAdapter
        containerInstance chart.sceneEngine
        containerInstance chart.tuiRenderer
        containerInstance chart.artifactRenderer
      }
    }

    operator -> chart.cli "Runs inspect, build, tui, export, view" "CLI / TTY"
    desktop -> chart.cli "Opens *.synchart via foot" "Direct argv"
    chart.cli -> chart.c4Adapter "Loads C4 inputs and builds .synchart" "In-process C API"
    chart.cli -> chart.knowledgeAdapter "Detects and validates knowledge graphs" "In-process C API"
    chart.c4Adapter -> sources "Reads regular non-symlink source files" "POSIX lstat / read"
    chart.knowledgeAdapter -> knowledge "Consumes derived graph JSON" "synapse.knowledge.graph/v1"
    chart.c4Adapter -> chart.sceneEngine "Projects C4 view into sc_scene" "In-process C API"
    chart.knowledgeAdapter -> chart.sceneEngine "Projects knowledge graph into sc_scene" "In-process C API"
    chart.sceneEngine -> chart.tuiRenderer "Supplies grid-positioned scene" "In-process C API"
    chart.sceneEngine -> chart.artifactRenderer "Supplies laid-out scene for SVG/HTML" "In-process C API"
    chart.c4Adapter -> chart.artifactRenderer "Supplies normalized C4 model for multi-view HTML" "In-process C API"
    chart.artifactRenderer -> storage "Publishes atomic no-overwrite SVG/HTML" "mkstemp + fsync + link"
    chart.c4Adapter -> storage "Publishes deterministic .synchart ZIP" "mkstemp + fsync + link"
    chart.cli -> storage "Stages mode-0600 HTML in XDG_RUNTIME_DIR" "POSIX lstat / publish"
    chart.cli -> desktop "Invokes xdg-open on private HTML (5 s timeout)" "fork / execvp"
  }

  views {
    systemContext chart "SystemContext" "External actors, inputs, desktop integrations, and storage boundaries." {
      title "C4 System Context — Synapse Chart"
      include operator
      include sources
      include knowledge
      include chart
      include desktop
      include storage
      autolayout lr
    }

    container chart "Containers" "Internal C17 building blocks inside the synapse-chart executable." {
      title "C4 Container View — Synapse Chart"
      include operator
      include *
      autolayout lr
    }

    dynamic chart "Runtime" "Compile, layout, and interactive viewing runtime flows." {
      title "Runtime View — Compile, Export, and Interactive Paths"
      operator -> chart.cli "Invokes inspect, build, tui, export, or view" "CLI / TTY"
      chart.cli -> chart.c4Adapter "Loads and validates bounded C4 source" "In-process C API"
      chart.c4Adapter -> chart.sceneEngine "Builds sc_scene and runs deterministic layout" "In-process C API"
      chart.sceneEngine -> chart.artifactRenderer "Renders escaped SVG or offline HTML" "In-process C API"
      chart.artifactRenderer -> storage "Publishes atomically without overwrite" "mkstemp + fsync + link"
      autolayout lr
    }

    deployment chart "Workstation" "Deployment" "Single-host Linux workstation deployment." {
      title "Deployment View — Linux Workstation"
      include *
      autolayout tb
    }

    styles {
      element "Person" {
        shape Person
        background "#0f4c81"
        color "#ffffff"
      }
      element "Software System" {
        background "#1f6fb2"
        color "#ffffff"
      }
      element "External" {
        background "#64748b"
        color "#ffffff"
      }
      element "Container" {
        background "#0369a1"
        color "#ffffff"
      }
    }
  }
}
