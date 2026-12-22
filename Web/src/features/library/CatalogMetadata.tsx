import { Anchor, Badge, Center, Group, Stack, Text } from '@mantine/core';
import type { PublicationMetadata, StoryStatus } from '../../api/catalog';
import { safeHttpsUrl } from './publicationDisplay';

export const statusLabel = (status: StoryStatus | null) =>
  status === 'completed' ? 'Completed' : status === 'ongoing' ? 'Ongoing' : 'Status unknown';

export const providerLabel = (provider: string) => provider === 'ao3' ? 'AO3' : provider;

export function NoCover({ compact = false }: { compact?: boolean }) {
  return (
    <Center className={compact ? 'catalog-cover catalog-cover-compact' : 'catalog-cover'}>
      <Text size="xs" c="dimmed" ta="center">No Cover Available</Text>
    </Center>
  );
}

export function OriginalLink({ url, children }: { url: string; children: string }) {
  const href = safeHttpsUrl(url);
  return href ? <Anchor size="sm" href={href} target="_blank" rel="noopener noreferrer">{children}</Anchor> : null;
}

export function PublicationFacts({ metadata, full = false }: { metadata: PublicationMetadata; full?: boolean }) {
  const chapters = metadata.chapters === null ? null :
    `${metadata.chapters.toLocaleString()}${metadata.chapterTotal === null ? '' : ` / ${metadata.chapterTotal.toLocaleString()}`} chapters`;
  const facts = [
    providerLabel(metadata.providerType),
    statusLabel(metadata.status),
    chapters,
    metadata.wordCount === null ? null : `${metadata.wordCount.toLocaleString()} words`,
    metadata.updatedAt ? `Updated ${metadata.updatedAt}` : null,
    full && metadata.publishedAt ? `Published ${metadata.publishedAt}` : null,
    full ? metadata.language : null,
    full ? metadata.rating : null,
  ];
  const tags = [...new Set([
    ...metadata.fandoms, ...metadata.tags, ...(metadata.characters ?? []), ...(metadata.categories ?? []),
    ...metadata.characterPairings,
  ])];
  return (
    <Stack gap="xs">
      <Text size="sm" c="dimmed">{facts.filter(Boolean).join(' · ')}</Text>
      {full && metadata.warnings.length > 0 && <Text size="sm">{metadata.warnings.join(' · ')}</Text>}
      {tags.length > 0 && (
        <Group gap={5}>
          {tags.map(tag => <Badge className="catalog-tag" variant="light" color="gray" key={tag}>{tag}</Badge>)}
        </Group>
      )}
      {full && metadata.series.map(entry => (
        <OriginalLink key={entry.url} url={entry.url}>
          {entry.position === null ? `Series · ${entry.name}` : `Part ${entry.position} of ${entry.name}`}
        </OriginalLink>
      ))}
    </Stack>
  );
}
