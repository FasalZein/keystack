# Ember tiles

Icons based on Solar by 480 Design (https://www.figma.com/community/file/1166831539721848736), CC BY 4.0 (https://creativecommons.org/licenses/by/4.0/). Changed: shapes, colours, gradients, tiles and sizes. See [LICENSE](LICENSE).

Not from Solar: the magnifier (`launcher`) and the crossed cloud (`offline`) are ours. The palette (`appearance`) uses the outline from [pi-roam-arc](https://github.com/FasalZein/pi-roam-arc) (MIT).

Each role is a vector on a 24-unit grid. The two marks in `glass/` set optical weight, size and shadow: 51 units on a 64-unit tile through 28 pt, 46 above. Search and General also have separate small paths. The other drawings share their geometry. The empty `neutral.svg` takes a system symbol when there is no drawing. Color belongs to the object, not to a flat tile behind it.

An extension can set the existing manifest field, for example `icon = "ember.ports"`. The available names are:

- `ember.activity`: bar chart
- `ember.advanced`: sliders
- `ember.ai`: sparkles
- `ember.app`: window
- `ember.appearance`: paint palette
- `ember.capture`: camera
- `ember.clipboard`: clipboard
- `ember.coin`: two coins
- `ember.currency`: dollar sign
- `ember.database`: stacked disks
- `ember.debug`: bug
- `ember.deny`: prohibition sign
- `ember.disk`: pie chart
- `ember.expansion`: insertion point and arrow
- `ember.extensions`: three squares and a circle
- `ember.file`: document
- `ember.findfiles`: folder with magnifier
- `ember.folder`: folder
- `ember.gauge`: speedometer
- `ember.general`: gear
- `ember.hash`: number sign
- `ember.import`: arrow into a tray
- `ember.keyboard`: keyboard
- `ember.launcher`: magnifier
- `ember.link`: chain links
- `ember.music`: music notes
- `ember.news`: newspaper
- `ember.offline`: crossed cloud
- `ember.password`: padlock
- `ember.plus`: plus sign in a circle
- `ember.ports`: plug
- `ember.pr`: branch arrows
- `ember.shield`: shield with check mark
- `ember.snippet`: code brackets
- `ember.speed`: lightning bolt
- `ember.stop`: stop button
- `ember.studio`: flask
- `ember.terminal`: command prompt
- `ember.test`: play button
- `ember.textsearch`: document with magnifier
- `ember.updates`: refresh arrow
- `ember.voice`: microphone
- `ember.warning`: warning triangle
- `ember.wifi`: wireless signal

The names are also listed by `keystack ext icons`. Existing SF symbols and app icons still work. App badges and windows where the whole set could not be uploaded use monochrome fallback symbols.

## Action glyphs

`actions/<name>.svg` are the Solar bold duotone glyphs of the action rows (⌘K and the rows on file and extension pages). Each has two groups, `back` and `front`, without a colour: the app colours them for the theme when a menu first opens (`src/ui/glyph_theme.blood`). `magnifier` is ours. Changed from Solar: `copy` and `copy-plus` have their layers swapped; `list`, `text-align-left`, `arrow-left-to-line`, `arrow-down-to-line` and `power` sit on a filled shape. `src/views/action_glyphs.blood` says which symbol name gets which glyph. A symbol without one, such as an extension's own, keeps its system picture. To add a glyph: add the file, its name in `tools/gen_ember.blood`, its symbol in the map and, when it is not steel, its family in `glyph_hue`.

## Regeneration

The generated Blood module ships with the sources, so building on macOS, Linux and Windows needs no SVG or image tools. From the repository root on macOS, with resvg 0.49.0 and ImageMagick 7 on PATH:

    EMBER_TMP="$(mktemp -d)" .toolchain/0.0.30/blood run tools/gen_ember.blood

For just the tiles and the two app finishes, add `EMBER_TILES_ONLY=1`. Commit the updated `src/views/ember_assets.blood`. After changing a drawing, set `EMBER_PROOF_DIR` to an existing folder and run `./scripts/test.sh src/views/ember_icons_tests.blood` to write the native 1× and 2× sheets. Never use a real profile for UI proof.

## Editing an icon

- Edit the role SVG. Red (#f00) marks the secondary object, green (#0f0) the main face and blue (#00f) a detail cut into the face. These are coverage channels, not display colors. Keep important strokes at least 2.4 units wide. When a large layer dominates, use it as the face with details cut into it. For paired objects, keep the smaller or further one in back.
- Each `glass/<hue>[-s][-l].svg` has the plate at left and four samples at right: back, face, cut, shadow. The suffixes mean small drawing and light window. The generator checks the interior of the plate and moves an ink ramp toward white or black only as far as needed for 3:1. Default hues are in COLORS, in NAMES order. Verify any palette edit against all the shapes: extensions can pair them freely.
- The manifest's existing `icon` and `tint` fields suffice: for example `icon = "cable.connector"` with `tint = "teal"`. Accent (the default) keeps the tile's own accent. Green, amber, red, blue, purple, teal and gray select the corresponding glass and ink. Both pack and command symbols work. The mapping covers 87 of 230 system names and all 44 named Ember tiles; unknown artwork and app badges retain the symbol path. When adding a role, update the generator, extension name catalog, mapping and fallback together.

## Runtime

The generated module packs masks separately from paints (DEFLATE, base64). A window takes the 24 and 64 px sets at 1× or the 48 and 128 px sets at 2×. On upload, the catalog’s tint pairs and their grey switched-off variants join the built-ins. ID 234 is for the action glyphs. Four 15-column atlases use IDs 235–238 (small dark, small light, large dark, large light); settings' two 44 pt app pictures use 255–256. The launcher and Settings select UV regions in their own window. No decoder, file access or tint blending in the drawing functions.

The app icon files come from `scripts/app-icons.sh`.
