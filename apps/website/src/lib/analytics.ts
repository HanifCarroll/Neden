import posthog, { type CaptureResult } from "posthog-js"

export const ANALYTICS_HOSTS = new Set(["neden.hanifcarroll.com"])
export const INTERNAL_BROWSER_KEY = "neden.analytics.internal"
const REFERRER_KEYS = [
  "$referrer",
  "$initial_referrer",
  "$session_referrer",
  "$session_entry_referrer",
] as const

export function toOriginOnly(value: unknown): unknown {
  if (typeof value !== "string" || !value || value === "$direct") return value
  try {
    const parsed = new URL(value)
    return `${parsed.origin}/`
  } catch {
    return value
  }
}

export function sanitizeReferrers(record?: Record<string, unknown>): Record<string, unknown> | undefined {
  if (!record) return record
  const next = { ...record }
  for (const key of REFERRER_KEYS) {
    if (key in next) {
      next[key] = toOriginOnly(next[key])
    }
  }
  return next
}

export function sanitizeCaptureEvent(event: CaptureResult | null): CaptureResult | null {
  if (!event) return null
  return {
    ...event,
    properties: sanitizeReferrers(event.properties) ?? {},
    ...(event.$set ? { $set: sanitizeReferrers(event.$set) } : {}),
    ...(event.$set_once ? { $set_once: sanitizeReferrers(event.$set_once) } : {}),
  }
}

export interface BrowserPrivacyEnv {
  hostname: string
  webdriver?: boolean
  doNotTrack?: string | null
  globalPrivacyControl?: boolean
  internalFlag?: string | null
}

export function isAnalyticsAllowed(env: BrowserPrivacyEnv): boolean {
  if (!ANALYTICS_HOSTS.has(env.hostname)) return false
  if (env.webdriver) return false
  if (env.doNotTrack === "1") return false
  if (env.globalPrivacyControl) return false
  if (env.internalFlag === "1") return false
  return true
}

function readBrowserEnv(): BrowserPrivacyEnv {
  let internalFlag: string | null
  try {
    internalFlag = window.localStorage.getItem(INTERNAL_BROWSER_KEY)
  } catch {
    internalFlag = null
  }
  return {
    hostname: window.location.hostname,
    webdriver: navigator.webdriver,
    doNotTrack: navigator.doNotTrack,
    globalPrivacyControl: (navigator as Navigator & { globalPrivacyControl?: boolean })
      .globalPrivacyControl,
    internalFlag,
  }
}

let initialized = false

export function initNedenAnalytics(token?: string): void {
  if (initialized || typeof window === "undefined" || !token) return
  if (!isAnalyticsAllowed(readBrowserEnv())) return
  initialized = true

  posthog.init(token, {
    api_host: "/_m",
    ui_host: "https://us.posthog.com",
    person_profiles: "identified_only",
    capture_pageview: true,
    capture_pageleave: true,
    autocapture: false,
    disable_surveys: true,
    advanced_disable_feature_flags: true,
    advanced_disable_feature_flags_on_first_load: true,
    session_recording: {
      maskAllInputs: true,
      maskInputOptions: { password: true },
    },
    disable_capture_url_hashes: true,
    save_referrer: true,
    save_campaign_params: true,
    respect_dnt: true,
    before_send: sanitizeCaptureEvent,
  })

  document.addEventListener("click", (event) => {
    const target = event.target
    if (!(target instanceof Element)) return
    const link = target.closest("a[data-track-event]")
    if (!(link instanceof HTMLAnchorElement)) return
    const eventName = link.dataset.trackEvent
    if (!eventName) return
    const properties: Record<string, string> = {
      location: link.dataset.trackLocation || "unknown",
    }
    if (link.dataset.trackPlatform) {
      properties.platform = link.dataset.trackPlatform
    }
    posthog.capture(eventName, properties)
  })
}
