import { test, expect } from "@playwright/test";
import { BOOT_ERROR_DETAIL_SELECTOR, waitForSurfaceReady } from "./helpers.mjs";

// openspec/changes/archive/2026-12-11-app-external-pass-through, task 0.3 (R12): an installed
// app must start with no connection once it has loaded online once. Runs
// under the "pages" project, whose server sends no isolation headers, as
// GitHub Pages does, so coi-serviceworker.js is the only thing serving the
// app's files on the offline load.
test("after one online visit, the app boots with the network offline", async ({ page, context }) => {
  await page.goto("/");
  // The first visit reloads once under the worker to become isolated.
  await page.waitForFunction(() => self.crossOriginIsolated === true, null, { timeout: 45_000 });
  await waitForSurfaceReady(page);
  // The worker writes its copies after answering; wait until the wasm, the
  // last and largest file the boot fetches, is in the copy.
  await page.waitForFunction(async () => {
    const cache = await caches.open("frogg3rs-offline-v1");
    return (await cache.keys()).some((request) => request.url.endsWith(".wasm"));
  }, null, { timeout: 45_000 });

  await context.setOffline(true);
  await page.reload();
  await waitForSurfaceReady(page);
  await expect(page.locator(BOOT_ERROR_DETAIL_SELECTOR)).toHaveCount(0);
  expect(await page.evaluate(() => self.crossOriginIsolated)).toBe(true);
});
