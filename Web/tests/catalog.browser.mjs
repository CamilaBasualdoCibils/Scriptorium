import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { mkdtemp, rm } from 'node:fs/promises';
import { createServer } from 'node:net';
import { tmpdir } from 'node:os';
import { resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { DatabaseSync } from 'node:sqlite';
import { setTimeout as delay } from 'node:timers/promises';

const { chromium } = await import(process.env.PLAYWRIGHT_MODULE
  ? pathToFileURL(resolve(process.env.PLAYWRIGHT_MODULE)).href
  : 'playwright');
const root = fileURLToPath(new URL('../..', import.meta.url));
const [fixture, web] = process.argv.slice(2);
assert(fixture && web, 'Pass the Catalog CTest executable and a production frontend directory.');

const reservation = createServer();
reservation.listen(0, '127.0.0.1');
await once(reservation, 'listening');
const { port } = reservation.address();
await new Promise(resolve => reservation.close(resolve));

const temporary = await mkdtemp(resolve(tmpdir(), 'scriptorium-catalog-browser-'));
const origin = `http://127.0.0.1:${port}`;
let server;
let exited;

async function startServer() {
  server = spawn(resolve(fixture), ['serve', root, resolve(web), resolve(temporary, 'catalog.db'), String(port)],
    { stdio: ['ignore', 'ignore', 'inherit'] });
  exited = once(server, 'exit');
  for (let i = 0; i < 50; i++) {
    try { if ((await fetch(`${origin}/api/v1/library`)).ok) return; } catch {}
    if (server.exitCode !== null) break;
    await delay(100);
  }
  throw new Error('Catalog fixture server did not start');
}

async function stopServer() {
  if (!server) return;
  if (server.exitCode === null) server.kill();
  await exited;
  server = undefined;
}

let browser;
try {
  await startServer();
  browser = await chromium.launch();
  const page = await browser.newPage({ viewport: { width: 1360, height: 900 } });
  await page.route('**/api/v1/imports/analyze', async route => {
    await delay(150);
    await route.continue();
  });
  const pageErrors = [];
  page.on('pageerror', error => pageErrors.push(error));
  const ao3Works = 'https://archiveofourown.org/works/';
  const chapter = ao3Works + '64099456/chapters/164463898';
  const canonical = ao3Works + '64099456';
  const library = async () => (await (await page.request.get(`${origin}/api/v1/library`)).json()).stories;
  const visible = async locator => locator.waitFor({ state: 'visible' });
  const button = name => page.getByRole('button', { name, exact: true });
  const tab = name => page.getByRole('tab', { name, exact: true });
  const preview = page.getByRole('heading', { name: 'Is this the story you mean?' });
  const input = page.getByRole('textbox', { name: 'Story or publication URL' });
  const dialog = page.getByRole('dialog');
  const inspector = page.getByRole('region', { name: 'Story details' });

  async function analyze(url) {
    await input.fill(url);
    await button('Analyze').click();
    await visible(page.getByRole('status').filter({ hasText: 'Analyzing' }));
    await visible(preview);
  }

  async function importStory(url) {
    await button('Add to Library').click();
    await analyze(url);
    await button('Yes and import to library').click();
    await dialog.waitFor({ state: 'hidden' });
    await visible(inspector);
  }

  await page.goto(`${origin}/library`);
  await page.getByRole('heading', { name: 'My Library' }).waitFor();
  await button('Add to Library').click();
  await page.route('**/api/v1/discovery-sources', route => route.fulfill({ json: [
    { id: '100', name: 'Discovery fixture', providerType: 'ao3', searchAvailability: 'available' },
  ] }));
  await page.route('**/api/v1/search', route => route.fulfill({ json: {
    complete: true, sourceStatuses: [], results: [{ transientResultId: 'discovery-fixture', publications: [
      { providerType: 'ao3', externalWorkId: '64099456', title: 'Discovery fixture result',
        canonicalUrl: chapter, metrics: {}, sources: [{ id: '100', name: 'Discovery fixture' }] },
    ] }],
  } }));
  await tab('Source discovery').click();
  await page.getByRole('searchbox', { name: 'Search by title' }).fill('Discovery fixture result');
  await button('Search').click();
  await page.getByRole('button', { name: /Discovery fixture result/ }).click();
  const selectedImport = page.waitForRequest(request => request.url().endsWith('/api/v1/imports/analyze'));
  await page.getByRole('button', { name: /^Import from / }).click();
  const selectedRequest = await selectedImport;
  assert.equal(selectedRequest.postDataJSON().url, chapter);
  await visible(preview);
  assert.equal((await library()).length, 0);
  await button('No').click();
  await tab('Search').click();
  await page.getByRole('textbox', { name: 'Title or author' }).fill('Orbit');
  await button('Search catalog').click();
  await visible(page.getByText('No stories found in the catalog.'));
  await visible(page.getByText('If the story you are looking for was not found, import it.'));
  await button('Import story').click();
  assert(await input.evaluate(element => element === document.activeElement));
  await input.fill('https://example.com/works/1');
  await button('Analyze').click();
  await visible(page.getByRole('alert').filter({ hasText: 'No provider supports this website.' }));
  const optionsDb = new DatabaseSync(resolve(temporary, 'catalog.db'));
  try {
    optionsDb.prepare('UPDATE source_instances SET retrieval_options = ?').run(JSON.stringify({ maxHTTPRequests: 1 }));
    await input.fill(canonical);
    await button('Analyze').click();
    await visible(dialog.getByRole('alert').filter({ hasText: 'request budget exhausted' }));
    assert.equal((await library()).length, 0);
    await analyze(chapter);
    await button('No').click();
    assert.equal((await library()).length, 0);
    optionsDb.prepare('UPDATE source_instances SET retrieval_options = ?').run('{}');
  } finally {
    optionsDb.close();
  }
  await analyze(chapter);
  await visible(dialog.getByText('Élodie Díaz'));
  await visible(dialog.getByText('A map folds into a satellite.', { exact: false }));
  assert.equal(await dialog.getByRole('link', { name: 'Open original publication' }).getAttribute('href'), canonical);
  assert.equal((await library()).length, 0);
  await button('No').click();
  assert.equal(await input.inputValue(), chapter);
  assert.equal((await library()).length, 0);

  await analyze(chapter);
  await dialog.getByRole('button', { name: 'Close' }).click();
  await dialog.waitFor({ state: 'hidden' });
  assert.equal((await library()).length, 0);

  await importStory(chapter);
  const [first] = await library();
  assert(first.storyId);
  assert(first.publications[0].publicationId);
  assert.equal(first.publications[0].metadata.canonicalUrl, canonical);
  await visible(inspector.getByText('No Cover Available'));
  await button('Expand details').click();
  for (const name of ['Overview', 'Publications', 'Relationships', 'Gallery']) {
    await tab(name).click();
    await visible(page.getByRole('tabpanel', { name }));
  }
  await visible(page.getByRole('tabpanel', { name: 'Gallery' }).getByText('No artwork available.', { exact: true }));
  await tab('Relationships').click();
  await visible(inspector.getByText('No verified work-to-work relationships.'));
  await visible(inspector.getByRole('link', { name: 'Paper Moons' }));
  await button('Collapse details').click();
  await button('Close').click();
  await inspector.waitFor({ state: 'hidden' });

  await button('Add to Library').click();
  await tab('Search').click();
  await visible(dialog.getByText('Already in My Library'));
  await page.getByRole('textbox', { name: 'Title or author' }).fill('élodie');
  await button('Search catalog').click();
  await visible(dialog.getByText('Already in My Library'));
  await button('Import story').click();
  await analyze(canonical + '?view_adult=true');
  await button('Yes and import to library').click();
  await dialog.waitFor({ state: 'hidden' });
  await visible(page.getByRole('status').filter({ hasText: 'already in My Library' }));
  assert.deepEqual((await library()).map(story => story.storyId), [first.storyId]);
  assert.equal((await library())[0].publications[0].publicationId, first.publications[0].publicationId);

  await importStory(ao3Works + '64099457');
  const distinct = (await library()).find(story => story.storyId !== first.storyId);
  assert(distinct, 'Second publication should be a distinct story');
  const firstCard = page.locator('[data-story-id="' + first.storyId + '"]');
  await firstCard.focus();
  await firstCard.press('Enter');
  assert.equal(await firstCard.getAttribute('aria-pressed'), 'true');
  assert.equal(await inspector.getByRole('link', { name: 'Open original on AO3' }).getAttribute('href'), canonical);

  await button('Expand details').click();
  await tab('Relationships').click();
  await visible(inspector.getByRole('list', { name: 'Stories connected by series' }));
  assert.equal(await inspector.getByRole('link', { name: 'Orbit of Paper', exact: true }).getAttribute('href'),
    ao3Works + '64099457');
  await button('Collapse details').click();

  for (const viewport of [{ width: 1360, height: 900 }, { width: 390, height: 780 }]) {
    await page.setViewportSize(viewport);
    await visible(button('Expand details'));
    assert(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth));
    const [dock, grid] = await Promise.all([
      inspector.boundingBox(), page.getByRole('region', { name: 'Library stories' }).boundingBox(),
    ]);
    assert(dock && grid && dock.y >= grid.y + grid.height - 1, 'Dock overlaps the library grid');
    await button('Expand details').click();
    await tab('Publications').click();
    await visible(inspector.getByRole('link', { name: canonical, exact: true }));
    await button('Collapse details').click();
    assert.equal(await firstCard.getAttribute('aria-pressed'), 'true');
  }
  await button('Close').click();
  await inspector.waitFor({ state: 'hidden' });
  // Remove only fixture membership to exercise adding an already indexed story.
  const fixtureDatabase = new DatabaseSync(resolve(temporary, 'catalog.db'));
  try {
    const removed = fixtureDatabase.prepare('DELETE FROM library_stories WHERE story_id = ?').run(first.storyId);
    assert.equal(removed.changes, 1);
  } finally {
    fixtureDatabase.close();
  }
  await button('Add to Library').click();
  await tab('Search').click();
  const addFromCatalog = dialog.getByRole('button', { name: 'Add to Library', exact: true });
  await addFromCatalog.click();
  await dialog.waitFor({ state: 'hidden' });
  assert((await library()).some(story => story.storyId === first.storyId &&
    story.publications[0].publicationId === first.publications[0].publicationId));
  await stopServer();
  await startServer();
  await page.reload();
  await visible(page.locator('[data-story-id="' + first.storyId + '"]'));
  const restarted = await library();
  assert.equal(restarted.length, 2);
  assert.equal(restarted.find(story => story.storyId === first.storyId).publications[0].publicationId,
    first.publications[0].publicationId);
  await button('Add to Library').click();
  await input.fill(ao3Works + '9008');
  const rateLimited = page.waitForResponse(response => response.url().endsWith('/api/v1/imports/analyze'));
  await button('Analyze').click();
  const limited = await rateLimited;
  assert.equal(limited.status(), 429);
  assert.equal(limited.headers()['retry-after'], '3665');
  assert.equal((await limited.json()).retryAfterSeconds, 3665);
  await visible(dialog.getByRole('alert').filter({ hasText: 'AO3 has rate limited requests. Try again in 1H 1M 5S.' }));
  await delay(1100);
  await input.fill(chapter);
  const blocked = page.waitForResponse(response => response.url().endsWith('/api/v1/imports/analyze'));
  await button('Analyze').click();
  const cooldown = await blocked;
  assert.equal(cooldown.status(), 429);
  const details = await cooldown.json();
  assert(details.retryAfterSeconds < 3665 && details.retryAfterSeconds > 3650);
  assert.equal(details.upstreamStatus, undefined);
  await visible(dialog.getByRole('alert').filter({ hasText: details.error }));
  assert.deepEqual(pageErrors, []);
  console.log('AO3 fixture browser workflow passed at desktop and mobile widths.');
} finally {
  await browser?.close();
  await stopServer();
  await rm(temporary, { recursive: true, force: true });
}
