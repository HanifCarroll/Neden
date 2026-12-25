import { describe, expect, it } from "vitest";
import { profilePrompt } from "../src/language-profiles";
import baseline from "./turkish-prompt-baseline.json";
import profiles from "./language-prompt-baseline.json";

describe("language profiles", () => {
  it("preserves the original Turkish prompts and the default for older clients", async () => {
    for (const name of ["word", "wordLine", "explanation"] as const) {
      const prompt = profilePrompt(name, "tr");
      const digest = await crypto.subtle.digest("SHA-256", new TextEncoder().encode(prompt));
      const actual = Array.from(new Uint8Array(digest), (byte) => byte.toString(16).padStart(2, "0")).join("");
      expect(actual).toBe(baseline[name]);
      expect(profilePrompt(name)).toBe(prompt);
    }
  });

  it("keeps all desktop and Worker prompt variants in agreement", async () => {
    for (const [profile, hashes] of Object.entries(profiles)) {
      for (const name of ["word", "wordLine", "explanation", "followup"] as const) {
        const prompt = profilePrompt(name, profile);
        const digest = await crypto.subtle.digest("SHA-256", new TextEncoder().encode(prompt));
        const actual = Array.from(new Uint8Array(digest), (byte) => byte.toString(16).padStart(2, "0")).join("");
        expect(actual).toBe(hashes[name]);
      }
    }
  });

  it("grounds Norwegian and Japanese instruction in their own examples", () => {
    expect(profilePrompt("wordLine", "no")).toContain("sykehus");
    expect(profilePrompt("explanation", "ja")).toContain("kana reading");
    expect(profilePrompt("wordLine", "unknown")).toBe(profilePrompt("wordLine", "generic"));
    expect(profilePrompt("wordLine", "generic")).not.toContain("Turkish");
  });
});
