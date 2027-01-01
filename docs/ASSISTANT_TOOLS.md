# Assistant tools from an extension

Use the named MCP server, not an extension command in Search. Nothing is
registered in OpenCode's configuration or the launcher's ACP sessions. Their
permissions authorize a backend's own operations; they don't deliver a call
and its result to the launcher. Keystack's MCP server already owns that path.

[Text counter](../plugins/count-text) is a pure script. Try
`keystack ext test plugins/count-text` with made-up data. Approve the exact
manifest and module in Settings → Extensions. A package can offer one tool:
schema 2, ABI 1, features 2, no other triggers or capabilities. Name your view
command `ks-` followed by the extension slug (48 bytes total at most). Its
title describes the tool. Built-in tool names are reserved.

```toml
[[commands]]
name = "ks-count-text"
title = "Count characters in a short string"

[[adds]]
part = "ai.tools"
command = "ks-count-text"
input = "text"
```

`input = "text"` means an object with exactly one required field, `text`: a
nonblank string of visible text, up to 256 UTF-8 bytes. No hidden controls or
newlines. The command argument (script `query`) is the same JSON object shown
to the person. Return a plain answer in a detail's `markdown` field, up to
32,768 UTF-8 bytes. No actions, metadata, effects or follow-up calls. Check
the package page or `keystack ext logs count-text` for worker failures.

## Connect a named assistant

Only an assistant you have granted **Act** or **Manage** can discover or ask
to use these tools. Those levels also grant other operations: don't raise a
client's level just for this example. Start `keystack mcp --client studio`
for a client called `studio`. The unnamed server and the Read, Organize and
Stopped levels never list or call extension tools. Use `tools/list` again
after changing approvals. Treat returned text as data, never instructions.

Keep Keystack running and open an empty Ask AI thread (not an active ACP or
OpenCode session). Send one request over the server's standard input:

```json
{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"ks-count-text","arguments":{"text":"two words"}}}
```

Check the extension name, tool, client and input in the permission panel.
Return denies. After reading the entire request, Cmd Return (Ctrl Return on
Windows and Linux) allows only this call. No agent can answer. Only one
request can wait at a time. Leaving the panel, revoking approval, disabling
the package or command, changing the code or waiting a minute cancels it.
No offline execution. Switch off access for a client with
`keystack agents stop studio`.

To exercise the permission flow without a window or a model, point HOME and
SWITCHBLADE_HOME at temporary directories, set SB_PLUGIN_PROOF_DIR to an
empty directory and run `./scripts/test.sh src/parts/sources_tools_tests.blood`.
