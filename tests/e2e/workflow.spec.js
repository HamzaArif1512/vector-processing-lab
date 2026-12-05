import { expect, test } from '@playwright/test';
import { deflateSync } from 'node:zlib';

function pngChunk(type, data) {
  const name = Buffer.from(type);
  const body = Buffer.concat([name, data]);
  let crc = 0xffffffff;
  for (const byte of body) {
    crc ^= byte;
    for (let bit = 0; bit < 8; bit++) crc = (crc >>> 1) ^ (0xedb88320 & -(crc & 1));
  }
  const chunk = Buffer.alloc(8 + data.length + 4);
  chunk.writeUInt32BE(data.length, 0);
  name.copy(chunk, 4);
  data.copy(chunk, 8);
  chunk.writeUInt32BE((crc ^ 0xffffffff) >>> 0, 8 + data.length);
  return chunk;
}

function createTinyPng() {
  const header = Buffer.alloc(13);
  header.writeUInt32BE(1, 0);
  header.writeUInt32BE(1, 4);
  header[8] = 8;
  header[9] = 6;
  return Buffer.concat([
    Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]),
    pngChunk('IHDR', header),
    pngChunk('IDAT', deflateSync(Buffer.from([0, 40, 120, 200, 255]))),
    pngChunk('IEND', Buffer.alloc(0)),
  ]);
}

test('uploads an image, processes it, and downloads the PNG result', async ({ page }) => {
  await page.goto('/');
  await page.locator('input[type="file"]').setInputFiles({
    name: 'fixture.png',
    mimeType: 'image/png',
    buffer: createTinyPng(),
  });
  await expect(page.getByText('fixture.png')).toBeVisible();
  await page.getByRole('button', { name: /Run benchmark/ }).click();
  await expect(page.getByText(/Correctness verified/)).toBeVisible({ timeout: 30000 });

  const downloadPromise = page.waitForEvent('download');
  await page.getByRole('button', { name: 'Save processed PNG' }).click();
  const download = await downloadPromise;
  expect(download.suggestedFilename()).toBe('vectorlab-processed.png');
});

test('cancels a running image benchmark cleanly', async ({ page }) => {
  await page.goto('/');
  await page.getByRole('button', { name: /Run benchmark/ }).click();
  await page.getByRole('button', { name: 'Cancel' }).click();
  await expect(page.getByText('Cancelled.')).toBeVisible({ timeout: 10000 });
});

test('runs a controlled batch and downloads its CSV', async ({ page }) => {
  await page.goto('/');
  await page.getByRole('tab', { name: 'Benchmark Lab' }).click();
  await page.getByLabel('Gaussian blur').uncheck();
  await page.getByLabel('Median filter').uncheck();
  await page.getByRole('button', { name: /Start new batch/ }).click();
  await expect(page.getByText(/Batch completed\./)).toBeVisible({ timeout: 30000 });

  const downloadPromise = page.waitForEvent('download');
  await page.getByRole('button', { name: 'CSV' }).click();
  const download = await downloadPromise;
  expect(download.suggestedFilename()).toBe('vectorlab-results.csv');
});

test('keeps the workspace within a narrow mobile viewport', async ({ page }) => {
  await page.setViewportSize({ width: 390, height: 844 });
  await page.goto('/');
  const widths = await page.evaluate(() => ({
    viewport: document.documentElement.clientWidth,
    content: document.documentElement.scrollWidth,
  }));
  expect(widths.content).toBeLessThanOrEqual(widths.viewport);
});
