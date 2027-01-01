# AI providers, saved chats and command review

- Set the default assistant in Settings. In a new Ask AI chat press Cmd M
  (Ctrl M on Linux or Windows) before sending to choose a different one.
  Pi is suggested first when detected. Type `provider/model#high` for a
  specific Pi model and thinking level. Pick No tools for untrusted input.
  Other ACP agents may use tools without asking in Keystack. Enter
  `codex:model#level`, `claude:model` or `opencode-acp:model` for
  advertised ACP model and thinking values. The adapter must confirm them
  before the prompt is sent.
- For a local model, enter `http://127.0.0.1:11434/model-name` in that
  picker. For an HTTPS server first run `keystack ai-key api.example.com`
  in a terminal, replacing the host. Enter the key **only** at the hidden
  prompt. Repeat to update it. Use the system keychain to remove it.
  Linux requires libsecret and a running Secret Service. Enter
  `https://api.example.com/model-name` in the picker. Only a direct
  public DNS host on the standard HTTPS port is supported. Both requests
  use /v1/chat/completions. No credentials in URLs or redirects.
- An AI command remembers an explicitly chosen assistant and model for
  that command. A previously approved destination can receive the next
  selection immediately. A changed or unknown OpenCode default needs a
  fresh confirmation. When a destination needs confirmation, press
  Cmd M to choose, then Cmd Return to send. On a finished answer, Cmd M
  lets you send the same command to another destination. Cmd Return on a
  completed answer replaces the selection, Cmd Shift Return inserts below
  it, Cmd Shift C copies, Tab continues. Linux copies when it cannot verify
  the destination. Esc stops a live answer.
- Save a finished conversation with Cmd S. Start a new chat with Cmd N,
  then Cmd Shift J for History. Search questions, answers or recent Pi
  titles. Return opens the transcript without sending anything. Delete or
  Cmd Backspace on a saved chat asks to delete it. Cmd Shift Backspace asks
  to delete all saved chats, including hidden matches. Confirm with Cmd
  Return or cancel with Esc. Cmd Z restores the last deletion while History
  stays open. These commands never delete Pi's own sessions. Saved text
  is local, not encrypted by Keystack. No separate attachment bytes are
  saved, but answers can quote the input. Pi resumes its verified session
  with tools off. Direct connections include saved turns on the next send.
  Other agents open the saved transcript and start fresh on the next send.
- Type a full path in a new chat and press Cmd Shift F to attach a text file
  (TXT, MD, CSV or TSV, 64 KiB) or a Pi screenshot (PNG, 2 MiB). Backspace
  detaches the chip. Cmd Shift C on an empty chat attaches a text clip.

## Offscreen demo flow (no provider or user profile)

Run from the repository on a Mac after an unsigned debug build. Synthetic
states exercise the actual view. The keyboard and fake Pi process flows
are in `ai_commands_tests.blood` and `agent_panel_tests.blood`.

```sh
out=".build/proof/ai-providers"
mkdir -p "$out" "$out/demo-home"
for state in ai-assistants ai-send ai-send-default ai-compare ai-attached ai-local ai-history ai-history-delete ai-history-clear ai-history-undo ai-adapter ai-remote ai-saved; do
  HOME="$out/demo-home" SWITCHBLADE_HOME="$out/demo-home" \
    ./.build/switchblade --demo --headless-mode "$state" --headless-render "$out/$state.png" || exit 1
done
```
