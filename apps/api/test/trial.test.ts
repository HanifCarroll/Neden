import { env, runInDurableObject } from "cloudflare:test";
import { describe, expect, it } from "vitest";
import type { Env } from "../src/environment";
import { trialAvailable } from "../src/trial";

const bindings = env as unknown as Env;

function usage() {
  return bindings.ACCOUNT_USAGE.get(bindings.ACCOUNT_USAGE.idFromName(crypto.randomUUID()));
}

describe("free trial", () => {
  it("grants at most one account per verified address, including after account deletion", async () => {
    const account = { id: crypto.randomUUID(), email: "trial@example.com" };
    const replacement = { id: crypto.randomUUID(), email: " TRIAL@example.com " };
    expect(await trialAvailable(bindings, account)).toBe(true);
    const claims = await Promise.all([
      trialAvailable(bindings, account, true),
      trialAvailable(bindings, replacement, true),
    ]);
    expect(claims.filter(Boolean)).toHaveLength(1);
    const winner = claims[0] ? account : replacement;
    expect(await trialAvailable(bindings, winner, true)).toBe(true);
    expect(await trialAvailable(bindings, { ...winner, id: crypto.randomUUID() })).toBe(false);
  });

  it("keeps subscription usage and trial usage separate, restores rejected calls, and preserves trial counts after retention", async () => {
    const account = usage();
    const first = crypto.randomUUID();
    const released = crypto.randomUUID();
    expect(await account.reserve(first, "word")).toMatchObject({ code: "subscription_required" });
    expect(await account.reserve(first, "word", true)).toEqual({ ok: true, trial: true });
    expect(await account.reserve(released, "word", true)).toEqual({ ok: true, trial: true });
    await account.finish(first, 10, 10);
    expect(await account.reserve(crypto.randomUUID(), "word", true)).toMatchObject({ code: "trial_exhausted" });
    await account.finish(released, null, null, true);
    await runInDurableObject(account, async (instance, state) => {
      state.storage.sql.exec("UPDATE reservations SET expires_at = 1");
      await instance.alarm();
    });
    expect(await account.summary(true)).toMatchObject({ plan: "trial", words: { used: 1, limit: 2 } });
    await account.updateEntitlement({
      subscriptionId: "test",
      enabled: true,
      cancelAtPeriodEnd: false,
      periodStart: 1,
      periodEnd: Math.floor(Date.now() / 1000) + 1000,
      wordLimit: 5,
      explanationLimit: 3,
    });
    expect(await account.reserve(crypto.randomUUID(), "word", true)).toEqual({ ok: true, trial: false });
    expect(await account.summary(true)).toMatchObject({
      plan: "subscription",
      words: { used: 1, limit: 5 },
      trial: { words: { used: 1, limit: 2 } },
    });
  });

  it("alerts once per day and keeps paid capacity when the trial cap is reached", async () => {
    const global = usage();
    expect(await global.reserveGlobalBudget(true)).toBe("available");
    expect(await global.reserveGlobalBudget(true)).toBe("alert");
    expect(await global.reserveGlobalBudget(true)).toBe("trial_paused");
    expect(await global.reserveGlobalBudget(false)).toBe("available");
  });
});
