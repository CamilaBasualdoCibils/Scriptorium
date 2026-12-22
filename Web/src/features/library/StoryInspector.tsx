import { Alert, Button, Group, Loader, Paper, Stack, Tabs, Text, Title } from '@mantine/core';
import { useEffect, useState } from 'react';
import { listRelationships, type Story, type StoryRelationships } from '../../api/catalog';
import { requestError } from '../../api/request';
import { NoCover, OriginalLink, providerLabel, PublicationFacts, statusLabel } from './CatalogMetadata';

function Relationships({ story }: { story: Story }) {
  const [data, setData] = useState<StoryRelationships>();
  const [error, setError] = useState('');
  const series = [...new Map(story.publications.flatMap(publication => publication.metadata.series)
    .map(entry => [entry.url, entry])).values()];
  useEffect(() => {
    const controller = new AbortController();
    listRelationships(story.storyId, controller.signal)
      .then(result => { if (!controller.signal.aborted) setData(result); })
      .catch(error => { if (!controller.signal.aborted) setError(requestError(error)); });
    return () => controller.abort();
  }, [story.storyId]);

  return (
    <Stack gap="xs">
      {error ? <Alert color="red" role="alert">{error}</Alert> : !data ?
        <Loader size="sm" aria-label="Loading relationships" /> : data.links.length === 0 ?
          <Text size="sm" c="dimmed">No verified work-to-work relationships.</Text> : (
            <Stack component="ul" aria-label="Stories connected by series" m={0} p={0} gap="xs" className="series-links">
              {data.links.map(link => (
                <Group component="li" key={`${link.storyId}:${link.seriesUrl}`} gap="xs">
                  <Text size="sm" fw={600}>{story.title}</Text>
                  <Text size="sm" c="dimmed">shares series</Text>
                  <OriginalLink url={link.seriesUrl}>{link.seriesName}</OriginalLink>
                  <Text size="sm" c="dimmed">with →</Text>
                  <OriginalLink url={link.originalUrl}>{link.title}</OriginalLink>
                </Group>
              ))}
            </Stack>
          )}
      {data?.truncated && <Text size="sm" c="dimmed">Showing the first 40 series connections.</Text>}
      {series.length > 0 && (
        <Stack component="ul" aria-label="Series memberships" m={0} p={0} gap="xs" className="series-links">
          {series.map(entry => (
            <Group component="li" key={entry.url} gap="xs">
              <Text size="sm" fw={600}>{story.title}</Text>
              <Text size="sm" c="dimmed">{entry.position === null ? 'belongs to series →' : `part ${entry.position} of series →`}</Text>
              <OriginalLink url={entry.url}>{entry.name}</OriginalLink>
            </Group>
          ))}
        </Stack>
      )}
    </Stack>
  );
}

export default function StoryInspector({ story, expanded, onExpand, onClose }: {
  story: Story;
  expanded: boolean;
  onExpand: () => void;
  onClose: () => void;
}) {
  const primary = story.publications[0]?.metadata;
  const [tab, setTab] = useState<string | null>('overview');
  const publicationLinks = story.publications.map(({ publicationId, metadata }) => (
    <OriginalLink key={publicationId} url={metadata.canonicalUrl}>
      {`Open original on ${providerLabel(metadata.providerType)}`}
    </OriginalLink>
  ));
  return (
    <Paper withBorder component="section" aria-label="Story details" p="md"
      className={expanded ? 'story-inspector story-inspector-expanded' : 'story-inspector'}>
      <Group justify="space-between" mb="sm">
        <Text fw={600}>Story details</Text>
        <Group gap="xs">
          <Button size="compact-sm" variant="default" aria-expanded={expanded} onClick={onExpand}>
            {expanded ? 'Collapse details' : 'Expand details'}
          </Button>
          <Button size="compact-sm" variant="subtle" onClick={onClose}>Close</Button>
        </Group>
      </Group>
      <div className="story-inspector-body" tabIndex={0} aria-label="Story metadata">
        <Stack>
          <div className="catalog-details">
            <NoCover compact={!expanded} />
            <Stack gap="xs" className="catalog-text">
              <Title order={2}>{story.title}</Title>
              {story.authors.length > 0 && <Text>{story.authors.join(', ')}</Text>}
              {primary ? <PublicationFacts metadata={primary} /> : <Text size="sm">{statusLabel(story.status)}</Text>}
              {story.description && <Text size="sm" className="catalog-summary">{story.description}</Text>}
              <Text size="sm" c="dimmed">{story.publications.length} {story.publications.length === 1 ? 'publication' : 'publications'}</Text>
              <Group gap="sm">{publicationLinks}</Group>
            </Stack>
          </div>
          {expanded && (
            <Tabs value={tab} onChange={setTab}>
              <Tabs.List>
                <Tabs.Tab value="overview">Overview</Tabs.Tab>
                <Tabs.Tab value="publications">Publications</Tabs.Tab>
                <Tabs.Tab value="relationships">Relationships</Tabs.Tab>
                <Tabs.Tab value="gallery">Gallery</Tabs.Tab>
              </Tabs.List>
              <Tabs.Panel value="overview" pt="md">
                <Stack gap="sm">
                  {primary && <PublicationFacts metadata={primary} full />}
                  <Text size="sm" c="dimmed">No artwork available.</Text>
                </Stack>
              </Tabs.Panel>
              <Tabs.Panel value="publications" pt="md">
                <Stack gap="sm">
                  {story.publications.map(({ publicationId, metadata }) => (
                    <Paper key={publicationId} withBorder p="sm">
                      <Stack gap="xs" className="catalog-text">
                        <Text fw={600}>{metadata.title}</Text>
                        <OriginalLink url={metadata.canonicalUrl}>{metadata.canonicalUrl}</OriginalLink>
                        <PublicationFacts metadata={metadata} full />
                        {metadata.description && <Text size="sm" className="catalog-summary">{metadata.description}</Text>}
                      </Stack>
                    </Paper>
                  ))}
                </Stack>
              </Tabs.Panel>
              <Tabs.Panel value="relationships" pt="md">
                {tab === 'relationships' && <Relationships story={story} />}
              </Tabs.Panel>
              <Tabs.Panel value="gallery" pt="md">
                <Text size="sm" c="dimmed">No artwork available.</Text>
              </Tabs.Panel>
            </Tabs>
          )}
        </Stack>
      </div>
    </Paper>
  );
}
