# Icons of a package

A package can bring its own drawings for the built-in icons. It needs no code, only a manifest. Installing
changes nothing: open Settings → Extensions, approve the package, find **Icons** and pick the package in
Actions. Cmd Z takes the pick back. In settings.toml the same pick is:

```toml
[parts]
"app.icons" = "line-icons" # "built-in" restores ours
```

Start from the sample:

```sh
keystack ext create my-icons --part app.icons
keystack ext test my-icons
```

## Draw an icon

```toml
schema = 2
abi = 1
features = 2
slug = "my-icons"
title = "My icons"

[icons]
folder = "line M3 5 H9 L12 8 H21 V19 H3 Z"
plus = "fill M10 4 H14 V10 H20 V14 H14 V20 H10 V14 H4 V10 H10 Z"
```

A name is one that `keystack ext icons` prints with `ember.` in front. An icon without a drawing stays
built in. The grid is 24 by 24 and starts at the top left.

Word or letter | Numbers | Meaning
---|---|---
line | | What follows is drawn as a line 2 units wide
fill | | What follows is filled. Where two shapes overlap there is a hole
M, L | x y | Move to, line to
H, V | x or y | Line across, line down
C | x1 y1 x2 y2 x y | Curve with two handles
Q | x1 y1 x y | Curve with one handle
Z | | Back to the start of the shape
O | x y r | Circle

Every number is a place on the grid, never a distance. Colours, the tile and the size stay Keystack's.

Each drawing is checked when the package is read, not while drawing: at most 2048 bytes and 512 straight
pieces (a curve is 8), all of it on the grid, at least half the grid wide or high, and neither nearly
empty nor a full square. One bad drawing refuses the package, and the error names the icon and the line.

A package with more than 1500 pieces together is painted beside the launcher: the icons you had stay until
it is ready. The files of a package are read again only when one of them changed.

## What stays ours

`shield` and `warning` cannot be replaced, and neither can `neutral`, the empty tile. While a question, a
permission, an approval or the page of one extension or tool is open, every icon is the built-in one. In
Settings that holds for every page with a right on it, such as Advanced with its Permissions, and for a search
that finds one. Icons of the
system, of apps and of the Actions menu are not in this set.

A package that is turned off, removed, changed or no longer approved stops drawing, and the built-in icons
are back.
