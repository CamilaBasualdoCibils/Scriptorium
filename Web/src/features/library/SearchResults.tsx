import { Anchor, Box, Button, Card, Center, Checkbox, Group, Image, Stack, Text, Title, UnstyledButton } from '@mantine/core';
import { useState } from 'react';
import type { PublicationCandidate, SearchResultGroup } from '../../api/search';
import { publicationId, safeHttpsUrl, sourceLabels } from './publicationDisplay';

function Cover({ url }: { url?: string }) {
  const [failed, setFailed] = useState(false);
  const src = safeHttpsUrl(url);
  return (
    <Center w={{ base: 64, sm: 88 }} h={{ base: 94, sm: 128 }} bg="var(--mantine-color-default-hover)"
      style={{ overflow: 'hidden', borderRadius: 4, flexShrink: 0 }}>
      {src && !failed ? (
        <Image src={src} alt="" loading="lazy" referrerPolicy="no-referrer" onError={() => setFailed(true)}
          h="100%" w="100%" fit="cover" />
      ) : <Text size="xs" ta="center" px={4}>No Cover Available</Text>}
    </Center>
  );
}

export function SearchResults({ results, onSelect }: {
  results: SearchResultGroup[];
  onSelect: (result: SearchResultGroup) => void;
}) {
  return (
    <Stack component="ul" gap="xs" p={0} m={0} style={{ listStyle: 'none' }}>
      {results.map((result) => {
        const lead = result.publications[0];
        if (!lead) return null;
        return (
          <Box component="li" key={result.transientResultId}>
            <UnstyledButton onClick={() => onSelect(result)} w="100%" p="xs"
              style={{ border: '1px solid var(--mantine-color-default-border)', borderRadius: 8 }}>
              <Group align="flex-start" wrap="nowrap">
                <Cover key={lead.coverUrl} url={lead.coverUrl} />
                <Stack gap={4} style={{ minWidth: 0, overflowWrap: 'anywhere' }}>
                  <Text fw={700}>{lead.title}</Text>
                  {result.provisional && <Text size="xs" c="dimmed">Provisional match</Text>}
                  {lead.author && <Text size="sm" c="dimmed">{lead.author}</Text>}
                  {lead.description && <Text size="sm" lineClamp={2}>{lead.description}</Text>}
                  <Text size="sm" c="dimmed">{sourceLabels(result.publications)}</Text>
                </Stack>
              </Group>
            </UnstyledButton>
          </Box>
        );
      })}
    </Stack>
  );
}

function PublicationDetails({ candidate }: { candidate: PublicationCandidate }) {
  const { reportedPages, reportedChapters, wordCount, followerCount, favoriteCount, viewCount, rating, ratingScale, updatedAt, publishedAtUtc } = candidate.metrics;
  const metrics = [
    reportedPages && `${reportedPages.count} ${reportedPages.unit}`,
    reportedChapters === undefined ? undefined : `${reportedChapters} reported chapters`,
    wordCount === undefined ? undefined : `${wordCount} words`,
    followerCount === undefined ? undefined : `${followerCount} followers`,
    favoriteCount === undefined ? undefined : `${favoriteCount} favorites`,
    viewCount === undefined ? undefined : `${viewCount} views`,
    rating === undefined ? undefined : `Rating ${rating}${ratingScale === undefined ? '' : ` / ${ratingScale}`}`,
    updatedAt && `Updated ${updatedAt}`,
    publishedAtUtc === undefined ? undefined : `Published ${new Date(publishedAtUtc * 1000).toISOString().slice(0, 10)}`,
  ].filter(Boolean);
  const url = safeHttpsUrl(candidate.canonicalUrl);
  return (
    <Stack gap={4} ml="xl" style={{ overflowWrap: 'anywhere' }}>
      {url && <Anchor href={url} target="_blank" rel="noopener noreferrer" size="sm">{url}</Anchor>}
      {metrics.length > 0 && <Text size="sm" c="dimmed">{metrics.join(' · ')}</Text>}
    </Stack>
  );
}

export function PublicationSelection({ result, selected, onChange, onBack, onImport }: {
  result: SearchResultGroup;
  selected: string[];
  onChange: (selection: string[]) => void;
  onBack: () => void;
  onImport: (url: string) => void;
}) {
  return (
    <Stack>
      <Group><Button variant="subtle" onClick={onBack}>Back to results</Button></Group>
      <Title order={2} size="h3">{result.publications[0]?.title}</Title>
      {result.provisional && <Text size="sm" c="dimmed">Provisional match based on title and author.</Text>}
      {result.publications.map((candidate) => {
        const id = publicationId(candidate);
        const url = safeHttpsUrl(candidate.canonicalUrl);
        return (
          <Card key={id} withBorder>
            <Checkbox label={`Show details for ${sourceLabels([candidate])}`} checked={selected.includes(id)}
              onChange={(event) => onChange(event.currentTarget.checked ? [...selected, id] : selected.filter((item) => item !== id))} />
            {url && <Button variant="light" onClick={() => onImport(url)}>Import from {sourceLabels([candidate])}</Button>}
            {selected.includes(id) && <PublicationDetails candidate={candidate} />}
          </Card>
        );
      })}

    </Stack>
  );
}
