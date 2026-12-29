# ping-questions

A question of your coding agent shows in the chat and on [PING](../../ping/README.md) at the same time. Answer where you
are: the first answer counts, and the question goes from the other place. It needs Node 20 or newer, PING connected to the
agent (**Connect agents** on the page of the board), and no packages.

**OpenCode** (also OpenChamber): add the folder to `~/.config/opencode/opencode.json`:

```json
{ "plugins": ["/path/to/thinG-OS-apps/plugins/ping-questions"] }
```

**Claude Code:** add the two hooks to `~/.claude/settings.json`:

```json
{
  "hooks": {
    "PermissionRequest": [{ "matcher": "AskUserQuestion", "hooks": [
      { "type": "command", "command": "node /path/to/thinG-OS-apps/plugins/ping-questions/claude-hook.js", "timeout": 3700 }] }],
    "PostToolUse": [{ "matcher": "AskUserQuestion", "hooks": [
      { "type": "command", "command": "node /path/to/thinG-OS-apps/plugins/ping-questions/claude-hook.js", "timeout": 15 }] }]
  }
}
```

- The server must have the name `ping` in the config of the agent. Another name: `{ "package": "...", "options": { "server":
  "<name>" } }` in OpenCode, or an argument after `claude-hook.js`.
- A question that does not fit on the board (more than 6 options, several choices, or a text to type) only gives a notice
  that it waits in the chat.
- The board waits for one hour. When it is off or away, nothing changes in the chat.
- Requests for a permission (to run a command, to change a file) do not go to the board.

The test, with a fake PING: `node --test`.
