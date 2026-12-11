import { execFileSync } from "node:child_process";
import os from "node:os";
import path from "node:path";
import { test, expect, _android } from "@playwright/test";
import {
  BOOT_ERROR_DETAIL_SELECTOR,
  PLAY_SELECTOR,
  SYNTH_ROOT_SELECTOR,
  waitForSurfaceReady,
} from "./helpers.mjs";

// openspec/changes/archive/2026-12-11-app-external-pass-through, task 0.4 (R4, R12): the
// browser build in Chrome on a real Android system image, driven over adb by
// Playwright's `_android`. Needs a booted emulator or device (frogg3rs-api35
// in this change's runs); skipped when adb lists none. The site comes from
// the config's "pages" server (no isolation headers, as on GitHub Pages),
// reached from the device through `adb reverse`.
const PAGES_PORT = 8800;
const ADB = path.join(
  process.env.ANDROID_HOME ?? path.join(os.homedir(), "Library/Android/sdk"),
  "platform-tools",
  "adb",
);
const adb = (...args) => execFileSync(ADB, args, { encoding: "utf8" });

// Frames the audio HAL's mixer threads have written, summed: the same
// counter the native app's two-minute check read (android-host spec).
function framesWritten() {
  const dump = adb("shell", "dumpsys", "media.audio_flinger");
  return [...dump.matchAll(/Frames written: (\d+)/g)].reduce((sum, m) => sum + Number(m[1]), 0);
}

let device;
let context;

// Lists attached devices through adb itself, which also starts its server;
// false when adb is missing (CI) or lists none, so the suite skips there.
function adbListsADevice() {
  try {
    return adb("devices").split("\n").slice(1).some((line) => /\tdevice$/.test(line.trim() ? line : ""));
  } catch {
    return false;
  }
}

test.beforeAll(async () => {
  test.skip(!adbListsADevice(), "no adb, or no Android device or emulator attached");
  const devices = await _android.devices();
  test.skip(devices.length === 0, "no Android device or emulator attached");
  device = devices[0];
  adb("reverse", `tcp:${PAGES_PORT}`, `tcp:${PAGES_PORT}`);
  await device.shell("am force-stop com.android.chrome");
  context = await device.launchBrowser();
});

test.afterAll(async () => {
  if (!device) return;
  adb("shell", "input", "keyevent", "KEYCODE_WAKEUP");
  adb("shell", "dumpsys", "deviceidle", "unforce");
  adb("reverse", "--remove-all");
  await context?.close();
  await device.close();
});

test.describe.configure({ mode: "serial" });

test("the app boots cross-origin isolated in Chrome", async () => {
  const page = await context.newPage();
  await page.goto(`http://localhost:${PAGES_PORT}/`);
  await page.waitForFunction(() => self.crossOriginIsolated === true, null, { timeout: 60_000 });
  await waitForSurfaceReady(page);
  await expect(page.locator(BOOT_ERROR_DETAIL_SELECTOR)).toHaveCount(0);
  await page.close();
});

test("after one online visit, the app boots with the site unreachable", async () => {
  const page = await context.newPage();
  await page.goto(`http://localhost:${PAGES_PORT}/`);
  await page.waitForFunction(() => self.crossOriginIsolated === true, null, { timeout: 60_000 });
  await waitForSurfaceReady(page);
  await page.waitForFunction(async () => {
    const cache = await caches.open("frogg3rs-offline-v1");
    return (await cache.keys()).some((request) => request.url.endsWith(".wasm"));
  }, null, { timeout: 60_000 });

  // Removing the reverse leaves localhost:8800 with nothing behind it on the
  // device: every fetch fails, as with no connection.
  adb("reverse", "--remove", `tcp:${PAGES_PORT}`);
  try {
    await page.reload();
    await waitForSurfaceReady(page);
    await expect(page.locator(BOOT_ERROR_DETAIL_SELECTOR)).toHaveCount(0);
    expect(await page.evaluate(() => self.crossOriginIsolated)).toBe(true);
  } finally {
    adb("reverse", `tcp:${PAGES_PORT}`, `tcp:${PAGES_PORT}`);
  }
  await page.close();
});

// The android-host requirement "Audio keeps running with the screen off":
// two minutes screen off and forced idle. Assertion, written before the
// run: frames written over the window are at least 99% of elapsed time at
// 48 kHz. A stalled or frozen engine writes nothing, so it fails by far.
test("audio keeps advancing through two minutes screen-off and forced idle", async () => {
  test.setTimeout(240_000);
  const page = await context.newPage();
  await page.goto(`http://localhost:${PAGES_PORT}/`);
  await page.waitForFunction(() => self.crossOriginIsolated === true, null, { timeout: 60_000 });
  await waitForSurfaceReady(page);
  await page.locator(PLAY_SELECTOR).click();
  await expect
    .poll(async () => page.locator(SYNTH_ROOT_SELECTOR).getAttribute("data-synth-status"), { timeout: 20_000 })
    .toContain("audio:online");

  const startFrames = framesWritten();
  const startMs = Date.now();
  adb("shell", "input", "keyevent", "KEYCODE_SLEEP");
  adb("shell", "dumpsys", "deviceidle", "force-idle");
  await new Promise((resolve) => setTimeout(resolve, 120_000));
  const advanced = framesWritten() - startFrames;
  const expected = ((Date.now() - startMs) / 1000) * 48_000;
  console.log(`frames written: ${advanced} over ${(Date.now() - startMs) / 1000}s, ratio ${(advanced / expected).toFixed(4)}`);
  expect(advanced / expected).toBeGreaterThanOrEqual(0.99);
});
