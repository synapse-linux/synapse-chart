workspace "Synapse DSL Fixture" "Bounded direct Structurizr DSL fixture." {
  !identifiers hierarchical

  model {
    reader = person "Reader" "Reads architecture diagrams."

    platform = softwareSystem "Synapse Platform" "First-party developer environment." {
      web = container "Web Console" "Presents bounded architecture views." "C17 and HTML" {
        properties {
          "security.network" "disabled"
        }
        api = component "Chart API" "Normalizes and renders typed diagrams." "C17"
      }
      store = container "Model Store" "Stores non-executable models." "JSON" "Database"
    }

    deploymentEnvironment "Production" {
      deploymentNode "Developer Machine" "Offline workstation." "Linux" {
        containerInstance platform.web
      }
    }

    reader -> platform.web "Opens diagrams" "Local invocation"
    reader -> platform.web.api "Inspects model details" "Local invocation"
    platform.web.api -> platform.store "Reads normalized models" "Typed data"
  }

  views {
    systemContext platform "SystemContext" "People and the Synapse system." {
      title "C1 System Context"
      include reader
      include platform
      autolayout lr
    }

    container platform "Containers" {
      title "C2 Containers"
      include reader
      include *
      autolayout lr
    }

    component platform.web "Components" {
      title "C3 Components"
      include reader
      include *
      include platform.store
      autolayout lr
    }

    dynamic platform "Runtime" "Read-only inspection path." {
      reader -> platform.web.api "Inspects model details" "Local invocation"
      platform.web.api -> platform.store "Reads normalized models" "Typed data"
      autolayout lr
    }

    deployment platform "Production" "Deployment" {
      title "Production Deployment"
      include *
      autolayout tb
    }

    styles {
      element "Person" {
        shape Person
        background #08427b
        color #ffffff
      }
    }
  }

  configuration {
    scope softwaresystem
  }
}
