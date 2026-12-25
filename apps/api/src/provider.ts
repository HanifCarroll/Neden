import type { StudyRequest } from "./contracts";
import { ServiceError } from "./contracts";
import { legacyExplanationPrompt, translationPrompt } from "./prompts";
import { profilePrompt } from "./language-profiles";
import type { Env } from "./environment";

function formatGlossPart(part: unknown): string | null {
  if (Array.isArray(part)) {
    const text = typeof part[0] === "string" ? part[0].trim() : "";
    const meaning = typeof part[1] === "string" ? part[1].trim() : "";
    return text && meaning ? `${text} (${meaning})` : null;
  }
  if (part && typeof part === "object") {
    const entry = part as { text?: unknown; meaning?: unknown };
    const text = typeof entry.text === "string" ? entry.text.trim() : "";
    const meaning = typeof entry.meaning === "string" ? entry.meaning.trim() : "";
    return text && meaning ? `${text} (${meaning})` : null;
  }
  return null;
}

export function formatHistoryAnswer(answer: string): string {
  const trimmed = answer.trim();
  if (!trimmed.startsWith("{")) return answer;
  try {
    const parsed = JSON.parse(trimmed) as {
      translationHeading?: unknown;
      breakdownHeading?: unknown;
      translation?: unknown;
      breakdown?: unknown;
    };
    if (!parsed || typeof parsed !== "object" || Array.isArray(parsed)) return answer;
    const sections: string[] = [];
    if (typeof parsed.translation === "string" && parsed.translation.trim()) {
      const heading =
        typeof parsed.translationHeading === "string" && parsed.translationHeading.trim()
          ? parsed.translationHeading.trim()
          : "Translation";
      sections.push(`### ${heading}\n\n${parsed.translation.trim()}`);
    }
    if (Array.isArray(parsed.breakdown) && parsed.breakdown.length > 0) {
      const lines: string[] = [];
      for (const item of parsed.breakdown) {
        if (!item || typeof item !== "object" || Array.isArray(item)) continue;
        const entry = item as {
          word?: unknown;
          text?: unknown;
          parts?: unknown;
          reading?: unknown;
          note?: unknown;
        };
        const word = typeof entry.word === "string" ? entry.word.trim() : "";
        const text = typeof entry.text === "string" ? entry.text.trim() : "";
        if (!word || !text) continue;
        let line = `- **${word}** — ${text}`;
        if (Array.isArray(entry.parts)) {
          const glosses = entry.parts.map(formatGlossPart).filter((value): value is string => value !== null);
          if (glosses.length > 0) line += ` — ${glosses.join("; ")}`;
        }
        const extras = [
          typeof entry.reading === "string" ? entry.reading.trim() : "",
          typeof entry.note === "string" ? entry.note.trim() : "",
        ].filter(Boolean);
        if (extras.length > 0) line += ` — ${extras.join(" · ")}`;
        lines.push(line);
      }
      if (lines.length > 0) {
        const heading =
          typeof parsed.breakdownHeading === "string" && parsed.breakdownHeading.trim()
            ? parsed.breakdownHeading.trim()
            : "Breakdown";
        sections.push(`### ${heading}\n\n${lines.join("\n")}`);
      }
    }
    return sections.length > 0 ? sections.join("\n\n") : answer;
  } catch {
    return answer;
  }
}

export function providerBody(request: StudyRequest) {
  const wordLine = request.operation === "word" && request.wordFormat === "line";
  const aligned = request.operation === "explain" && request.explanationFormat === "aligned";
  const { selection, languageProfile, ...surroundingContext } = request.operation === "translate" ? {} : request.context;
  const evidence = selection === undefined ? surroundingContext : { selection, ...surroundingContext };
  const jsonResponse = request.operation === "word" || request.operation === "translate" || aligned;
  const streaming = wordLine || request.operation === "explain" || request.operation === "followup";
  const messages: { role: string; content: string }[] = [
    {
      role: "system",
      content:
        request.operation === "translate"
          ? translationPrompt
          : request.operation === "word"
            ? profilePrompt(wordLine ? "wordLine" : "word", languageProfile)
            : request.operation === "followup"
              ? profilePrompt("followup", languageProfile)
              : aligned
                ? profilePrompt("explanation", languageProfile)
                : legacyExplanationPrompt,
    },
    {
      role: "user",
      content: JSON.stringify(
        request.operation === "translate"
          ? request
          : request.operation === "word"
            ? { ...evidence, word: request.word, ...(wordLine ? { words: request.words } : {}) }
            : aligned || request.operation === "followup" ? { selection, context: surroundingContext } : evidence,
      ),
    },
  ];
  if (request.operation === "followup") {
    for (const turn of request.history) {
      if (turn.question)
        messages.push({ role: "user", content: turn.question });
      messages.push({ role: "assistant", content: formatHistoryAnswer(turn.answer) });
    }
    messages.push({ role: "user", content: request.question });
  }
  return {
    model: "deepseek-flash",
    messages,
    thinking: { type: "disabled" },
    max_tokens:
      request.operation === "translate"
        ? 4096
        : request.operation === "word"
          ? wordLine ? 6000 : 900
          : aligned ? 2500 : 1600,
    stream: streaming,
    ...(jsonResponse ? { response_format: { type: "json_object" } } : {}),
    ...(streaming ? { stream_options: { include_usage: true } } : {}),
  };
}
export async function callProvider(
  env: Env,
  request: StudyRequest,
  signal: AbortSignal,
) {
  if (env.AI_ENABLED !== "true" || !env.DEEPSEEK_API_KEY)
    throw new ServiceError(
      503,
      "ai_unavailable",
      "Hosted AI is temporarily unavailable.",
    );
  return fetch("https://api.deepseek.com/chat/completions", {
    method: "POST",
    // Workers supports manual/follow; a 3xx is rejected by the caller like any non-2xx.
    redirect: "manual",
    signal,
    headers: {
      Authorization: `Bearer ${env.DEEPSEEK_API_KEY}`,
      "Content-Type": "application/json",
    },
    body: JSON.stringify(providerBody(request)),
  });
}
export function tokenUsage(value: unknown): {
  input: number | null;
  output: number | null;
} {
  const usage = (
    value as {
      usage?: { prompt_tokens?: unknown; completion_tokens?: unknown };
    }
  )?.usage;
  const number = (v: unknown) =>
    typeof v === "number" && Number.isSafeInteger(v) && v >= 0 ? v : null;
  return {
    input: number(usage?.prompt_tokens),
    output: number(usage?.completion_tokens),
  };
}
