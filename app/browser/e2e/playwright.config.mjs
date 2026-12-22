// Playwright config for the site's own e2e harness -- a fresh file,
// chromium-only and workers capped, to stay within this machine's own
// resource limits.
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { defineConfig, devices } from "@playwright/test";

const host = "127.0.0.1";
const port = 8799;
// A second origin served the way GitHub Pages serves: no isolation headers at
// all. The site's service-worker shim is the only thing that isolates the page
// there, so a suite that only ever runs against the header-setting server
// cannot see a shim that has stopped working.
const pagesPort = 8800;

// Reuse an already-downloaded chromium build from the shared Playwright
// cache instead of triggering a second download
// (External/Sheaf/projects/synth/browser already pins @playwright/test
// ^1.60.0 / chromium-1223 on this machine).
if (!process.env.CI) {
  const cacheCandidates = [
    path.join(os.homedir(), "Library/Caches/ms-playwright"),
    path.join(os.homedir(), ".cache/ms-playwright"),
  ];
  for (const cacheDir of cacheCandidates) {
    if (!fs.existsSync(cacheDir)) continue;
    const hasChromium = fs.readdirSync(cacheDir).some((name) => name.startsWith("chromium"));
    if (!hasChromium) continue;
    process.env.PLAYWRIGHT_BROWSERS_PATH = cacheDir;
    break;
  }
}

const MOBILE_SPECS = [/link-roles\.spec\.mjs$/, /mobile-stacking\.spec\.mjs$/, /visibility\.spec\.mjs$/, /runtime-pages-narrow\.spec\.mjs$/, /download-link\.spec\.mjs$/, /screen-wake\.spec\.mjs$/];
const DESKTOP_SPECS = [/link-roles\.spec\.mjs$/, /desktop-layout\.spec\.mjs$/, /visibility\.spec\.mjs$/, /blank-frame\.spec\.mjs$/, /audio-activation\.spec\.mjs$/, /midi-activation\.spec\.mjs$/, /recording\.spec\.mjs$/, /controllers-persistence\.spec\.mjs$/, /download-link\.spec\.mjs$/, /screen-wake\.spec\.mjs$/, /input-mode-row\.spec\.mjs$/, /engine-rate-row\.spec\.mjs$/];
// The Android Chrome phone project (task 3.4): only the specs whose
// behaviour is actually gated on the Android-phone device class, plus the
// narrow-viewport runtime pages coverage that already runs at phone widths
// under "mobile" and applies just as well here.
const ANDROID_SPECS = [/mobile-stacking\.spec\.mjs$/, /link-roles\.spec\.mjs$/, /download-link\.spec\.mjs$/, /screen-wake\.spec\.mjs$/, /runtime-pages-narrow\.spec\.mjs$/];
const PAGES_SPECS = [/blank-frame\.spec\.mjs$/, /first-visit-race\.spec\.mjs$/, /offline\.spec\.mjs$/];
// Measured on this machine's Playwright Chromium (audio-devices.spec.mjs's
// own header comment carries the numbers): a plain launch's
// `enumerateDevices()` reports three placeholder entries with both `label`
// and `deviceId` empty, and granting the `microphone` permission alone does
// not change that. Only launching Chromium with `--use-fake-device-for-media-
// stream` (`--use-fake-ui-for-media-stream` alongside it, for the one test
// that would otherwise hit a permission prompt) yields populated entries. That
// changes what every spec running under it measures, so it is scoped to this
// project alone rather than added to `desktop`, which every other desktop spec
// still runs under unchanged.
const AUDIO_DEVICE_SPECS = [/audio-devices\.spec\.mjs$/];
// A real Android system image driven over adb (playwright-core's `_android`),
// not an emulated device class: openspec/specs/froggers-android-host/spec.md
// task 0.4. Skips itself when adb lists no device.
const ANDROID_DEVICE_SPECS = [/android-device\.spec\.mjs$/];

export default defineConfig({
  testDir: ".",
  fullyParallel: false,
  forbidOnly: !!process.env.CI,
  retries: process.env.CI ? 1 : 0,
  workers: 1,
  timeout: 60_000,
  expect: { timeout: 20_000 },
  use: {
    baseURL: `http://${host}:${port}`,
    trace: "on-first-retry",
  },
  webServer: [
    {
      // Serves the ALREADY-assembled dist/site (built + packaged by earlier
      // CI/local-chain steps) -- this config never rebuilds it.
      command: `node ../serve-site.mjs --port ${port} --host ${host} ../dist/site`,
      url: `http://${host}:${port}/index.html`,
      reuseExistingServer: !process.env.CI,
      timeout: 60_000,
    },
    {
      command: `node ../serve-site.mjs --port ${pagesPort} --host ${host} --no-isolation-headers ../dist/site`,
      url: `http://${host}:${pagesPort}/index.html`,
      reuseExistingServer: !process.env.CI,
      timeout: 60_000,
    },
  ],
  projects: [
    {
      name: "mobile",
      testMatch: MOBILE_SPECS,
      // iPhone-class viewport for the mobile-emulated e2e project.
      use: {
        ...devices["Desktop Chrome"],
        viewport: { width: 390, height: 844 },
        userAgent:
          "Mozilla/5.0 (iPhone; CPU iPhone OS 16_0 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/16.0 Mobile/15E148 Safari/604.1",
        isMobile: true,
        hasTouch: true,
      },
    },
    {
      name: "desktop",
      testMatch: DESKTOP_SPECS,
      use: {
        ...devices["Desktop Chrome"],
        viewport: { width: 1280, height: 800 },
      },
    },
    {
      name: "android",
      testMatch: ANDROID_SPECS,
      // Android Chrome phone: a user agent containing both "Android" and
      // "Mobile" (device-class.mjs's own Android-phone predicate), at the
      // AVD frogg3rs-api35's own portrait resolution.
      use: {
        ...devices["Desktop Chrome"],
        viewport: { width: 412, height: 915 },
        userAgent:
          "Mozilla/5.0 (Linux; Android 14; Pixel 8) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/128.0.0.0 Mobile Safari/537.36",
        isMobile: true,
        hasTouch: true,
      },
    },
    {
      // The deployed configuration: no isolation headers from the server, so
      // the page renders only if the service-worker shim still supplies them.
      name: "pages",
      testMatch: PAGES_SPECS,
      use: {
        ...devices["Desktop Chrome"],
        viewport: { width: 1280, height: 800 },
        baseURL: `http://${host}:${pagesPort}`,
      },
    },
    {
      name: "android-device",
      testMatch: ANDROID_DEVICE_SPECS,
    },
    {
      // Fake capture devices only for this project's own spec -- see
      // AUDIO_DEVICE_SPECS above for why this cannot live on "desktop".
      name: "audio-devices",
      testMatch: AUDIO_DEVICE_SPECS,
      use: {
        ...devices["Desktop Chrome"],
        viewport: { width: 1280, height: 800 },
        launchOptions: {
          args: ["--use-fake-device-for-media-stream", "--use-fake-ui-for-media-stream"],
        },
      },
    },
  ],
});
