import generic from "../../../shared/language-profiles/generic.json";
import tr from "../../../shared/language-profiles/tr.json";
import no from "../../../shared/language-profiles/no.json";
import es from "../../../shared/language-profiles/es.json";
import fr from "../../../shared/language-profiles/fr.json";
import de from "../../../shared/language-profiles/de.json";
import ja from "../../../shared/language-profiles/ja.json";
import ko from "../../../shared/language-profiles/ko.json";
import prompts from "../../../shared/language-profiles/prompts.json";

type PromptName = keyof typeof prompts;
type Profile = {
  kinds: string[];
  guide?: string;
  reading?: string;
} & Partial<Record<`${PromptName}Example` | `${PromptName}Parts`, string>>;
const profiles: Record<string, Profile> = { generic, tr, no, es, fr, de, ja, ko };
const partsInstruction = "Use parts: [] where there is no useful split. Otherwise return 2–12 [text, meaning, kind] triples, with exact source letters in order and one short meaning per part. Allowed kinds: ";

export function profilePrompt(name: PromptName, id = "tr") {
  const profile = Object.hasOwn(profiles, id) ? profiles[id] : generic as Profile;
  const { kinds, guide = "", reading = "" } = profile;
  let parts = "";
  if (name !== "word") {
    parts = kinds.length
      ? "\n" + partsInstruction + kinds.join(", ") + "."
      : "\nUse parts: [] on every entry.";
  }
  if (reading && name !== "word") parts += " " + reading;
  if (guide) parts += "\n" + guide;
  return prompts[name]
    .replace("{{example}}", profile[`${name}Example`] ?? (name === "explanation" ? "." : ""))
    .replace("{{parts}}", profile[`${name}Parts`] ?? parts);
}
