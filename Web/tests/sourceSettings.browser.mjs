import assert from 'node:assert/strict';
import { pathToFileURL } from 'node:url';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { createServer } from 'node:net';
import { mkdtemp, writeFile, rm } from 'node:fs/promises';
import { resolve, join } from 'node:path';
import { tmpdir } from 'node:os';
import { setTimeout as delay } from 'node:timers/promises';

const { chromium } = await import(process.env.PLAYWRIGHT_MODULE
  ? pathToFileURL(resolve(process.env.PLAYWRIGHT_MODULE)).href : 'playwright');
assert.equal(process.argv.length, 4, 'Pass the server executable and production web directory.');
const [binary, web] = process.argv.slice(2).map(path => resolve(path));
const temp = await mkdtemp(join(tmpdir(), 'scriptorium-settings013-'));
const reservation = createServer();
reservation.listen(0, '127.0.0.1');
await once(reservation, 'listening');
const { port } = reservation.address();
await new Promise(done => reservation.close(done));
const base = `http://127.0.0.1:${port}`;
const config = join(temp, 'config.toml');
await writeFile(config, `[server]
host="127.0.0.1"
port=${port}
web_root="${web}"
[database]
provider="sqlite"
path="${temp}/settings/test.db"
[content_store]
provider="filesystem"
path="${temp}/books"
[cache]
path="${temp}/cache"
`);
let instance, browser;
async function start() {
  instance = spawn(binary, ['--config', config], { stdio: 'ignore' });
  for (let time = 0; time < 100; ++time) {
    try { if ((await fetch(base + '/api/v1/health')).ok) return; } catch {}
    await delay(50);
  }
  throw Error('server did not start');
}
async function stop() {
  if (!instance || instance.exitCode !== null) return;
  const exiting = once(instance, 'exit');
  instance.kill();
  await exiting;
  instance = undefined;
}
const submit = (path, method, body) => fetch(base + '/api/v1/' + path, {
  method, headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body),
});
const configuration = { name: 'Transport fixture', providerType: 'royalroad', enabled: true,
  searchable: false, retriever: 'curl', accessMethod: 'public_web', configuration: {} };
try {
  await start();
  const created = await submit('sources', 'POST', configuration);
  assert.equal(created.status, 201, await created.clone().text());
  const { id } = await created.json();
  const emptyBrowserOptions = await submit('sources/' + id, 'PUT', {
    ...configuration, retrieverConfiguration: { chromium: {} },
  });
  assert.equal(emptyBrowserOptions.status, 200, await emptyBrowserOptions.text());
  const invalid = await submit('sources/' + id, 'PUT', { ...configuration, retrievalOptions: { maxHTTPRequests: -2 } });
  assert.equal(invalid.status, 400);
  assert.equal((await invalid.json()).error, 'Maximum HTTP requests must be a whole number from 1 to 64.');
  const excessiveRetrieval = await submit('sources/' + id, 'PUT', {
    ...configuration, retrievalOptions: { timeoutMs: 300001 },
  });
  assert.equal(excessiveRetrieval.status, 400);
  const excessiveConnection = await submit('sources/' + id, 'PUT', {
    ...configuration, retrieverConfiguration: { curl: { connectTimeoutMs: 300001 } },
  });
  assert.equal(excessiveConnection.status, 400);
  const incompatible = await submit('sources', 'POST', { ...configuration, providerType: 'reddit', accessMethod: 'official_api', retriever: 'chromium' });
  assert.equal(incompatible.status, 400);
  const retrievers = await (await fetch(base + '/api/v1/retrievers')).json();
  const providers = await (await fetch(base + '/api/v1/providers/sources')).json();
  for (const provider of providers.filter(item => ['ao3', 'royalroad'].includes(item.type))) {
    assert.deepEqual(provider.compatibleRetrievers.public_web.sort(),
      ['chromium', 'curl', 'curl-impersonate']);
  }

  assert(retrievers.find(x => x.id === 'curl-impersonate')?.available);
  browser = await chromium.launch();
  const page = await browser.newPage();
  await page.goto(base + '/settings/providers');
  const edit = page.getByRole('button', { name: 'Edit', exact: true });
  await edit.click();
  const timeout = page.getByRole('textbox', { name: 'Connect timeout (ms)', exact: true });
  const cap = page.getByRole('textbox', { name: 'Maximum HTTP requests', exact: true });
  const chooser = page.getByRole('textbox', { name: 'Retriever', exact: true });
  async function choose(name) {
    await chooser.click();
    await page.getByRole('option', { name, exact: true }).click();
  }
  await timeout.fill('700');
  await cap.fill('7');
  const attempts = page.getByRole('textbox', { name: 'Maximum attempts', exact: true });
  const redirects = page.getByRole('textbox', { name: 'Maximum redirects', exact: true });
  const retrievalTimeout = page.getByRole('textbox', { name: 'Retrieval timeout (ms)', exact: true });
  const interval = page.getByRole('textbox', { name: 'Minimum request interval (ms)', exact: true });
  const size = page.getByRole('textbox', { name: 'Maximum response size (MiB)', exact: true });
  await attempts.fill('2');
  await redirects.fill('2');
  await retrievalTimeout.fill('300000');
  await interval.fill('5000');
  await size.fill('3');
  await choose('cURL Impersonate');
  assert.equal(await cap.inputValue(), '7');
  assert.equal(await timeout.inputValue(), '');
  await timeout.fill('300000');
  if (retrievers.find(x => x.id === 'chromium')?.available) {
    await choose('Chromium');
    await timeout.waitFor({ state: 'hidden' });
    await page.getByRole('textbox', { name: 'Maximum redirects', exact: true }).waitFor({ state: 'hidden' });
    assert.equal(await cap.inputValue(), '7');
  }
  await choose('cURL');
  assert.equal(await timeout.inputValue(), '700');
  await choose('cURL Impersonate');
  assert.equal(await timeout.inputValue(), '300000');
  // Invalid save must keep the draft and expose the backend's exact validation message.
  await cap.fill('1');
  const invalidSave = page.waitForResponse(response => response.request().method() === 'PUT' &&
    response.url() === base + '/api/v1/providers/instances/' + id);
  await page.getByRole('button', { name: 'Save', exact: true }).click();
  const rejected = await invalidSave;
  assert.equal(rejected.status(), 400);
  const validationError = (await rejected.json()).error;
  assert.equal(validationError, 'Maximum attempts cannot exceed maximum HTTP requests.');
  await page.getByRole('alert').filter({ hasText: validationError }).waitFor();
  assert.equal(await cap.inputValue(), '1');
  await cap.fill('7');
  const saving = page.waitForResponse(response => response.request().method() === 'PUT' &&
    response.url() === base + '/api/v1/providers/instances/' + id);
  await page.getByRole('button', { name: 'Save', exact: true }).click();
  const response = await saving;
  assert.equal(response.status(), 200, await response.text());
  await page.getByText('Saved Transport fixture.', { exact: true }).waitFor();
  await edit.click();
  await timeout.fill('900');
  await page.getByRole('button', { name: 'Cancel', exact: true }).click();
  await stop();
  await start();
  const saved = await (await fetch(base + '/api/v1/sources/' + id)).json();
  assert.deepEqual(saved.retrievalOptions, {
    maxAttempts: 2, maxRedirects: 2, maxHTTPRequests: 7,
    timeoutMs: 300000, requestIntervalMs: 5000, maxResponseMiB: 3,
  });
  assert.equal(saved.retriever, 'curl-impersonate');
  assert.equal(saved.retrieverConfiguration.curl.connectTimeoutMs, 700);
  assert.equal(saved.retrieverConfiguration['curl-impersonate'].connectTimeoutMs, 300000);
  assert.equal((await submit('sources/' + id, 'PUT', { ...configuration, retriever: 'curl' })).status, 200);
  const retained = await (await fetch(base + '/api/v1/sources/' + id)).json();
  assert.deepEqual(retained.retrieverConfiguration, saved.retrieverConfiguration);
  assert.deepEqual(retained.retrievalOptions, saved.retrievalOptions);
  const partial = await submit('sources/' + id, 'PUT', {
    ...configuration, retrieverConfiguration: { chromium: {}, curl: { connectTimeoutMs: 950 } },
  });
  assert.equal(partial.status, 200);
  const partiallyUpdated = await partial.json();
  assert.equal(partiallyUpdated.retrieverConfiguration.curl.connectTimeoutMs, 950);
  assert.equal(partiallyUpdated.retrieverConfiguration['curl-impersonate'].connectTimeoutMs, 300000);
  const ao3 = await submit('sources', 'POST', { ...configuration, providerType: 'ao3', name: 'AO3 capability fixture', searchable: true });
  assert.equal(ao3.status, 201);
  await page.reload();
  await page.getByRole('article').filter({ hasText: 'AO3 capability fixture' }).getByRole('button', { name: 'Edit' }).click();
  await chooser.click();
  for (const descriptor of retrievers)
    await page.getByRole('option', {
      name: descriptor.available ? descriptor.name : `${descriptor.name} (unavailable)`, exact: true,
    }).waitFor();
  await page.keyboard.press('Escape');
  const ao3Cap = page.getByRole('textbox', { name: 'Maximum HTTP requests', exact: true });
  await ao3Cap.fill('7');
  await page.getByRole('textbox', { name: 'Retrieval timeout (ms)', exact: true }).fill('300000');
  await page.getByRole('textbox', { name: 'Minimum request interval (ms)', exact: true }).fill('5000');
  await page.getByRole('textbox', { name: 'Connect timeout (ms)', exact: true }).fill('300000');
  const ao3Saving = page.waitForResponse(response => response.request().method() === 'PUT');
  await page.getByRole('button', { name: 'Save', exact: true }).click();
  assert.equal((await ao3Saving).status(), 200);
  await page.getByText('Saved AO3 capability fixture.', { exact: true }).waitFor();
  const ao3Id = (await ao3.json()).id;
  if (retrievers.find(x => x.id === 'chromium')?.available) {
    await page.getByRole('article').filter({ hasText: 'AO3 capability fixture' }).getByRole('button', { name: 'Edit' }).click();
    await choose('Chromium');
    await page.getByRole('textbox', { name: 'Maximum attempts', exact: true }).fill('2');
    await page.getByRole('textbox', { name: 'Maximum redirects', exact: true }).fill('1');
    const chromiumSaving = page.waitForResponse(response => response.request().method() === 'PUT');
    await page.getByRole('button', { name: 'Save', exact: true }).click();
    const chromiumSaved = await chromiumSaving;
    const chromiumSource = await chromiumSaved.json();
    assert.equal(chromiumSaved.status(), 200, JSON.stringify(chromiumSource));
    assert.equal(chromiumSource.retriever, 'chromium');
    assert.equal(chromiumSource.retrievalOptions.maxAttempts, 2);
    assert.equal(chromiumSource.retrievalOptions.maxRedirects, 1);
    assert.equal(chromiumSource.retrieverConfiguration.curl.connectTimeoutMs, 300000);
    const persisted = await (await fetch(base + '/api/v1/sources/' + ao3Id)).json();
    assert.deepEqual(persisted.retrievalOptions, chromiumSource.retrievalOptions);
  }
  const redditSettings = { ...configuration, providerType: 'reddit', name: 'Reddit fixture',
    accessMethod: 'offline', configuration: { subreddit: 'fixture' } };
  const reddit = await submit('sources', 'POST', redditSettings);
  assert.equal(reddit.status, 201);
  const redditProvider = await reddit.json();
  const redditId = redditProvider.id;
  const legacy = await submit('sources/' + redditId, 'PUT', {
    ...redditSettings, configuration: { subreddit: 'fixture', devvitTokenConfigured: false },
  });
  assert.equal(legacy.status, 200, await legacy.text());
  await page.reload();
  await page.getByRole('article').filter({ hasText: 'Reddit fixture' }).getByRole('button', { name: 'Edit' }).click();
  await page.getByRole('textbox', { name: 'Provider name', exact: true }).fill('Updated Reddit fixture');
  const redditSaving = page.waitForResponse(response => response.request().method() === 'PUT');
  await page.getByRole('button', { name: 'Save', exact: true }).click();
  assert.equal((await redditSaving).status(), 200);
  await page.getByText('Saved Updated Reddit fixture.', { exact: true }).waitFor();
  for (const [name, subreddit] of [['HFY', 'HFY'], ['Nature of Predators', 'NatureofPredators']]) {
    const scope = await submit('discovery-sources', 'POST', {
      name, subreddit, providerId: redditProvider.providerId, enabled: true, maxCandidates: 8,
    });
    assert.equal(scope.status, 201, await scope.text());
  }
  await page.goto(base + '/settings/discovery-sources');
  await page.getByText('Nature of Predators', { exact: true }).waitFor();
  await page.getByText('HFY', { exact: true }).waitFor();
  await page.goto(base + '/settings/providers');
  await page.getByRole('article').filter({ hasText: 'Updated Reddit fixture' }).waitFor();
  assert.equal(await page.getByRole('article').filter({ hasText: 'Nature of Predators' }).count(), 0);
  assert.equal(await page.getByRole('article').filter({ hasText: 'HFY' }).count(), 0);
  console.log('Provider editor, retrieval validation, restart, and separate discovery locations passed.');
} finally {
  await browser?.close();
  await stop();
  await rm(temp, { recursive: true, force: true });
}
