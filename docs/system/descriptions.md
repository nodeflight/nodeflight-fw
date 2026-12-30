# Description files

Firmware, documentation and host tools need the same facts: the arguments of a module, the pins of a serial port, the flash size of a chip. Separate copies drift apart. Each fact therefore has one source, a **description file**, and the build generates everything else.

```mermaid
flowchart LR
  subgraph src["Description files"]
    direction TB
    m["Modules"]
    p["Peripheral types"]
    c["Chips"]
    b["Board"]
  end
  src --> build["Build"]
  build --> fw["Firmware<br/>tables, memory map"]
  build --> doc["Documentation<br/>module reference"]
  build --> cat["Catalog<br/>for host tools"]
  build --> int["Internal disk<br/>of the device"]
  classDef a fill:#fff3c4,stroke:#b8962e
  classDef t fill:#eaf1fa,stroke:#7a9cc6
  class m,p,c,b a
  class build,fw,doc,cat,int t
  style src fill:#ffffff,stroke:#b8962e
```

*Description files and their results*

| Description | Content | Main use |
| ----------- | ------- | -------- |
| Module | Arguments, outputs, types, physical quantities, explanation | Loader checks, reference, tool palette |
| Peripheral type | Resource slots, such as transmit pin and DMA stream | Loader checks, tool forms |
| Chip | Peripheral instances, permitted pins, memory sizes | Firmware tables, linker memory map |
| Board | Name, connections and files of a device | Tool selection of a device |
| Symbol | Drawing for a module | Node diagram |

## Catalog

A host tool must offer exactly the modules that a device contains. The build therefore writes a **catalog** for each [deployment](../deployments.md): all description files that apply to this firmware and board. A tool reads the catalog and needs no knowledge about single modules.

The internal disk carries the module descriptions as well, together with the build ID for their firmware. A tool can compare this ID with the running firmware, and detect descriptions from another version.

## Limits

- The firmware contains names, types and argument rules. Quantities, value ranges and explanations stay in the files, and only host tools use them.
- A new module needs a description before it can be built, so the module reference is always complete.

The formats: [Modules](../module_description_format.md), [Symbols](../symbol_format.md), [Peripheral types](../peripheral_descriptions.md), [Chips](../hardware_descriptions.md), [Boards](../board_metadata.md), [Catalog](../catalog.md).
