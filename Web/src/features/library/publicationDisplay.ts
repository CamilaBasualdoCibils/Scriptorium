import type { PublicationCandidate } from '../../api/search';

const providerNames: Record<string, string> = {
  ao3: 'Archive of Our Own',
  royalroad: 'Royal Road',
  reddit: 'Reddit',
};

export function publicationId(candidate: PublicationCandidate) {
  return `${candidate.providerType}:${candidate.externalWorkId}`;
}

function sourceLabel(candidate: PublicationCandidate) {
  const provider = providerNames[candidate.providerType] ?? candidate.providerType;
  const names = candidate.sources.map(({ name }) => name).filter((name) => name !== provider);
  return names.length ? `${provider} (${names.join(', ')})` : provider;
}

export function sourceLabels(publications: PublicationCandidate[]) {
  const pages = publications.flatMap((candidate) => candidate.metrics.reportedPages ?? []);
  if (pages.some(({ unit }) => !unit.trim()) || new Set(pages.map(({ unit }) => unit)).size !== 1 || new Set(pages.map(({ count }) => count)).size < 2)
    return publications.map(sourceLabel).join(' · ');

  const groups = new Map<number | undefined, string[]>();
  for (const candidate of publications) {
    const count = candidate.metrics.reportedPages?.count;
    const labels = groups.get(count) ?? [];
    labels.push(sourceLabel(candidate));
    groups.set(count, labels);
  }
  return Array.from(groups, ([count, labels]) =>
    `${labels.join(' / ')}${count === undefined ? '' : ` (${count} ${pages[0].unit})`}`).join(' · ');
}

export function safeHttpsUrl(value?: string) {
  if (!value) return undefined;
  try {
    const url = new URL(value);
    return url.protocol === 'https:' && !url.username && !url.password ? url.href : undefined;
  } catch {
    return undefined;
  }
}

export function initialPublicationSelection(publications: PublicationCandidate[]): string[] {
  return publications.length === 1 ? [publicationId(publications[0])] : [];
}
