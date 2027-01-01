# Add a snippet placeholder

[Sign-off](../plugins/signature) supplies a closing line. Test it with
`keystack ext test plugins/signature` and copy the folder to your extensions
directory. Reload extensions. In Settings → Extensions, review Sign-off and
approve that version. Use `{{keystack:signature/closing}}` in a snippet and
choose Paste or Copy from Root or Snippets.

The two names are the extension slug and a command name. Their spelling is
exact. Use one distinct extension placeholder per snippet, repeated at most
16 times. Repeats use the same value. Built-ins, named arguments and the
cursor marker still work. The special prefix `{{keystack:` reserves this
syntax; ordinary braces and other unknown placeholders are unchanged.

**Launcher only.** Keyword expansion cannot guarantee that the original
target is still focused when a worker finishes. Keystack leaves these
snippets out of global expansion and does not insert them into other
snippets. Use them directly. No worker runs for previews. A changed target,
loss of focus or another input cancels pending work. A failed or unavailable
placeholder stops the copy or paste instead of inserting partial text.

Use a dedicated features 2 package (schema 2, ABI 1) with one script or
WebAssembly command, no capabilities, and this declaration:

~~~toml
[[adds]]
part = "snippets.placeholders"
command = "closing"
~~~

The command gets an empty argument. No snippet text, other fields, clipboard,
selection, network, storage or effects. Return a detail with one nonblank
line of plain text in its markdown field (maximum 256 UTF-8 bytes), without
actions. This is text, not another template. Results over one second are
rejected. Check the package page or extension log for a failure reason.
Turn off the command or package, or revoke approval, to stop fills. Remove
the marker from a snippet to use ordinary keyword expansion again.
