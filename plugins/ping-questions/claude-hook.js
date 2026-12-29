// The hook of Claude Code: each question of the tool AskUserQuestion shows on PING too. Two events call it:
// - PermissionRequest: Claude Code shows the question in the terminal and runs this at the same time. An answer on the
//   board goes to stdout, and the question in the terminal closes. Escape in the terminal stops this with SIGTERM.
// - PostToolUse: the question has its answer. After an answer in the terminal the first process still waits, so this one
//   takes the question from the board.
import { readFile } from "node:fs/promises";
import { homedir } from "node:os";
import path from "node:path";
import { text } from "node:stream/consumers";
import { askBoard, takeBack } from "./ping.js";

async function main() {
  const input = JSON.parse(await text(process.stdin));
  const config = JSON.parse(await readFile(path.join(process.env.CLAUDE_CONFIG_DIR ?? homedir(), ".claude.json"), "utf8"));
  const ping = config.mcpServers?.[process.argv[2] ?? "ping"];
  if (!ping?.url) return;
  const server = { url: ping.url, headers: ping.headers ?? {}, agent: "claude-code" };
  const id = `claude-${input.session_id}`; // (a session asks one question at a time)
  if (input.hook_event_name === "PostToolUse") {
    await takeBack(server, id, "Answered in the chat");
    return;
  }
  const stop = new AbortController();
  process.once("SIGTERM", () => stop.abort("Closed in the chat"));
  const { questions } = input.tool_input;
  const picked = await askBoard(
    server,
    path.basename(input.cwd ?? ""),
    questions.map((q) => ({ text: q.question, multiple: q.multiSelect, options: q.options.map((option) => option.label) })),
    stop.signal,
    id,
  );
  if (!picked || stop.signal.aborted) return;
  const answers = Object.fromEntries(questions.map((q, i) => [q.question, picked[i]]));
  const decision = { behavior: "allow", updatedInput: { ...input.tool_input, answers } };
  process.stdout.write(JSON.stringify({ hookSpecificOutput: { hookEventName: "PermissionRequest", decision } }));
}

// (the board is off or away: no output, and the question is still in the terminal)
main().catch((error) => console.error(`ping-questions: ${error?.message ?? error}`));
