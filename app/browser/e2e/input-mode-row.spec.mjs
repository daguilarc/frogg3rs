import { test, expect } from "@playwright/test";
import { SIDEBAR_BUTTON_SELECTORS, waitForSurfaceReady } from "./helpers.mjs";

// openspec/changes/archive/2026-12-11-app-external-pass-through task S3 (R14; Sheaf sru-70): the
// browser's Audio I/O page shows the "Use input as" selector beneath the
// device rows, starting at Mod, and it still shows after the browser host
// rebuilds the page's state on refresh.
test("the Audio I/O page offers None, Mod and Pass for the input", async ({ page }) => {
  await page.goto("/");
  await waitForSurfaceReady(page);
  await page.locator(SIDEBAR_BUTTON_SELECTORS[0]).click();
  const select = page.locator('[data-synth-node-id="froggers.audio.input_mode"] select');
  await expect(select).toBeVisible();
  await expect(select.locator("option")).toHaveText(["None", "Mod", "Pass"]);
  await expect(select).toHaveValue("mod");
  await page.waitForTimeout(1500);  // several runtime refreshes
  await select.selectOption("pass");
  await expect(select).toHaveValue("pass");
  await page.waitForTimeout(1500);
  await expect(select).toHaveValue("pass");
});
