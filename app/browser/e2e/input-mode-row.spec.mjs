import { test, expect } from "@playwright/test";
import {
  AUDIO_INPUT_SELECT_SELECTOR,
  INPUT_MODE_SELECT_SELECTOR,
  SIDEBAR_BUTTON_SELECTORS,
  waitForSurfaceReady,
} from "./helpers.mjs";

// openspec/specs/froggers-external-pass-through/spec.md: the browser's Audio
// I/O page shows the "Use input as" selector, starting at None, and it still
// shows after the browser host rebuilds the page's state on refresh.
test("the Audio I/O page offers None, Mod and Pass for the input", async ({ page }) => {
  await page.goto("/");
  await waitForSurfaceReady(page);
  await page.locator(SIDEBAR_BUTTON_SELECTORS[0]).click();
  const select = page.locator(INPUT_MODE_SELECT_SELECTOR);
  await expect(select).toBeVisible();
  await expect(select.locator("option")).toHaveText(["None", "Mod", "Pass"]);
  await expect(select).toHaveValue("none");
  await page.waitForTimeout(1500);  // several runtime refreshes
  await select.selectOption("pass");
  await expect(select).toHaveValue("pass");
  await page.waitForTimeout(1500);
  await expect(select).toHaveValue("pass");
});

test("the input device appears beneath the mode, and only in Mod or Pass", async ({ page }) => {
  await page.goto("/");
  await waitForSurfaceReady(page);
  await page.locator(SIDEBAR_BUTTON_SELECTORS[0]).click();
  const mode = page.locator(INPUT_MODE_SELECT_SELECTOR);
  const device = page.locator(AUDIO_INPUT_SELECT_SELECTOR);
  await expect(mode).toHaveValue("none");
  await expect(device).toHaveCount(0);
  for (const wanted of ["mod", "pass"]) {
    await mode.selectOption(wanted);
    await expect(device).toBeVisible();
    const modeBox = await mode.boundingBox();
    const deviceBox = await device.boundingBox();
    expect(deviceBox.y).toBeGreaterThanOrEqual(modeBox.y + modeBox.height);
    await mode.selectOption("none");
    await expect(device).toHaveCount(0);
  }
});
