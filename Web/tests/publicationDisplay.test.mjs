import assert from 'node:assert/strict';
import { test } from 'node:test';
import { initialPublicationSelection, sourceLabels } from '../src/features/library/publicationDisplay.ts';

function publication(providerType, externalWorkId, count, unit = 'pages') {
  return {
    providerType, externalWorkId, title: 'Fixture title', sources: [],
    metrics: { reportedPages: count === undefined ? undefined : { count, unit } },
  };
}

test('identical page counts and single-source counts stay out of source labels', () => {
  const rr = publication('royalroad', '1', 50);
  assert.equal(sourceLabels([rr]), 'Royal Road');
  assert.equal(sourceLabels([rr, publication('reddit', '2', 50)]), 'Royal Road · Reddit');
});

test('different comparable counts group their sources and leave unknown counts unlabeled', () => {
  assert.equal(sourceLabels([
    publication('royalroad', '1', 50), publication('reddit', '2', 50),
    publication('ao3', '3', 52), publication('patreon', '4'),
  ]), 'Royal Road / Reddit (50 pages) · Archive of Our Own (52 pages) · patreon');
});

test('incompatible and unknown units do not produce count comparisons', () => {
  const rr = publication('royalroad', '1', 50, 'Royal Road pages');
  assert.equal(sourceLabels([rr, publication('reddit', '2', 51, 'print pages')]), 'Royal Road · Reddit');
  assert.equal(sourceLabels([rr, publication('reddit', '2')]), 'Royal Road · Reddit');
});

test('only a sole candidate is preselected and uses publication identity', () => {
  const rr = publication('royalroad', '1', 50);
  assert.deepEqual(initialPublicationSelection([rr]), ['royalroad:1']);
  assert.deepEqual(initialPublicationSelection([rr, publication('ao3', '1')]), []);
});
