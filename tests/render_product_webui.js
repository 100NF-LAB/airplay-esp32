/* Isolated local UI integration test; does not use a user's browser or hardware.
 * npm --prefix .cache/browser-qa install playwright
 * npx --prefix .cache/browser-qa playwright install chromium --only-shell
 * node tests/render_product_webui.js
 */
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { chromium } = require('../.cache/browser-qa/node_modules/playwright');
const root = path.join(__dirname, '..');
const output = path.join(root, 'output/validation/web');
fs.mkdirSync(output, { recursive: true });

async function preview(product, port) {
  const server = spawn(process.env.PYTHON || 'python', ['-X', 'utf8', 'tests/webui_preview.py',
    '--product', product, '--port', String(port)], { cwd: root, windowsHide: true, stdio: ['ignore', 'pipe', 'pipe'] });
  let errors = '';
  server.stderr.on('data', data => { errors += String(data); });
  await new Promise((resolve, reject) => {
    server.stdout.once('data', resolve);
    server.once('error', reject);
    server.once('exit', code => reject(new Error(`Preview failed ${code}: ${errors}`)));
  });
  return server;
}

(async () => {
  const browser = await chromium.launch({ headless: true });
  const reports = [];
  try {
    for (const [index, product] of ['anyplay-cube', 'dspbox-pro'].entries()) {
      const port = 8875 + index;
      const server = await preview(product, port);
      try {
        for (const [size, viewport] of Object.entries({ desktop: { width: 1440, height: 1000 }, mobile: { width: 390, height: 844 } })) {
          const page = await browser.newPage({ viewport });
          const errors = [], requests = [];
          page.on('pageerror', error => errors.push(error.message));
          page.on('response', response => {
            const url = new URL(response.url());
            if (url.pathname.startsWith('/api/')) {
              requests.push(url.pathname);
              if (!response.ok()) errors.push(`HTTP ${response.status()} ${url.pathname}`);
            }
          });
          await page.goto(`http://127.0.0.1:${port}/`, { waitUntil: 'networkidle' });
          await page.getByRole('button', { name: '通用', exact: true }).click();
          assert(!/\?{3,}/.test(await page.locator('#panel-general').innerText()), 'Chinese translations must survive file encoding');
          await page.screenshot({ path: path.join(output, `${product}-${size}-general-zh.png`), fullPage: true, animations: 'disabled' });
          await page.getByRole('button', { name: '蓝牙', exact: true }).click();
          if (product === 'anyplay-cube') {
            await page.locator('#bt-online').filter({ hasText: '在线' }).waitFor();
            await page.getByText('诊断参数', { exact: true }).click();
          }
          await page.screenshot({ path: path.join(output, `${product}-${size}-bluetooth-zh.png`), fullPage: true, animations: 'disabled' });
          await page.locator('#lang-select').selectOption('en');
          await page.getByRole('button', { name: 'General', exact: true }).click();
          await page.screenshot({ path: path.join(output, `${product}-${size}-general-en.png`), fullPage: true, animations: 'disabled' });
          const overflow = await page.evaluate(() => document.documentElement.scrollWidth > window.innerWidth);
          assert.equal(overflow, false, `${product} ${size}: horizontal overflow`);
          await page.getByRole('button', { name: 'Bluetooth', exact: true }).click();
          if (product === 'anyplay-cube') await page.locator('#bt-online').filter({ hasText: 'Online' }).waitFor();
          assert(!/[\u4e00-\u9fff]/.test(await page.locator('#panel-bt').innerText()), 'Cached device controls must switch to English immediately');
          await page.screenshot({ path: path.join(output, `${product}-${size}-bluetooth-en.png`), fullPage: true, animations: 'disabled' });
          if (product === 'anyplay-cube') assert(!requests.some(p => /volume_protection|media_display|\/display\//.test(p)));
          else assert(!requests.some(p => /\/audio\/sync|\/bt\/(status|devices|diagnostics|action|operation|settings)/.test(p)));
          assert.deepEqual(errors, [], `${product} ${size}: browser errors`);
          reports.push({ product, size, viewport, horizontalOverflow: overflow, errors,
            requests: [...new Set(requests)], screenshots: 4 });
          await page.close();
        }
      } finally { server.kill(); }
    }
    fs.writeFileSync(path.join(output, 'browser-results.json'), JSON.stringify(reports, null, 2));
    console.log(`Browser rendering passed for both products, desktop/mobile, Chinese/English; ${reports.length * 4} screenshots in ${output}`);
  } finally { await browser.close(); }
})().catch(error => { console.error(error); process.exitCode = 1; });
