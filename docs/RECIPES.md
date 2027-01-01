# An extension in ten lines

A recipe is an extension written as a few lines of text: no compiler, no JavaScript. Keystack reads it with the
same helper, the same site list and the same approval as a script, so a recipe cannot reach anything its
description does not name.

```sh
keystack ext create crates --template recipe
keystack ext test crates      # runs it against fixtures.json, without a network
keystack ext install crates
keystack ext approve crates
```

## The description

```toml
schema = 3
slug = "crates"
title = "Search Crates"
version = "0.1.0"
run = "recipe.txt"

[needs]
internet = ["crates.io"]   # the only site this recipe may ask

[[commands]]
name = "search"
title = "Search Crates"
mode = "view"
```

## The recipe

```text
[search]
fetch https://crates.io/api/v1/crates?per_page=20&q={typed}
each crates
  row {name}
  beside {description}
  note {downloads|short}
  open https://crates.io/crates/{name}
  copy cargo add {name}
end
nothing No crate is called that
```

- `[search]` starts the block of the command `search`. `{typed}` is what the person typed; in an address it is
  encoded for you.
- `fetch` asks a site. Keystack sends the request, then runs the recipe again with the answer. A site that is
  not under `[needs] internet` is refused, with the line number.
- `each crates` walks the list `crates` of the answer. `row`, `beside` and `note` make the row; `open`,
  `copy` and `paste` are its actions.
- `nothing` is what the list says when it is empty.
- `more {next}` gives the list a next page: near the end Keystack asks for it once and puts its rows behind the
  others. A page that adds no row ends the list; a page that fails leaves one row that says so and tries again.
- `go`, `do` and `ask` (Bloodcast words) are not run by Keystack yet: `ext test`, install and the launcher
  refuse them with their line and word.
- One run asks sites at most 32 times; `ago` counts from the launcher's clock.
- Keystack waits 120 ms after a key before it asks, keeps the old rows until the new ones are there, and drops
  a run when a newer key comes.

## What the person chose

`{filter:NAME}` is the choice of a `[[filters]]` menu, `{setting:NAME}` a setting that is no password. Both are
encoded in an address (`fetch`, `also`, `open`) and in a form `body` (`name=value&…`), escaped in a JSON `body`, and one
value in a `when` condition, whatever is in it; any other line gets the text as it is. `{typed}` and the values of an answer
are written into a `body` the same way; `{typed|encode}` in a form `body` is encoded once.
Only at the start of an address a setting of type `site` is the address itself:

```text
fetch {setting:server}/api/issues?state={filter:state}
```

The description has `internet = ["{server}"]` then (docs/PLUGINS.md). `ext test` uses the first option, the
defaults and `https://example.org`.

## A token

Name the password in a header; the recipe never sees it, the site does:

```text
fetch https://api.github.com/issues?filter=assigned
header Authorization: Bearer {secret:token}
failed 401 Add your GitHub token in this extension's settings
```

The description needs `secrets = true` and a `[[settings]]` password named `token` with `sites`.

## Testing

`fixtures.json` holds, for each block, what was typed, the answers the sites give, in the order the
recipe asks, and the rows you expect:

```json
{"search": {"typed": "serde",
            "answers": [{"status": 200, "body": {"crates": [{"name": "serde", "downloads": 412345678}]}}],
            "expect": ["serde"]}}
```

`keystack ext test` reports each mistake with its line and word, for example
`recipe.txt: Line 2, "fetc": is no word of a recipe`, and names a request that has no answer in the fixtures.

Examples: [plugins/recipe-crates](../plugins/recipe-crates) (a site), [plugins/recipe-github-issues](../plugins/recipe-github-issues)
(a list with a token), [plugins/recipe-units](../plugins/recipe-units) (no internet). The words are listed in
`libs/recipe/package.blood`; they follow Bloodcast 0.1.5 (MIT).
