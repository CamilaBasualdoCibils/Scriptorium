import { Alert, Button, Group, Loader, Paper, Stack, Text, TextInput } from '@mantine/core';
import { useState, type FormEvent } from 'react';
import { addIndexedStory, type LibraryAddition } from '../../api/catalog';
import { requestError } from '../../api/request';
import { NoCover, providerLabel } from './CatalogMetadata';
import { useCatalog } from './useCatalog';

export default function CatalogSearchTab({ active, onImport, onAdded, lastSearch, onSearch }: {
  active: boolean;
  onImport: () => void;
  onAdded: (story: LibraryAddition) => void;
  lastSearch: string | null;
  onSearch: (query: string) => void;
}) {
  const [text, setText] = useState(lastSearch ?? '');
  const [page, setPage] = useState(1);
  const [revision, setRevision] = useState(0);
  const [adding, setAdding] = useState<string | null>(null);
  const [error, setError] = useState('');
  const result = useCatalog(false, new URLSearchParams({ q: lastSearch ?? '', page: String(page) }), revision, active && lastSearch !== null);

  function search(event: FormEvent) {
    event.preventDefault();
    onSearch(text.trim());
    setPage(1);
    setRevision(value => value + 1);
    setError('');
  }

  async function add(id: string) {
    if (adding) return;
    setAdding(id);
    setError('');
    try {
      onAdded(await addIndexedStory(id));
    } catch (error) {
      setError(requestError(error));
    } finally {
      setAdding(null);
    }
  }

  return (
    <Stack>
      <Group component="form" align="end" onSubmit={search}>
        <TextInput label="Title or author" value={text} maxLength={80}
          onChange={event => setText(event.currentTarget.value)} style={{ flex: 1 }} />
        <Button type="submit">Search catalog</Button>
      </Group>
      {error && <Alert color="red" role="alert">{error}</Alert>}
      {lastSearch !== null && result.state === 'loading' && <Loader size="sm" aria-label="Searching catalog" />}
      {lastSearch !== null && result.state === 'error' && <Alert color="red" role="alert">{result.message}</Alert>}
      {lastSearch !== null && result.state === 'ready' && (
        <>
          {!result.page.stories.length && <Text c="dimmed">No stories found in the catalog.</Text>}
          {result.page.stories.map(story => (
            <Paper key={story.storyId} withBorder p="sm">
              <Group align="flex-start" wrap="nowrap">
                <NoCover compact />
                <Stack gap={4} className="catalog-text">
                  <Text fw={700}>{story.title}</Text>
                  <Text size="sm" c="dimmed">{story.authors.join(', ')}</Text>
                  <Text size="sm" c="dimmed">
                    {[...new Set(story.publications.map(publication => providerLabel(publication.metadata.providerType)))].join(' · ')}
                  </Text>
                  {story.inLibrary ? <Text size="sm" fw={600}>Already in My Library</Text> :
                    <Button size="xs" variant="light" w="fit-content" loading={adding === story.storyId}
                      disabled={adding !== null} onClick={() => void add(story.storyId)}>Add to Library</Button>}
                </Stack>
              </Group>
            </Paper>
          ))}
          {(page > 1 || result.page.nextPage) && (
            <Group>
              <Button variant="default" disabled={page === 1} onClick={() => setPage(value => value - 1)}>Previous</Button>
              <Button variant="default" disabled={!result.page.nextPage} onClick={() => setPage(value => value + 1)}>Next</Button>
            </Group>
          )}
        </>
      )}
      <Text fw={700}>If the story you are looking for was not found, import it.</Text>
      <Button w="fit-content" variant="light" onClick={onImport}>Import story</Button>
    </Stack>
  );
}
