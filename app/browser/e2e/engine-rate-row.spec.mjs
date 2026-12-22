import { test, expect } from "@playwright/test";
import { SIDEBAR_BUTTON_SELECTORS, SYNTH_ROOT_SELECTOR, waitForSurfaceReady } from "./helpers.mjs";

// openspec/changes/loop-page/specs/froggers-engine-rate/spec.md, "The browser
// page offers it and keeps it across a reload" (task 1b.4, R27, R48): the
// browser's Audio I/O page shows the "Engine rate" selector with "Match device"
// and "Up to 48 kHz", starting at "Match device"; choosing "Up to 48 kHz" is
// saved with the audio device selection (the runtime configuration in the
// browser's own IndexedDB-backed data root) and is still chosen after a reload.
// NodeIds::kAudioEngineRate (RuntimePages.hpp); the combo renders one real
// <select> per node, each <option> valued by the option's id.
const ENGINE_RATE_SELECT = '[data-synth-node-id="runtime.audio.engine_rate"] select';

// The same wait controllers-persistence.spec.mjs uses: a change to the runtime
// configuration marks the data root dirty, and worker.ts reports "persistence
// succeeded" once IndexedDB holds it.
async function persistenceStatus(page) {
  return page.locator(SYNTH_ROOT_SELECTOR).getAttribute("data-synth-status");
}

async function commitAndAwaitPersistence(page, act) {
  const before = await persistenceStatus(page);
  await act();
  const deadline = Date.now() + 10_000;
  while (Date.now() < deadline) {
    const status = await persistenceStatus(page);
    if (status !== before && status === "persistence succeeded") return;
    await page.waitForTimeout(50);
  }
}

test("the Audio I/O page offers the engine rate and keeps it", async ({ page }) => {
  await page.goto("/");
  await waitForSurfaceReady(page);
  await page.locator(SIDEBAR_BUTTON_SELECTORS[0]).click();
  const select = page.locator(ENGINE_RATE_SELECT);
  await expect(select).toBeVisible();
  await expect(page.locator('[data-synth-node-id="runtime.audio.engine_rate.caption"]')).toHaveText("Engine rate");
  await expect(select.locator("option")).toHaveText(["Match device", "Up to 48 kHz"]);
  await expect(select).toHaveValue("device");

  await commitAndAwaitPersistence(page, () => select.selectOption("reduced"));
  await expect(select).toHaveValue("reduced");

  await page.reload();
  await waitForSurfaceReady(page);
  await page.locator(SIDEBAR_BUTTON_SELECTORS[0]).click();
  await expect(page.locator(ENGINE_RATE_SELECT)).toHaveValue("reduced");
});
