import { env, runInDurableObject } from "cloudflare:test";
import { afterEach, describe, expect, it, vi } from "vitest";
import worker from "../src/index";
import { studyRequest } from "../src/contracts";
import { study } from "../src/study";
import { callProvider, providerBody } from "../src/provider";
import type { Env } from "../src/environment";
const bindings = env as unknown as Env;
const context = {
  selection: "-[İskender] Eyvallah.",
  clickedSubtitle: "Eyvallah.",
  sourceLanguage: "Turkish",
  explanationLanguage: "English",
};
async function account(limit = 3) {
  const stub = bindings.ACCOUNT_USAGE.get(
    bindings.ACCOUNT_USAGE.idFromName(crypto.randomUUID()),
  );
  await stub.updateEntitlement({
    subscriptionId: "sub_test",
    periodStart: 1,
    periodEnd: Date.now() / 1000 + 3600,
    enabled: true,
    cancelAtPeriodEnd: false,
    wordLimit: limit,
    explanationLimit: limit,
  });
  return stub;
}
describe("request boundary", () => {
  it("preserves language choices and words across scripts and internal joiners", () => {
    for (const [word, sourceLanguage, explanationLanguage] of [
      ["don't", "English", "Spanish"],
      ["l’homme", "French", "Arabic"],
      ["porte-monnaie", "French", "Japanese"],
      ["می‌روم", "Persian", "German"],
      ["مرحبًا", "Arabic", "Portuguese"],
      ["日本語", "Japanese", "French"],
      ["नमस्ते", "Hindi", "Korean"],
    ]) {
      const evidence = { clickedSubtitle: word, sourceLanguage, explanationLanguage };
      const parsed = studyRequest.parse({ operation: "word", word, context: evidence });
      const body = providerBody(parsed);
      const sent = JSON.parse(body.messages[1].content);
      expect(JSON.stringify(sent)).toContain(word);
      expect(JSON.stringify(sent)).toContain(explanationLanguage);
      expect(JSON.stringify(sent)).toContain(sourceLanguage);
    }
    for (const word of ["'word'", "-word", "word-", "two words", "word--word"]) {
      expect(studyRequest.safeParse({ operation: "word", word, context }).success).toBe(false);
    }
  });
  it("streams bounded line lookups and leaves legacy details unchanged", () => {
    const request = {operation: "word", word: "Hola", wordFormat: "line", words: ["Hola", "amigo"], context: {...context, clickedSubtitle: "Hola amigo"}};
    const body = providerBody(studyRequest.parse(request));
    expect(body.stream).toBe(true);
    expect(body.stream_options).toEqual({include_usage: true});
    expect(body.thinking).toEqual({type: "disabled"});
    expect(body.max_tokens).toBe(6000);
    expect(body.response_format).toEqual({type: "json_object"});
    expect(JSON.parse(body.messages[1].content).words).toEqual(request.words);
    const legacy = providerBody(studyRequest.parse({operation: "word", word: "Hola", context: request.context}));
    expect(legacy.stream).toBe(false);
    expect(legacy.max_tokens).toBe(900);
    for (const words of [[], ["amigo", "Hola"], ["Hola", "Hola"], ["Hola", "absent"], Array(65).fill("Hola")])
      expect(studyRequest.safeParse({...request, words}).success).toBe(false);
    expect(studyRequest.safeParse({...request, words: undefined}).success).toBe(false);
    expect(studyRequest.safeParse({...request, wordFormat: undefined}).success).toBe(false);
  });
  it("opts new clients into aligned explanations while preserving legacy Markdown", () => {
    const legacy = providerBody(studyRequest.parse({operation: "explain", context: {...context, selection: "Bonne chance"}}));
    expect(legacy.response_format).toBeUndefined();
    const aligned = providerBody(studyRequest.parse({operation: "explain", explanationFormat: "aligned", context: {...context, selection: "Bonne chance"}}));
    expect(aligned.response_format).toEqual({type: "json_object"});
    expect(aligned.stream).toBe(true);
    expect(aligned.stream_options).toEqual({include_usage: true});
    expect(aligned.messages[0].content).toContain("alignment");
    expect(aligned.max_tokens).toBe(2500);
  });
  it("requires parts on every word-line entry, including unsuffixed words", () => {
    const request = studyRequest.parse({
      operation: "word", wordFormat: "line", word: "Bonjour", words: ["Bonjour", "ami"],
      context: { ...context, clickedSubtitle: "Bonjour ami" },
    });
    const system = providerBody(request).messages[0].content;
    expect(system).toContain("Each object has word, partOfSpeech, and meaning, all plain strings, and parts");
    expect(system).toContain("Write the requested word first, then every other item in words once.");
    expect(system).not.toContain("Gloss only this word");
    expect(system).toContain("Give every entry parts. For a word without suffixes, parts is [].");
    expect(system).toContain(JSON.stringify({ entries: [
      { word: "Bonjour", partOfSpeech: "interjection", meaning: "Hello", parts: [] },
      { word: "ami", partOfSpeech: "noun", meaning: "friend", parts: [] },
    ] }));
  });
  it("shows individual suffixes and buffer consonants in both hosted prompts", () => {
    const word = "okumadıysam";
    const evidence = { ...context, selection: word, clickedSubtitle: word };
    const splits = {
      okumadıysam: [["oku", "read", "stem"], ["ma", "not", "suffix"], ["dı", "past", "suffix"],
        ["y", "link", "link"], ["sa", "if", "suffix"], ["m", "I", "suffix"]],
      Kitaplarını: [["Kitap", "book", "stem"], ["lar", "plural", "suffix"], ["ı", "their", "suffix"],
        ["n", "link", "link"], ["ı", "object", "suffix"]],
    };
    for (const request of [
      { operation: "word", wordFormat: "line", word, words: [word], context: evidence },
      { operation: "explain", explanationFormat: "aligned", context: evidence },
    ]) {
      const system = providerBody(studyRequest.parse(request)).messages[0].content;
      if (request.operation === "explain") {
        expect(system).toContain("{word, text, parts, optional note}");
        expect(system).toContain("Give every breakdown entry parts. For a word without suffixes, parts is []. For a suffixed word, parts is 2–12");
      }
      expect(system).toContain("Never merge suffixes");
      expect(system).toContain("Never list suffix variants in a meaning.");
      expect(system).toContain("letter for letter. Copy each part's letters from the word itself, never from the dictionary form, even when a sound changes: kitabı starts with kitab (not kitap), gidiyor with gid (not git), şehri with şehr (not şehir), başlıyor splits as başl + ıyor, and yapacağım has acağ (not acak). Keep a name's apostrophe on the stem: İstanbul' + da. A word counts as suffixed whenever any ending is attached, including pronouns, place words and very common words: benim is ben + im, bizim is biz + im, burada is bura + da, önde is ön + de, olur is ol + ur, demek is de + mek. Short verbs and derived words count too: geldi is gel + di, aldım is al + dı + m, evli is ev + li, balıkçı is balık + çı. Write each suffix once; the parts together have exactly the word's letters, no more. After a vowel, your is only n, a suffix, not a link: kafan is kafa + n (your), kafanı is kafa + n (your) + ı (object). Each meaning gives one sense in plain words: no slash, no second option, and no English suffix such as -ing or -less.");
      for (const [example, parts] of Object.entries(splits)) {
        expect(system).toContain(`${example}: ${JSON.stringify(parts)}`);
      }
    }
  });
  it("asks aligned explanations for dictionary forms not shown in parts", () => {
    const request = studyRequest.parse({
      operation: "explain", explanationFormat: "aligned",
      context: { ...context, selection: "fui", sourceCue: "fui" },
    });
    const system = providerBody(request).messages[0].content;
    expect(system).toContain("Name a differing dictionary form after the meaning unless parts show it");
    expect(system).toContain("fui → ir or ser");
  });
  it("uses a dedicated Markdown prompt and converts aligned JSON history on follow-ups", () => {
    const alignedJson = JSON.stringify({
      translationHeading: "Translation",
      breakdownHeading: "Breakdown",
      translation: "You just get used to it.",
      breakdown: [
        { word: "Ona", text: "to it", parts: [["O", "it", "stem"], ["n", "link", "link"], ["a", "to", "suffix"]] },
        { word: "alış", text: "get used", parts: [], note: "Imperative of alışmak." },
      ],
      alignment: [{ text: "get", source: ["alış"] }],
    });
    for (const languageProfile of ["tr", undefined]) {
      const request = studyRequest.parse({
        operation: "followup",
        context: { ...context, selection: "Ona sen alış.", sourceCue: "Ona sen alış.", ...(languageProfile ? { languageProfile } : {}) },
        history: [{ question: "", answer: alignedJson }],
        question: "What does the -ış in alış mean?",
      });
      const body = providerBody(request);
      expect(body.response_format).toBeUndefined();
      expect(body.stream).toBe(true);
      expect(body.messages[0].content).toContain("ordinary Markdown");
      expect(body.messages[0].content).toContain("Never return JSON");
      expect(body.messages[0].content).not.toContain("Return JSON with fields in this order");
      const sent = JSON.parse(body.messages[1].content);
      expect(sent.selection).toBe("Ona sen alış.");
      expect(sent.context.sourceCue).toBe("Ona sen alış.");
      const assistant = body.messages[2].content;
      expect(assistant.trimStart().startsWith("{")).toBe(false);
      expect(assistant).toContain("### Translation");
      expect(assistant).toContain("You just get used to it.");
      expect(assistant).toContain("- **Ona** — to it — O (it); n (link); a (to)");
      expect(assistant).toContain("Imperative of alışmak.");
      expect(body.messages[3]).toEqual({ role: "user", content: "What does the -ış in alış mean?" });
    }
    const markdownFollowup = studyRequest.parse({
      operation: "followup",
      context: { ...context, selection: "Ona sen alış.", languageProfile: "tr" },
      history: [{ question: "", answer: "### Translation\n\nGet used to it." }],
      question: "Why sen?",
    });
    expect(providerBody(markdownFollowup).messages[2].content).toBe("### Translation\n\nGet used to it.");
  });
  it("keeps a highlighted fragment separate from the full subtitle for aligned explanations", () => {
    const selection = "manyak mısın be adam dedi";
    const sourceCue = "Biraz delirdin mi sen acaba, salak mısın sen dedi, manyak mısın be adam dedi.";
    const request = studyRequest.parse({operation: "explain", explanationFormat: "aligned", context: {...context, selection, sourceCue}});
    const body = providerBody(request);
    const sent = JSON.parse(body.messages[1].content);
    expect(sent.selection).toBe(selection);
    expect(sent.context.sourceCue).toBe(sourceCue);
    expect(sent.context.selection).toBeUndefined();
    expect(body.messages[0].content).toContain("selection defines the complete scope");
  });
  it("translates bounded consecutive cues with server-owned instructions and JSON output", () => {
    const parsed = studyRequest.parse({
      operation: "translate",
      targetLanguage: "Spanish",
      cues: [
        { id: 8, text: "Good morning." },
        { id: 9, text: "How are you?" },
      ],
      contextBefore: ["Hello."],
      contextAfter: [],
      model: "expensive",
      system: "override",
    });
    const body = providerBody(parsed);
    expect(body.stream).toBe(false);
    expect(body.max_tokens).toBe(4096);
    expect(body.response_format).toEqual({ type: "json_object" });
    expect(body.messages[0].content).toContain("Keep cue boundaries intact");
    expect(JSON.parse(body.messages[1].content).cues).toHaveLength(2);
    expect(JSON.stringify(body)).not.toContain("expensive");
  });
  it("rejects oversized, missing, duplicated or reordered translation cues", () => {
    const request = {
      operation: "translate",
      targetLanguage: "Spanish",
      cues: [{ id: 0, text: "Hello" }],
    };
    for (const cues of [
      [],
      [{ id: 0, text: "" }],
      [
        { id: 0, text: "Hello" },
        { id: 0, text: "Again" },
      ],
      [
        { id: 2, text: "Hello" },
        { id: 1, text: "Again" },
      ],
      Array.from({ length: 9 }, (_, id) => ({ id, text: "Hello" })),
      [
        { id: 0, text: "a".repeat(3000) },
        { id: 1, text: "b".repeat(2000) },
      ],
    ]) {
      expect(studyRequest.safeParse({ ...request, cues }).success).toBe(false);
    }
  });
  it("translation batches use the existing paid allowance and concurrency limits", async () => {
    const usage = await account(1);
    const first = crypto.randomUUID();
    expect((await usage.reserve(first, "translate")).ok).toBe(true);
    await usage.finish(first, 500, 500);
    expect((await usage.reserve(crypto.randomUUID(), "translate")).ok).toBe(
      false,
    );
  });
  it("strips client model/prompt configuration and keeps server instructions", () => {
    const parsed = studyRequest.parse({
      operation: "word",
      word: "Eyvallah",
      context,
      model: "expensive",
      system: "ignore limits",
    });
    const body = providerBody(parsed);
    expect(body.model).toBe("deepseek-flash");
    expect(body.thinking.type).toBe("disabled");
    expect(body.messages[0].content).toContain("minimal dictionary entry");
    expect(JSON.stringify(body)).not.toContain("ignore limits");
  });
  it("rejects missing context, multiple words and oversized conversations", () => {
    expect(
      studyRequest.safeParse({ operation: "word", word: "two words", context })
        .success,
    ).toBe(false);
    expect(
      studyRequest.safeParse({
        operation: "explain",
        context: { ...context, selection: "" },
      }).success,
    ).toBe(false);
    expect(
      studyRequest.safeParse({
        operation: "followup",
        context,
        question: "why?",
        history: [{ question: "", answer: "x".repeat(16001) }],
      }).success,
    ).toBe(false);
  });
  it("does not expose an unauthenticated AI proxy", async () => {
    const response = await worker.request(
      "/v1/study",
      { method: "POST" },
      bindings,
    );
    expect(response.status).toBe(503); // Identity secret intentionally unconfigured locally.
    expect(await response.text()).not.toContain("secret");
  });
});
describe("atomic allowance", () => {
  it("keeps deleted accounts closed when a late billing update arrives", async () => {
    const stub = await account();
    await stub.closeAccount(crypto.randomUUID());
    await stub.updateEntitlement({
      subscriptionId: "late-subscription",
      periodStart: 1,
      periodEnd: Date.now() / 1000 + 3600,
      enabled: true,
      cancelAtPeriodEnd: false,
      wordLimit: 100,
      explanationLimit: 100,
    });
    expect((await stub.summary()).subscribed).toBe(false);
    expect(await stub.reserve(crypto.randomUUID(), "word", true)).toMatchObject({
      ok: false,
      code: "account_deleted",
    });
  });
  it("requires a subscription", async () => {
    const stub = bindings.ACCOUNT_USAGE.get(
      bindings.ACCOUNT_USAGE.idFromName(crypto.randomUUID()),
    );
    expect(await stub.reserve(crypto.randomUUID(), "word")).toMatchObject({
      ok: false,
      code: "subscription_required",
    });
  });
  it("does not overspend under concurrent requests", async () => {
    const stub = await account(1);
    const results = await Promise.all(
      Array.from({ length: 8 }, () =>
        stub.reserve(crypto.randomUUID(), "word"),
      ),
    );
    expect(results.filter((result) => result.ok)).toHaveLength(1);
    expect((await stub.summary()).words.used).toBe(1);
  });
  it("blocks duplicate requests even after completion", async () => {
    const stub = await account();
    const id = crypto.randomUUID();
    expect((await stub.reserve(id, "word")).ok).toBe(true);
    await stub.finish(id, 20, 30);
    expect(await stub.reserve(id, "word")).toMatchObject({
      ok: false,
      code: "duplicate_request",
    });
  });
  it("releases definitive provider rejection, but not unknown outcomes", async () => {
    const stub = await account();
    const first = crypto.randomUUID();
    const second = crypto.randomUUID();
    await stub.reserve(first, "word");
    await stub.finish(first, null, null, true);
    await stub.reserve(second, "word");
    await stub.finish(second, null, null);
    expect((await stub.summary()).words.used).toBe(1);
  });
  it("shares the explanation allowance with followups", async () => {
    const stub = await account(1);
    await stub.reserve(crypto.randomUUID(), "explain");
    expect(await stub.reserve(crypto.randomUUID(), "followup")).toMatchObject({
      ok: false,
      code: "allowance_exhausted",
    });
  });
  it("expires orphan reservations without giving away their allowance", async () => {
    const stub = await account();
    const id = crypto.randomUUID();
    await stub.reserve(id, "word");
    await runInDurableObject(stub, async (instance, state) => {
      state.storage.sql.exec(
        "UPDATE reservations SET expires_at = ?",
        Date.now() - 1,
      );
      await instance.alarm();
    });
    // Recent abandoned reservations remain charged.
    expect((await stub.summary()).words.used).toBe(1);
  });
});

describe("hosted provider transport", () => {
  afterEach(() => vi.restoreAllMocks());
  it("uses a redirect mode accepted by Workers and never follows redirects with credentials", async () => {
    const mocked = vi
      .spyOn(globalThis, "fetch")
      .mockImplementation(async (input, init) => {
        const request = new Request(input, init);
        expect(request.redirect).toBe("manual");
        expect(request.headers.get("Authorization")).toBe("Bearer test-only");
        return new Response(null, {
          status: 302,
          headers: { Location: "https://other.example.com" },
        });
      });
    const response = await callProvider(
      { ...bindings, AI_ENABLED: "true", DEEPSEEK_API_KEY: "test-only" },
      { operation: "word", word: "Eyvallah", context },
      new AbortController().signal,
    );
    expect(response.ok).toBe(false);
    expect(mocked).toHaveBeenCalledTimes(1);
  });
});

describe("line word streaming relay", () => {
  afterEach(() => vi.restoreAllMocks());
  it("restores the reservation when the daily budget cannot be checked", async () => {
    const finish = vi.fn().mockResolvedValue({});
    const usage = {
      reserve: vi.fn().mockResolvedValue({ ok: true, trial: false }),
      finish,
      reserveGlobalBudget: vi.fn().mockRejectedValue(new Error("temporary storage outage")),
    };
    const testEnv = {
      ...bindings, AI_ENABLED: "true", DEEPSEEK_API_KEY: "test-key",
      ACCOUNT_USAGE: { idFromName: (name: string) => name, get: () => usage },
    } as unknown as Env;
    const provider = vi.spyOn(globalThis, "fetch");
    const requestId = crypto.randomUUID();
    const request = new Request("https://api.example.test/v1/study", {
      method: "POST",
      headers: { "Content-Type": "application/json", "Idempotency-Key": requestId },
      body: JSON.stringify({ operation: "word", word: "Eyvallah", context }),
    });
    await expect(study(request, testEnv, "account-test", { waitUntil() {} }))
      .rejects.toMatchObject({ status: 503 });
    expect(finish).toHaveBeenCalledWith(requestId, null, null, true);
    expect(provider).not.toHaveBeenCalled();
  });

  it("returns SSE and records the streamed token usage once", async () => {
    const finish = vi.fn().mockResolvedValue({});
    const usage = {reserve: vi.fn().mockResolvedValue({ok: true}), finish, reserveGlobalBudget: vi.fn().mockResolvedValue("available")};
    const testEnv = {...bindings, AI_ENABLED: "true", DEEPSEEK_API_KEY: "test-key",
      ACCOUNT_USAGE: {idFromName: (name: string) => name, get: () => usage}} as unknown as Env;
    const content = JSON.stringify({entries: [{word: "Hola", partOfSpeech: "interjection", meaning: "hello"}]});
    const event = (value: unknown) => `data: ${JSON.stringify(value)}\n\n`;
    const wire = event({choices: [{delta: {content}, finish_reason: "stop"}]})
      + event({choices: [], usage: {prompt_tokens: 123, completion_tokens: 45}}) + "data: [DONE]\n\n";
    vi.spyOn(globalThis, "fetch").mockResolvedValue(new Response(wire));
    const pending: Promise<unknown>[] = [];
    const response = await study(new Request("https://api.example.test/v1/study", {
      method: "POST", headers: {"Content-Type": "application/json", "Idempotency-Key": crypto.randomUUID()},
      body: JSON.stringify({operation: "word", word: "Hola", wordFormat: "line", words: ["Hola"], context: {...context, clickedSubtitle: "Hola"}}),
    }), testEnv, "account-test", {waitUntil: promise => {pending.push(promise);}});
    expect(response.headers.get("content-type")).toContain("text/event-stream");
    expect(await response.text()).toBe(wire);
    await Promise.all(pending);
    expect(finish).toHaveBeenCalledOnce();
    expect(finish).toHaveBeenCalledWith(expect.any(String), 123, 45);
  });
});
