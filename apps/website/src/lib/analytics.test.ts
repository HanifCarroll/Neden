import { describe, expect, it } from "bun:test"
import { isAnalyticsAllowed, sanitizeCaptureEvent, toOriginOnly } from "./analytics"
import { buildUpstreamHeaders, resolvePosthogUpstream } from "../../worker"

describe("neden analytics helpers", () => {
  it("strips referrer paths and query strings down to origin", () => {
    expect(toOriginOnly("https://news.ycombinator.com/item?id=12345")).toBe(
      "https://news.ycombinator.com/",
    )
    expect(toOriginOnly("$direct")).toBe("$direct")
    const event = sanitizeCaptureEvent({
      uuid: "1",
      event: "$pageview",
      properties: {
        $referrer: "https://google.com/search?q=secret",
        $referring_domain: "google.com",
      },
      $set_once: {
        $initial_referrer: "https://chatgpt.com/c/private-id",
      },
    } as never)
    expect(event?.properties?.$referrer).toBe("https://google.com/")
    expect(event?.properties?.$referring_domain).toBe("google.com")
    expect(event?.$set_once?.$initial_referrer).toBe("https://chatgpt.com/")
  })

  it("blocks capture on non-prod hosts, automation, DNT, GPC, and internal flag", () => {
    expect(isAnalyticsAllowed({ hostname: "neden.hanifcarroll.com" })).toBe(true)
    expect(isAnalyticsAllowed({ hostname: "neden-staging.hanifcarroll.com" })).toBe(false)
    expect(isAnalyticsAllowed({ hostname: "neden.hanifcarroll.com", webdriver: true })).toBe(false)
    expect(isAnalyticsAllowed({ hostname: "neden.hanifcarroll.com", doNotTrack: "1" })).toBe(false)
    expect(
      isAnalyticsAllowed({ hostname: "neden.hanifcarroll.com", globalPrivacyControl: true }),
    ).toBe(false)
    expect(isAnalyticsAllowed({ hostname: "neden.hanifcarroll.com", internalFlag: "1" })).toBe(
      false,
    )
  })

  it("routes PostHog static and ingestion paths and strips cookies/auth", () => {
    expect(resolvePosthogUpstream("/_m/static/array.js", "")).toBe(
      "https://us-assets.i.posthog.com/static/array.js",
    )
    expect(resolvePosthogUpstream("/_m/e/", "?ip=1")).toBe("https://us.i.posthog.com/e/?ip=1")
    expect(resolvePosthogUpstream("/privacy/", "")).toBeNull()

    const incoming = new Headers({
      cookie: "session=secret",
      authorization: "Bearer secret",
      "cf-connecting-ip": "203.0.113.10",
      "user-agent": "TestBrowser/1.0",
    })
    const out = buildUpstreamHeaders(incoming, new URL("https://neden.hanifcarroll.com/_m/e/"))
    expect(out.get("cookie")).toBeNull()
    expect(out.get("authorization")).toBeNull()
    expect(out.get("x-forwarded-for")).toBe("203.0.113.10")
    expect(out.get("x-forwarded-host")).toBe("neden.hanifcarroll.com")
  })
})
