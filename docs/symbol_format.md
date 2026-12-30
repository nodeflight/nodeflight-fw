# NodeFlight symbol format

A symbol is the shape that host tooling draws for a module in a block diagram, as a circle with signs for `sub_f`. A module description names its symbol; the shapes are in a file with the ending `.nfsym` beside it: `arithmetic.nfsym` has the symbols of `arithmetic.nfmod`. A module without a symbol is a rectangle with its name. The firmware contains no symbols, and no netlist depends on one.

The build checks the symbols and copies the files to the [catalog](catalog.md) of each deployment. They are in no other output: not in `out/<target>/modules/` and not in `/int/modules/`.

## Symbols of a module

```kdl
module mul_f {
    doc "Multiplies two float links on each run of a schedule."
    symbol product
    symbol gain when=param
    ...
}
```

- `symbol <name>` names a symbol of the `.nfsym` file with the name of the description.
- `when=param` applies while exactly one link argument of the instance reads a param (`@<name>`). The symbol without `when` applies otherwise.
- A module has one symbol without `when`, and at most one with `when=param` beside it.

## Symbol file

The file is UTF-8 text in the subset of KDL v2 of the module descriptions (see [KDL subset](module_description_format.md#kdl-subset)).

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

The first node is `nodeflight-symbols version=1`. Each further node is a `symbol` with a name, a C identifier that is unique in the file, and its `width` and `height`: multiples of 20, at most 200. A port in the middle of a side is then on the grid of the editor. `stretch=#true` makes the [height depend on the number of ports](#stretched-symbols). Every symbol is named by a module.

A symbol has these children, in this order, at most 64, without those of a `path`:

| Node | Arguments and properties | Number |
| ---- | ------------------------ | ------ |
| Outline: `circle`, `rectangle`, `polygon` or `path` | as below | one |
| `bubble` | `<x> radius=<r>` | at most one |
| `origin` | `<x> <y>` | at most one |
| Drawing: `circle`, `rectangle`, `polygon`, `line`, `curve`, `text`, `param-name` | as below | any |
| `port` | `<argument>`, `text`, `side` | at most one for each argument |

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

Colours, fonts and line widths are those of the tool, so that a symbol fits each theme. Text is 12 pixels high at 100 % zoom.

### Coordinates

Coordinates are numbers in pixels at 100 % zoom, `x` to the right and `y` down.

- The outline is relative to the centre of the block. It touches all four sides of the box of `width` and `height`, on which the ports stand, together with the bubble if there is one.
- A `polygon` or `path` crosses each horizontal line between the upper and the lower side exactly twice, and has the centre of the block inside. So a wire from the left or the right ends at one point of it, also at a concave back. A horizontal edge is on the upper or the lower side only, and consecutive points are different; the end of a `path` can be its start.
- A `curve` of a `path` counts as 16 straight segments, between its points at t = i/16, for all checks and in the tools. The build compares the outline with the box without a tolerance: a curve touches a side at its start or its end.
- `bubble` is a circle that belongs to the outline, as at the output of an inverter. Its centre is at `<x>` on the middle line of the block, `y` = 0. It turns with the block, and wires end at it. It leaves no gap to the outline in `x`.
- The drawing is relative to the origin, a point given relative to the centre of the block; without `origin`, it is the centre.

A block can face in four directions. The outline, the bubble and the origin turn with it, and the drawing stays upright. For up and down, width and height change places.

| Direction | Point `x y` of the outline or of the origin |
| --------- | ------------------------------------------- |
| right     | `x y`   |
| left      | `-x y`  |
| down      | `y x`   |
| up        | `y -x`  |

The drawing lies within the box in all four directions. A symbol of 60 by 40 without `origin` has room for a drawing of 40 by 40.

### Stretched symbols

A symbol with `stretch=#true` fits any number of inputs. While the block faces right, its height is 20 * (n + 1), at least `height`, where n is the larger number of ports of the left and the right side: the height of a block without a symbol. The width stays.

- The `y` of the outline and of the origin scale with the height. The radius of a bubble and of the corners of a `rectangle`, and the drawing, do not.
- The limit of 200 holds for `height` in the file, not for the height of the block.
- An outline that is a `circle` cannot be stretched.

### Ports

`port <argument>` names a link argument of each module that uses the symbol. A port of a list argument applies to all inputs of the list. A port has at least one property:

- `text="<text>"`: a sign that stands at the port in place of its name, 1 to 16 characters. The sign belongs to the port: it moves with it to another side. The minus sign is `−` (U+2212).
- `side=left|top|right|bottom`: the side of the port when a tool adds the block, for a block that faces right. Without it, the port is on its default side.

An argument without `port`, one without `text`, and an output show no name in the block.

## Build

A module registers its symbol files in its `.pbb`, beside its descriptions:

```
lib.lang.moddesc.mod { dir = cwd; src = ["arithmetic.nfmod",]; symbols = ["arithmetic.nfsym",]; }
```

`builddef/lib/moddesc/moddesc.py` checks them with the table of the modules of the target, and fails the build with messages of the form

```
[moddesc error]: src/module/math/arithmetic.nfmod:6: Unknown symbol sum, expected in src/module/math/arithmetic.nfsym
[moddesc error]: src/module/math/arithmetic.nfsym:6: Unknown port a, no link argument of module add_f
[moddesc error]: src/module/math/arithmetic.nfsym:4: Unused symbol sum
```
