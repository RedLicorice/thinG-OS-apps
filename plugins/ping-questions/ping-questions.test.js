// The test of the plugin and of the hook with a fake PING: node --test
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { once } from "node:events";
import { mkdtemp, rm, writeFile } from "node:fs/promises";
import http from "node:http";
import os from "node:os";
import path from "node:path";
import { after, before, beforeEach, test } from "node:test";
import { askBoard, boardOptions } from "./ping.js";
import plugin from "./server.js";

const calls = []; // the tool calls and the notifications that PING got
let asked = () => {}; // (answer) for each ask that waits
let ping, url;

before(async () => {
  ping = http.createServer(async (req, res) => {
    let body = "";
    for await (const part of req) body += part;
    const { id, method, params } = JSON.parse(body);
    calls.push({ method, ...params, id, key: req.headers.authorization });
    if (!id) return res.writeHead(202).end();
    const send = (text, isError = false) =>
      res.end(`data: ${JSON.stringify({ jsonrpc: "2.0", id, result: { content: [{ type: "text", text }], isError } })}\n\n`);
    if (params.name === "notify") return send("The message is on the board of the user.");
    res.writeHead(200, { "content-type": "text/event-stream" });
    res.write(":\n\n");
    waiting.set(id, send);
    asked(params.arguments, send);
  });
  ping.listen(0, "127.0.0.1");
  await once(ping, "listening");
  url = `http://127.0.0.1:${ping.address().port}/x/ping`;
});
const waiting = new Map();
after(() => ping.close());
beforeEach(() => {
  calls.length = 0;
  asked = () => {};
});
const server = () => ({ url, headers: { Authorization: "Bearer K" }, agent: "test" });
const until = async (ok) => {
  for (let i = 0; i < 100 && !ok(); i++) await new Promise((r) => setTimeout(r, 20));
  assert.ok(ok(), String(ok));
};

test("the options that the board can show", () => {
  assert.deepEqual(boardOptions({ options: ["A", " B  b "] }), ["A", "B b"]);
  assert.equal(boardOptions({ options: ["one"] }), null);
  assert.equal(boardOptions({ options: ["A", "B"], multiple: true }), null);
  assert.equal(boardOptions({ options: [..."1234567"] }), null);
  const same = "The same first letters of a text";
  assert.equal(boardOptions({ options: [`${same} 1`, `${same} 2`] }), null);
  const [long] = boardOptions({ options: ["Unisci il ramo nel principale (Recommended)", "No"] });
  assert.equal([...long].length <= 24 && long.endsWith("…"), true);
});

test("a choice on the board gives the whole label, one question after the other", async () => {
  const long = "Unisci il ramo nel principale (Recommended)";
  asked = ({ options }, send) => send(`The user chose: ${options[0]}`);
  const got = await askBoard(server(), "x", [{ text: "q".repeat(300), options: [long, "No"] }, { text: "2", options: ["C", "D"] }]);
  assert.deepEqual(got, [long, "C"]);
  assert.equal(calls[0].arguments.question.length, 200);
  assert.equal(calls[0].key, "Bearer K");
});

test("a question that the board cannot ask: only a notice", async () => {
  assert.equal(await askBoard(server(), "x", [{ text: "Name?", options: [] }]), null);
  assert.deepEqual(calls.map((c) => c.name), ["notify"]);
  const stop = new AbortController(); // (it goes from the board when the chat has the answer)
  await askBoard(server(), "x", [{ text: "Name?", options: [] }], stop.signal);
  stop.abort("Answered in the chat");
  await until(() => calls.length === 3);
  assert.equal(calls[2].requestId, calls[1].id);
});

async function hook(event) {
  const home = await mkdtemp(path.join(os.tmpdir(), "ping-"));
  await writeFile(path.join(home, ".claude.json"), JSON.stringify({ mcpServers: { ping: { type: "http", ...server() } } }));
  const child = spawn(process.execPath, [new URL("claude-hook.js", import.meta.url).pathname], {
    env: { ...process.env, CLAUDE_CONFIG_DIR: home },
    stdio: ["pipe", "pipe", "inherit"],
  });
  const questions = [{ question: "Merge?", header: "H", multiSelect: false, options: [{ label: "Yes" }, { label: "No" }] }];
  child.stdin.end(JSON.stringify({ session_id: "s1", cwd: "/w/shop", hook_event_name: event, tool_input: { questions } }));
  let out = "";
  child.stdout.on("data", (part) => (out += part));
  const end = once(child, "close").then(async () => (await rm(home, { recursive: true }), out && JSON.parse(out)));
  return { child, end, questions };
}

test("Claude Code: an answer on the board answers the question", async () => {
  asked = (_, send) => send("The user chose: No");
  const { end, questions } = await hook("PermissionRequest");
  const { decision } = (await end).hookSpecificOutput;
  assert.deepEqual(decision, { behavior: "allow", updatedInput: { questions, answers: { "Merge?": "No" } } });
  assert.equal(calls[0].id, "claude-s1");
  assert.equal(calls[0].arguments.title, "shop");
});

test("Claude Code: an answer in the terminal, or Escape, takes the question from the board", async () => {
  const first = await hook("PermissionRequest");
  await until(() => calls.length === 1);
  await (await hook("PostToolUse")).end;
  assert.equal(calls[1].method, "notifications/cancelled");
  assert.equal(calls[1].requestId, "claude-s1");
  first.child.kill("SIGTERM");
  await until(() => calls.length === 3);
  assert.equal(calls[2].reason, "Closed in the chat");
  waiting.get("claude-s1")("Cancelled");
  assert.equal(await first.end, "");
});

function fake() {
  const events = [];
  let wake = () => {};
  const replies = [];
  const ctx = {
    options: {},
    location: { directory: "/w/shop" },
    mcp: { transform: async (fn) => fn({ get: (n) => (n === "ping" ? { url, headers: { Authorization: "Bearer K" } } : undefined) }) },
    session: { get: async () => ({ location: { directory: "/w/shop" } }), form: { reply: async (r) => replies.push(r) } },
    event: {
      async *subscribe({ signal }) {
        signal.addEventListener("abort", () => wake());
        while (!signal.aborted) {
          while (events.length) yield events.shift();
          await new Promise((r) => (wake = r));
        }
      },
    },
  };
  return { ctx, replies, emit: (e) => (events.push(e), wake()) };
}
const created = (id, directory = "/w/shop", kind = "question") => ({
  type: "form.created",
  location: { directory },
  data: {
    form: {
      id,
      sessionID: "ses_1",
      title: "Questions",
      metadata: { kind },
      fields: [{ key: "q0", type: "string", title: "H", description: "Merge?", options: [{ value: "Yes", label: "Yes" }, { value: "No", label: "No" }] }],
    },
  },
});

test("OpenCode: an answer on the board answers the form", async () => {
  const f = fake();
  asked = (_, send) => send("The user chose: No");
  const stop = await plugin.setup(f.ctx);
  f.emit(created("frm_0", "/w/other")); // (the plugin of the other directory does it)
  f.emit(created("frm_1", "/w/shop", "secret")); // (no question)
  f.emit(created("frm_2"));
  await until(() => f.replies.length);
  assert.deepEqual(f.replies, [{ sessionID: "ses_1", formID: "frm_2", answer: { q0: "No" } }]);
  assert.equal(calls.length, 1);
  assert.equal(calls[0].arguments.title, "shop");
  stop();
});

test("OpenCode: an answer in the chat takes the question from the board", async () => {
  const f = fake();
  const stop = await plugin.setup(f.ctx);
  f.emit(created("frm_3"));
  await until(() => calls.length === 1);
  f.emit({ type: "form.replied", data: { id: "frm_3", sessionID: "ses_1", answer: { q0: "Yes" } } });
  await until(() => calls.length === 2);
  assert.equal(calls[1].method, "notifications/cancelled");
  assert.equal(calls[1].requestId, calls[0].id);
  assert.equal(calls[1].reason, "Answered in the chat");
  waiting.get(calls[0].id)("Cancelled");
  await new Promise((r) => setTimeout(r, 50));
  assert.equal(f.replies.length, 0);
  stop();
});
