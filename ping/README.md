# PING

Your coding agents can reach you, for thinG OS (the round boards: `am175` and `f318`). The board is an MCP server on
your network: Claude Code, OpenCode or any other MCP client shows you a short message, or asks you a question and waits
for your answer. It works while another app is open and with the screen off.

## The tools

| Tool | What it does |
|---|---|
| `notify(text, title?, urgent?)` | Wakes the screen and shows a message. It returns at once. |
| `ask(question, options?, title?, timeout_s?, urgent?)` | Opens PING with the question and waits for the choice: 2 to 6 options (default YES and NO), 120 s by default, one hour at most. With no answer in time the agent is told so: that is not a yes and not a no. |

The texts have at most 200 characters, a title 40, an option 24. Each one has a sound and vibrates. In DO NOT DISTURB a
message goes only into the list, and a question still opens, with no sound. Nothing covers a game. An urgent one ignores
both. An app can send at most 30 notices in an hour; over that the agent hears that the board refused it.

The client can take a question or a message back (`notifications/cancelled` with a request id that is a text). The notice
of a question that is answered or taken back leaves the list after 10 s; one with no answer in time stays.

## Connect an agent

Open the page of the board on your computer: APPS, then **Connect agents** at PING. The board asks you on its screen if
the page may have the key; tap GIVE. The page then shows the commands for Claude Code and OpenCode and the JSON for the
other clients. The companion app for the iPhone has the same page. With no computer page: open PING on the board, SHOW KEY,
and type the address and the key by hand:

```
claude mcp add --transport http --scope user ping http://<board>/x/ping --header "Authorization: Bearer <key>"
opencode mcp add ping --global --url http://<board>/x/ping --header "Authorization=Bearer <key>"
```

## The questions of the chat on the board too

With the package [`ping-questions`](../plugins/ping-questions/README.md) each question that OpenCode or Claude Code asks you
in the chat shows on PING at the same time. You answer in one of the two places, and the question goes from the other one.

The skill [using-ping](../skills/using-ping/SKILL.md) tells an agent when to call you and how. Install it with
`npx skills add RedLicorice/thinG-OS-apps`, or copy its folder into `~/.claude/skills/` (Claude Code and OpenCode read it).

NEW KEY makes another key: the old one stops at once. SETUP > NOTIFICATIONS > PING SERVICE stops the server.

## On the board

- **A question:** two options are two buttons. More options are a list: turn the knob or tap to pick one, then tap
  it again (or press the wheel, on a board with a switch in it). The ring shows the time that is left. Up to 3
  questions can wait, the oldest first.
- **The messages:** turn the knob or swipe through the last 8, with your answers. The first card is CONNECT.

## The code

| File | What it is |
|---|---|
| `ping_mcp.c` | The MCP protocol with no board code (its test: `tests/unit/test_ping_mcp.c`). It speaks the revision 2026-07-28 (no session) and the older ones from 2025-03-26. |
| `ping_watch.c` | The background part: it takes the web requests (`tfn/web.h`) and puts the questions into the shared block. |
| `ping_box.h` | The memory that the two parts share. |
| `app_ping.c` | The screens. |

The test of all of it with a fake client: `python simulator/test_web.py`.

PING needs a firmware with the web requests of an app (ABI rev 45 or newer). The network is plain HTTP, as all pages of the
board: use it on a network that you trust.
