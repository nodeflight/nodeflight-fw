# NodeFlight symbol format

A block diagram is read faster when a sum looks like a sum. A symbol is the shape that host tools draw for a module; a module without one is a rectangle with its name. The firmware contains no symbols, and no netlist depends on one.

<svg viewBox="0 0 480 90" width="480" height="90" role="img" aria-label="Symbols difference, gain, or_gate and not_gate" style="max-width:100%;display:block;margin:0 auto">
<g fill="#eaf1fa" stroke="#7a9cc6" stroke-width="1.5">
<circle cx="60" cy="35" r="20"/>
<polygon points="140,15 140,55 220,35"/>
<path d="M270,15 L292,15 C308,15 322,23 330,35 C322,47 308,55 292,55 L270,55 C280,42 280,28 270,15 Z"/>
<polygon points="390,15 440,35 390,55"/>
<circle cx="445" cy="35" r="5"/>
</g>
<g font-family="sans-serif" font-size="12" text-anchor="middle" fill="#333333">
<text x="30" y="31">+</text>
<text x="70" y="68">−</text>
<text x="168" y="39">kp</text>
<text x="60" y="86">difference</text>
<text x="180" y="86">gain</text>
<text x="300" y="86">or_gate</text>
<text x="420" y="86">not_gate</text>
</g>
</svg>

*The symbols of the [example](#symbol-file) below. `kp` is the name of the param that the gain reads.*

The shapes are in `<file>.nfsym` beside the description `<file>.nfmod`. The build checks them and copies the file to the [catalog](catalog.md) of each deployment, and to no other output.

## Symbols of a module

```kdl
module mul_f {
    doc "Multiplies two float links on each run of a schedule."
    symbol product
    symbol gain when=param
    ...
}
```

| Line                        | Used while                                                                   | Per module                     |
| --------------------------- | ---------------------------------------------------------------------------- | ------------------------------ |
| `symbol <name>`             | The other does not apply                                                     | one                            |
| `symbol <name> when=param`  | Exactly one link argument of the instance reads a param, `@<name>`           | at most one, beside the first  |

## Symbol file

UTF-8 text in the [KDL subset](module_description_format.md#kdl-subset) of the description files:

```kdl
// Symbols of arithmetic.nfmod, see docs/symbol_format.md
nodeflight-symbols version=1

symbol difference width=40 height=40 {
    circle 0 0 radius=20
    port pos text="+"
    port neg text="−" side=bottom
}

symbol gain width=80 height=40 {
    polygon -40 -20 -40 20 40 0
    origin -12 0
    param-name 0 0
}

symbol or_gate width=60 height=40 stretch=#true {
    path -30 -20 {
        line -8 -20
        curve 8 -20 22 -12 30 0
        curve 22 12 8 20 -8 20
        line -30 20
        curve -20 7 -20 -7 -30 -20
    }
}

symbol not_gate width=60 height=40 {
    polygon -30 -20 20 0 -30 20
    bubble 25 radius=5
}
```

| Node                 | Argument                        | Properties                                                                 |
| -------------------- | ------------------------------- | -------------------------------------------------------------------------- |
| `nodeflight-symbols` | none                            | `version=1`; first node, once                                              |
| `symbol`             | C identifier, unique in the file | `width`, `height`: multiples of 20, at most 200, so that a port in the middle of a side is on the grid of the editor. `stretch=#true`: [height by the number of ports](#stretched-symbols) |

Every symbol is named by a module. It has at most 64 children, without those of a `path`, in this order:

| Child | Arguments and properties | Number |
| ----- | ------------------------ | ------ |
| Outline: `circle`, `rectangle`, `polygon` or `path` | [Shapes](#shapes) | one |
| `bubble` | `<x> radius=<r>` | at most one |
| `origin` | `<x> <y>` | at most one |
| Drawing: `circle`, `rectangle`, `polygon`, `line`, `curve`, `text`, `param-name` | [Shapes](#shapes) | any |
| `port` | `<argument>`, `text`, `side` | at most one for each argument |

### Shapes

| Shape | Arguments and properties |
| ----- | ------------------------ |
| `circle` | `<x> <y> radius=<r>`, the centre |
| `rectangle` | `<x1> <y1> <x2> <y2>`, the upper left and the lower right corner; `radius=<r>` rounds the corners |
| `polygon` | `<x> <y>` of 3 to 64 corners. It is closed |
| `path`, only as the outline | `<x> <y>` of the start. Its 2 to 64 children continue from it, each from the end of the one before: `line <x> <y>` to a point, `curve` with two control points and the end of a cubic Bézier curve. It is closed |
| `line` | `<x> <y>` of 2 to 64 points. It is open |
| `curve` | `<x> <y>` of the start, two control points and the end of a cubic Bézier curve |
| `text` | `<x> <y> "<text>"`, centred on the point, 1 to 16 characters |
| `param-name` | `<x> <y>`: the name of the param, centred on the point. At most one, only in a symbol with `when=param` |

Each shape of the drawing, except `text` and `param-name`, can have `turn=#true`: it [turns with the block](#coordinates) as the outline does.

Colours, fonts and line widths are those of the tool, so that a symbol fits each theme. Text is 12 pixels high at 100 % zoom.

### Coordinates

Coordinates are in pixels at 100 % zoom, `x` to the right and `y` down.

| Part      | Relative to             | Rule                                                                                         |
| --------- | ----------------------- | -------------------------------------------------------------------------------------------- |
| Outline   | Centre of the block     | Touches all four sides of the box of `width` and `height`, with the bubble if there is one: the ports stand on the box |
| `polygon`, `path` as outline | Centre of the block | Crosses each horizontal line between the upper and the lower side exactly twice, with the centre inside. A wire from the left or right then ends at one point, also at a concave back |
| `bubble`  | Middle line of the block, `y` = 0 | Belongs to the outline, as at the output of an inverter: wires end at it. No gap to the outline in `x` |
| `origin`  | Centre of the block     | Point that the drawing is relative to; the centre without it                                  |
| Drawing   | `origin`                | Lies within the box in all four directions of the block. With `turn=#true`, one direction is enough |

- A horizontal edge of a `polygon` or `path` is on the upper or the lower side only. Consecutive points are different; the end of a `path` can be its start.
- A `curve` of a `path` counts as 16 straight segments, between its points at t = i/16, in the checks and in the tools. The checks have no tolerance: a curve touches a side at its start or its end.

A block faces in one of four directions. Outline, bubble and origin turn with it, and the drawing stays upright, except the shapes with `turn=#true`. These suit a drawing that leads from the inputs to the output, as the contacts of a switch. For up and down, width and height change places.

| Direction | Point `x y` of the outline, of the origin or of a shape with `turn=#true` |
| --------- | ------------------------------------------- |
| right     | `x y`   |
| left      | `-x y`  |
| down      | `y x`   |
| up        | `y -x`  |

A symbol of 60 by 40 without `origin` has room for a drawing of 40 by 40.

### Stretched symbols

`stretch=#true` fits a symbol to any number of inputs. While the block faces right, its height is 20 × (n + 1), at least `height`, where n is the larger number of ports of the left and the right side.

| Scales with the height           | Stays                                                              |
| -------------------------------- | ------------------------------------------------------------------ |
| `y` of the outline and the origin | Width, drawing, radius of a bubble and of the corners of a `rectangle` |

The limit of 200 holds for `height` in the file, not for the block. A `circle` as outline cannot be stretched.

### Ports

`port <argument>` names a link argument of each module that uses the symbol. For a list argument, it applies to all inputs. It has at least one property:

| Property                       | Meaning                                                                                    |
| ------------------------------ | ------------------------------------------------------------------------------------------ |
| `text="<text>"`                | Sign at the port, 1 to 16 characters. It moves with the port to another side. The minus sign is `−` (U+2212) |
| `side=left\|top\|right\|bottom` | Side of the port when a tool adds the block, for a block that faces right. Default side without it |

An argument without `text`, and an output, show no name in the block.

## Build

A module registers its symbol files in its `.pbb`, beside its descriptions:

```
lib.lang.moddesc.mod { dir = cwd; src = ["arithmetic.nfmod",]; symbols = ["arithmetic.nfsym",]; }
```

```
[moddesc error]: src/fundamentals/math/arithmetic.nfmod:6: Unknown symbol sum, expected in src/fundamentals/math/arithmetic.nfsym
[moddesc error]: src/fundamentals/math/arithmetic.nfsym:6: Unknown port a, no link argument of module add_f
[moddesc error]: src/fundamentals/math/arithmetic.nfsym:4: Unused symbol sum
```
