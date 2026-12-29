---
name: using-ping
description: Use when a long task ends while the user may be away from the keyboard, when work is blocked on a decision or an action of the user, when the user asks to be pinged, called or told on the knob, the watch or the board, or when the ping MCP server (notify, ask) fails or refuses a message.
---

# Using PING

PING is an MCP server on a small round device (thinG OS) on the desk of the user. It gets the attention of the user when
they do not look at the chat. The chat stays the place for the details.

## Which tool

| Situation | Do |
|---|---|
| A task of more than some minutes ended, or it failed | `notify` |
| A question with 2 to 6 short options, and you have a question tool (`question`, `AskUserQuestion`) | that tool, not `ask`: with `ping-questions` installed it shows in the chat and on PING, and the user answers in either |
| The same, with no question tool, or `ping-questions` is not installed | write it in the chat, then `ask` |
| Blocked, but the user must read, type or log in | write it in the chat, then `notify` that it waits there |
| The user wrote a moment ago, a small step, a choice that is easy to undo, or you are a subagent | nothing |

The order: write the details in the chat, call PING, end your turn. For a key or a password, tell the user in the chat
where to put it (for example `.env`): never into the chat.

## How to call

- Claude Code: the tools `mcp__ping__notify` and `mcp__ping__ask`.
- OpenCode with Code Mode: inside `execute`:

```js
return await tools.ping.ask({
  title: "shop-api",                                  // the project (40 characters)
  question: "Tests pass. Merge the login fix into main?",  // clear without the chat (200 characters)
  options: ["Merge", "Wait"],                         // 2 to 6, 24 characters each; default YES, NO
  timeout_s: 600                                      // 10 to 3600, default 120: the call blocks so long
})
```

`notify` takes `text` (200 characters), and `title` too. Write in the language of the user, the result first, in plain
text. The screen is in view of other people: no secrets and no private data.

Each call has a sound. `urgent: true` sounds also at night (DO NOT DISTURB) and comes over a game: only when waiting does
damage.

## What comes back

| Answer | Meaning |
|---|---|
| `The message is on the board of the user.` | Sent. It does not mean that the user read it. |
| `The user chose: X` | The decision. Go on. |
| `Cancelled` | The question was taken back: the answer is in the chat. |
| `No answer in N seconds` | Not a yes and not a no. Put the question into the chat, do other work or stop. Do not ask again on PING. |
| `The board refused the notice` | The user turned it off, or 30 in the last hour. Go on without PING. |
| `Other questions wait` | Three questions are open. Use the chat. |
| 401 | The key changed. The user opens `http://<board>/apps` > Connect agents, and taps GIVE on the board. No new try before that. |
| Timeout, no connection | The board is off or out of the WiFi. Go on without PING, and say so in the chat. |

After a timeout, try one time more at most. Never answer a question of the board yourself over its web page.
