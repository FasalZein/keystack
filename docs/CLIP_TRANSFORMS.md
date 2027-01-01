# Paste as a custom format

[Quotation](../plugins/quote-clip) puts quotation marks around a single text
clip. Run `keystack ext test plugins/quote-clip` for an offline check with
made-up input. Install and approve the exact manifest and module in Settings →
Extensions. In Clipboard history open Actions (Cmd K, or Ctrl K), search for
**Paste as Quotation** and press Return. The command follows the built-in ones. Packages appear
in registry order (source, then sorted directory within local sources).
Disable its command or package, or revoke approval to remove it.

Use schema 2, ABI 1, features 2. Declare exactly one view command in a script
or WebAssembly package, no other parts or capabilities, then:

```toml
[[adds]]
part = "clipboard.transforms"
command = "quote"
```

The command title names the format. The argument (script `query`) is exactly
the chosen text, up to 32,768 UTF-8 bytes. No HTML, image, OCR, source app,
search, selection or current pasteboard. History excludes concealed clips;
secret detection and ignored apps and patterns still apply. Return a detail
with only a nonempty `markdown` string up to 32,768 UTF-8 bytes. This field is
**plain text** here: no Markdown rendering. No side effects. The host uses the
same paste and copy fallback as its own transforms. A changed clip, disabled
command or changed approval cancels the turn. A failed or late (over one
second) reply leaves the built-ins available. Check the extension page or
`keystack ext logs quote-clip` for a reason, never the text.

To inspect the keyboard flow without a window, use temporary HOME and
SWITCHBLADE_HOME directories, set SB_PLUGIN_PROOF_DIR to an empty directory,
and run `./scripts/test.sh src/parts/sources_transform_tests.blood`. The demo
frames omit the synthetic clip; the paste goes to a simulated clipboard.
