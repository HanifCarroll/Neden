import type { Env } from "./environment";

export function trialLimits(env: Env) {
  const word = Number(env.TRIAL_WORD_LIMIT);
  const explanation = Number(env.TRIAL_EXPLANATION_LIMIT);
  if (
    !env.TRIAL_EMAIL_SECRET ||
    ![word, explanation].every((limit) => Number.isSafeInteger(limit) && limit > 0)
  ) return null;
  return { word, explanation };
}

export async function trialAvailable(
  env: Env,
  account: { id: string; email: string },
  claim = false,
) {
  if (!trialLimits(env) || !env.TRIAL_EMAIL_SECRET) return false;
  const encoder = new TextEncoder();
  const key = await crypto.subtle.importKey(
    "raw",
    encoder.encode(env.TRIAL_EMAIL_SECRET),
    { name: "HMAC", hash: "SHA-256" },
    false,
    ["sign"],
  );
  const digest = await crypto.subtle.sign(
    "HMAC",
    key,
    encoder.encode(account.email.trim().toLowerCase()),
  );
  const fingerprint = Array.from(
    new Uint8Array(digest),
    (byte) => byte.toString(16).padStart(2, "0"),
  ).join("");
  if (claim) {
    await env.DB.prepare(
      "INSERT OR IGNORE INTO trial_claims (email_fingerprint, account_id) VALUES (?, ?)",
    ).bind(fingerprint, account.id).run();
  }
  const owner = await env.DB.prepare(
    "SELECT account_id FROM trial_claims WHERE email_fingerprint = ?",
  ).bind(fingerprint).first<string>("account_id");
  return owner === account.id || (!claim && owner === null);
}
