// The questions of an agent on PING (the MCP server of a thinG OS board), for the plugin of OpenCode (server.js) and the
// hook of Claude Code (claude-hook.js).
import { randomUUID } from "node:crypto";

const SECS = 3600; // PING waits for one hour at most; the question in the chat stays
const MAX = { question: 200, option: 24, title: 40, options: 6 }; // what the screen of the board can show
const VERSION = "2025-11-25";

const count = (s) => [...s].length;
const cut = (s, n) => (count(s) <= n ? s : `${[...s].slice(0, n - 1).join("").trimEnd()}…`);
const clean = (s) => String(s ?? "").replace(/\s+/g, " ").trim();

// Not the client of the MCP SDK: it counts its requests (1, 2, ...), and PING takes a question back at once only by an id
// that no other client has. PING keeps no session, so one POST is the whole call.
const post = (server, body, signal) =>
  fetch(server.url, {
    method: "POST",
    headers: {
      "content-type": "application/json",
      accept: "application/json, text/event-stream",
      "mcp-protocol-version": VERSION,
      "user-agent": server.agent,
      ...server.headers,
    },
    body: JSON.stringify({ jsonrpc: "2.0", ...body }),
    signal,
  });

/** Takes the question with this id from the board; the reason shows on it. */
export const takeBack = (server, id, reason) =>
  post(server, { method: "notifications/cancelled", params: { requestId: id, reason } });

/** One tool call; the text of its result. A stream has comments, then one message. */
async function call(server, id, name, args, signal) {
  const back = () => void takeBack(server, id, signal.reason).catch(() => {});
  signal?.throwIfAborted();
  // (the request itself is not aborted: PING ends it when it gets the notification)
  signal?.addEventListener("abort", back, { once: true });
  try {
    const response = await post(server, { id, method: "tools/call", params: { name, arguments: args } }, AbortSignal.timeout((SECS + 60) * 1000));
    const text = await response.text();
    if (!response.ok) throw new Error(`PING answered ${response.status}`);
    const data = text.split("\n").filter((line) => line.startsWith("data: ")).map((line) => line.slice(6)).join("\n");
    const { result, error } = JSON.parse(data || text);
    if (error || result.isError) throw new Error(error?.message ?? result.content[0].text);
    return result.content[0].text;
  } finally {
    signal?.removeEventListener("abort", back);
  }
}

/** The short options for the board, or null when the board cannot ask this question. */
export function boardOptions(question) {
  const labels = question.options ?? [];
  if (question.multiple || labels.length < 2 || labels.length > MAX.options) return null;
  const short = labels.map((label) => cut(clean(label), MAX.option));
  return short.every(Boolean) && new Set(short).size === short.length ? short : null;
}

/**
 * Shows the questions ({text, options: [label], multiple}) on the board, one after the other. The result is the chosen
 * labels, or null: no answer on the board, or the board cannot ask one of them (then it only tells that they wait in the
 * chat). An abort of the signal takes the question away; its reason shows on the board. The id is for takeBack().
 */
export async function askBoard(server, title, questions, signal, id = randomUUID()) {
  const options = questions.map(boardOptions);
  const head = cut(clean(title), MAX.title) || undefined;
  if (options.includes(null)) {
    await call(server, id, "notify", { title: head, text: cut(`${clean(questions[0].text)} (answer in the chat)`, MAX.question) });
    if (signal?.aborted) await takeBack(server, id, signal.reason);
    signal?.addEventListener("abort", () => void takeBack(server, id, signal.reason).catch(() => {}), { once: true });
    return null;
  }
  const answers = [];
  for (const [i, question] of questions.entries()) {
    const text = await call(
      server,
      id,
      "ask",
      { title: head, question: cut(clean(question.text), MAX.question), options: options[i], timeout_s: SECS },
      signal,
    );
    const at = options[i].indexOf(/^The user chose: (.*)$/s.exec(text)?.[1]);
    if (at < 0) return null;
    answers.push(question.options[at]);
  }
  return answers;
}
