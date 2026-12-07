import { profilePrompt } from "../src/language-profiles";

const examples = {
  no: ["Norwegian", "sykehus", "Vi gikk til et sykehus."],
  es: ["Spanish", "dámelo", "Por favor, dámelo ahora."],
  fr: ["French", "parlons", "Nous parlons doucement."],
  de: ["German", "Krankenhaus", "Das Krankenhaus ist um die Ecke."],
  ja: ["Japanese", "食べました", "私は昼にご飯を食べました。"],
  ko: ["Korean", "학교에서", "나는 학교에서 친구를 만났다."],
} as const;

const key = process.env.DEEPSEEK_API_KEY;
if (!key) throw new Error("Set DEEPSEEK_API_KEY in the environment.");

type Row = { word?: string; parts?: unknown; reading?: string };
function exactParts(row: Row | undefined) {
  if (!row || !Array.isArray(row.parts) || row.parts.length < 2) return false;
  return row.parts.every((part) =>
    Array.isArray(part) && part.length === 3 && part.every((field) => typeof field === "string" && field.trim()) &&
    ["stem", "suffix", "link"].includes(part[2]),
  ) && row.parts.map((part) => part[0]).join("") === row.word;
}

async function check(id: string, language: string, word: string, subtitle: string) {
  for (const name of ["wordLine", "explanation"] as const) {
    const context = { clickedSubtitle: subtitle, sourceCue: subtitle, sourceLanguage: language, explanationLanguage: "English" };
    const user = name === "wordLine" ? { ...context, word, words: [word] } : { selection: subtitle, context };
    try {
      const response = await fetch("https://api.deepseek.com/chat/completions", {
        method: "POST",
        redirect: "error",
        signal: AbortSignal.timeout(45000),
        headers: { Authorization: "Bearer " + key, "Content-Type": "application/json" },
        body: JSON.stringify({
          model: "deepseek-flash",
          thinking: { type: "disabled" },
          max_tokens: 1500,
          response_format: { type: "json_object" },
          messages: [
            { role: "system", content: profilePrompt(name, id) },
            { role: "user", content: JSON.stringify(user) },
          ],
        }),
      });
      if (!response.ok) {
        console.log(id, name, "HTTP", response.status);
        process.exitCode = 1;
        continue;
      }
      const payload = await response.json() as { choices: { message: { content: string } }[] };
      const result = JSON.parse(payload.choices[0].message.content) as { entries?: Row[]; breakdown?: Row[] };
      const rows = result.entries ?? result.breakdown ?? [];
      const row = rows.find((item) => item.word?.toLowerCase() === word.toLowerCase());
      console.log(id, name, "JSON", "exact split=" + exactParts(row), "reading=" + !!row?.reading);
    } catch {
      console.log(id, name, "request or JSON failed");
      process.exitCode = 1;
    }
  }
}

const cases = Object.entries(examples);
for (let index = 0; index < cases.length; index += 3) {
  await Promise.all(cases.slice(index, index + 3).map(([id, [language, word, subtitle]]) =>
    check(id, language, word, subtitle)));
}
