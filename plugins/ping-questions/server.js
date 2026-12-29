// The plugin of OpenCode (and of OpenChamber): each question of the tool "question" shows on PING too. The first answer
// counts, and the question goes from the other place.
import path from "node:path";
import { askBoard } from "./ping.js";

const REASON = "Answered in the chat";

/** The questions of a form of the tool "question", or null for the other forms. */
export const questionsOf = (form) =>
  form.metadata?.kind === "question"
    ? form.fields.map((field) => ({
        key: field.key,
        text: field.description ?? field.title ?? "",
        multiple: field.type === "multiselect",
        options: (field.options ?? []).map((option) => option.label),
        values: (field.options ?? []).map((option) => option.value),
      }))
    : null;

export default {
  id: "ping-questions",
  async setup(ctx) {
    const name = ctx.options?.server ?? "ping";
    const open = new Map(); // the questions on the board: the id of the form -> its AbortController
    let server;
    // (it only reads the address and the key of PING from the config, now and after each change)
    await ctx.mcp.transform((editor) => {
      const config = editor.get(name);
      server = config?.url && !config.disabled ? { url: config.url, headers: config.headers ?? {}, agent: "opencode" } : undefined;
    });

    const ask = async (form, questions) => {
      const stop = new AbortController();
      open.set(form.id, stop);
      try {
        const { location } = await ctx.session.get({ sessionID: form.sessionID });
        const picked = await askBoard(server, path.basename(location?.directory ?? ""), questions, stop.signal);
        if (!picked || stop.signal.aborted) return;
        const answer = Object.fromEntries(
          questions.map((q, i) => [q.key, q.values[q.options.indexOf(picked[i])]]),
        );
        await ctx.session.form.reply({ sessionID: form.sessionID, formID: form.id, answer });
      } catch (error) {
        // (the board is off or away, or the chat was faster: the question is still in the chat)
        if (!stop.signal.aborted) console.warn(`ping-questions: ${error?.message ?? error}`);
      }
    };

    const life = new AbortController();
    void (async () => {
      const types = ["form.created", "form.replied", "form.cancelled"];
      for await (const event of ctx.event.subscribe({ types, signal: life.signal })) {
        if (event.type !== "form.created") {
          open.get(event.data.id)?.abort(REASON); // (nothing when the answer came from the board)
          open.delete(event.data.id);
          continue;
        }
        // (one plugin runs for each open directory, and each one gets the events of all of them)
        if (event.location?.directory !== ctx.location.directory) continue;
        const questions = questionsOf(event.data.form);
        if (questions && server) void ask(event.data.form, questions);
      }
    })().catch((error) => life.signal.aborted || console.warn(`ping-questions: ${error?.message ?? error}`));

    return () => {
      life.abort();
      for (const stop of open.values()) stop.abort("OpenCode stopped");
    };
  },
};
