import { describe, expect, it } from "bun:test"
import type { CaptureOptions } from "posthog-js"
import {
  OUTBOUND_CAPTURE_OPTIONS,
  captureTrackedElementClick,
  isAnalyticsAllowed,
  sanitizeCaptureEvent,
  toOriginOnly,
} from "./analytics"
import { buildUpstreamHeaders, handlePosthogProxy, resolvePosthogUpstream } from "../../worker"

describe("neden website analytics", () => {
  it("reduces referrers to origin-only while keeping referring domains intact", () => {
    expect(toOriginOnly("https://news.ycombinator.com/item?id=12345")).toBe(
      "https://news.ycombinator.com/",
    )
    expect(toOriginOnly("$direct")).toBe("$direct")

    const sanitized = sanitizeCaptureEvent({
      uuid: "1",
      event: "$pageview",
      properties: {
        $referrer: "https://github.com/HanifCarroll/Neden/releases/tag/v0.1.0",
        $referring_domain: "github.com",
      },
      $set_once: {
        $initial_referrer: "https://chatgpt.com/c/private-thread",
      },
    } as never)

    expect(sanitized?.properties?.$referrer).toBe("https://github.com/")
    expect(sanitized?.properties?.$referring_domain).toBe("github.com")
    expect(sanitized?.$set_once?.$initial_referrer).toBe("https://chatgpt.com/")
  })

  it("blocks analytics on non-production hosts and privacy/automation flags", () => {
    expect(isAnalyticsAllowed({ hostname: "neden.hanifcarroll.com" })).toBe(true)
    expect(isAnalyticsAllowed({ hostname: "localhost" })).toBe(false)
    expect(isAnalyticsAllowed({ hostname: "neden.hanifcarroll.com", webdriver: true })).toBe(false)
    expect(isAnalyticsAllowed({ hostname: "neden.hanifcarroll.com", doNotTrack: "1" })).toBe(false)
    expect(isAnalyticsAllowed({ hostname: "neden.hanifcarroll.com", globalPrivacyControl: true })).toBe(
      false,
    )
    expect(isAnalyticsAllowed({ hostname: "neden.hanifcarroll.com", internalFlag: "1" })).toBe(false)
  })

  it("sends tracked outbound link clicks immediately via sendBeacon", () => {
    const captured: Array<{
      event: string
      properties?: Record<string, string>
      options?: CaptureOptions
    }> = []

    const sent = captureTrackedElementClick(
      {
        dataset: {
          trackEvent: "download_clicked",
          trackLocation: "home_downloads",
          trackPlatform: "macos",
        },
      },
      (event, properties, options) => {
        captured.push({ event, properties, options })
      },
    )

    expect(sent).toBe(true)
    expect(captured).toEqual([
      {
        event: "download_clicked",
        properties: { location: "home_downloads", platform: "macos" },
        options: OUTBOUND_CAPTURE_OPTIONS,
      },
    ])
    expect(OUTBOUND_CAPTURE_OPTIONS).toEqual({
      send_instantly: true,
      transport: "sendBeacon",
    })

    expect(captureTrackedElementClick({ dataset: {} }, () => {})).toBe(false)
  })

  it("routes /_m/* upstream, strips cookie/auth/origin/referer and set-cookie, and rejects 405", async () => {
    expect(resolvePosthogUpstream("/_m/static/array.js")).toBe(
      "https://us-assets.i.posthog.com/static/array.js",
    )
    expect(resolvePosthogUpstream("/_m/e/", "?ip=1")).toBe("https://us.i.posthog.com/e/?ip=1")
    expect(resolvePosthogUpstream("/privacy/")).toBeNull()

    const upstreamHeaders = buildUpstreamHeaders(
      new Headers({
        cookie: "session=secret",
        authorization: "Bearer token",
        origin: "https://evil.example",
        referer: "https://neden.hanifcarroll.com/installation/?foo=bar",
        "cf-connecting-ip": "203.0.113.7",
      }),
      new URL("https://neden.hanifcarroll.com/_m/e/"),
    )
    expect(upstreamHeaders.get("cookie")).toBeNull()
    expect(upstreamHeaders.get("authorization")).toBeNull()
    expect(upstreamHeaders.get("origin")).toBeNull()
    expect(upstreamHeaders.get("referer")).toBeNull()
    expect(upstreamHeaders.get("x-forwarded-for")).toBe("203.0.113.7")

    const proxied = await handlePosthogProxy(
      new Request("https://neden.hanifcarroll.com/_m/e/", { method: "POST", body: "{}" }),
      async () => new Response("ok", { status: 200, headers: { "set-cookie": "ph=1" } }),
    )
    expect(proxied.status).toBe(200)
    expect(proxied.headers.get("set-cookie")).toBeNull()

    const rejected = await handlePosthogProxy(
      new Request("https://neden.hanifcarroll.com/_m/e/", { method: "DELETE" }),
    )
    expect(rejected.status).toBe(405)
  })
})
