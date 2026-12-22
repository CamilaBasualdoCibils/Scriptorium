import { Alert, Button, Group, Loader, Select, SimpleGrid, Stack, Text, TextInput, Title, UnstyledButton } from '@mantine/core';
import { useDebouncedValue, useDisclosure } from '@mantine/hooks';
import { useRef, useState } from 'react';
import type { LibraryAddition, Story } from '../api/catalog';
import AddToLibraryDialog from '../features/library/AddToLibraryDialog';
import { NoCover, statusLabel } from '../features/library/CatalogMetadata';
import StoryInspector from '../features/library/StoryInspector';
import { useCatalog } from '../features/library/useCatalog';
import '../features/library/catalog.css';

export default function LibraryPage() {
  const [opened, { open, close }] = useDisclosure(false);
  const [selected, setSelected] = useState<Story | null>(null);
  const [expanded, setExpanded] = useState(false);
  const [text, setText] = useState('');
  const [query] = useDebouncedValue(text, 180);
  const [status, setStatus] = useState('');
  const [sort, setSort] = useState('recent');
  const [page, setPage] = useState(1);
  const [revision, setRevision] = useState(0);
  const [notice, setNotice] = useState('');
  const [lastSearch, setLastSearch] = useState<string | null>(null);
  const grid = useRef<HTMLDivElement>(null);
  const results = useCatalog(true, new URLSearchParams({ q: query.trim(), status, sort, page: String(page) }), revision);

  function showStory(story: Story) {
    setSelected(story);
    setExpanded(false);
  }

  function added(story: LibraryAddition) {
    setText('');
    setStatus('');
    setPage(1);
    setRevision(value => value + 1);
    setNotice(story.alreadyInLibrary ? `${story.title} is already in My Library.` : `${story.title} added to My Library.`);
    showStory(story);
    close();
  }

  function closeInspector() {
    setSelected(null);
    setExpanded(false);
    requestAnimationFrame(() => {
      const card = grid.current?.querySelector<HTMLButtonElement>('[data-story-id="' + selected?.storyId + '"]');
      (card ?? grid.current)?.focus({ preventScroll: true });
    });
  }

  return (
    <div className="catalog-library">
      <Stack gap="sm">
        <Group justify="space-between" align="center">
          <div>
            <Title order={1}>My Library</Title>
            {results.state === 'ready' && (
              <Text size="sm" c="dimmed">
                {results.page.libraryCount} {results.page.libraryCount === 1 ? 'story' : 'stories'}
              </Text>
            )}
          </div>
          <Button onClick={open}>Add to Library</Button>
        </Group>
        {notice && <Text size="sm" role="status" className="catalog-text">{notice}</Text>}
        {!expanded && (
          <div className="library-filters">
            <TextInput label="Search your library" placeholder="Title or author" value={text} maxLength={80}
              onChange={event => { setText(event.currentTarget.value); setPage(1); }} />
            <Select label="Status" data={[
              { value: '', label: 'All' }, { value: 'ongoing', label: 'Ongoing' }, { value: 'completed', label: 'Completed' },
            ]} allowDeselect={false} value={status} onChange={value => { setStatus(value ?? ''); setPage(1); }} />
            <Select label="Sort" data={[
              { value: 'recent', label: 'Recently updated' }, { value: 'title', label: 'Title A–Z' },
            ]} allowDeselect={false} value={sort} onChange={value => { setSort(value ?? 'recent'); setPage(1); }} />
          </div>
        )}
      </Stack>
      <div ref={grid} hidden={expanded} className="library-grid-scroll" role="region" tabIndex={0} aria-label="Library stories">
        {results.state === 'loading' && <Loader aria-label="Loading library" size="sm" />}
        {results.state === 'error' && <Alert color="red" role="alert">{results.message}</Alert>}
        {results.state === 'ready' && (
          <Stack>
            {results.page.stories.length === 0 && (
              <Text c="dimmed">{results.page.libraryCount ? 'No stories match these filters.' : 'Your library is empty.'}</Text>
            )}
            <SimpleGrid cols={{ base: 2, sm: 3, lg: 4 }} spacing="md">
              {results.page.stories.map(story => (
                <UnstyledButton key={story.storyId} className="library-card" data-story-id={story.storyId}
                  aria-pressed={selected?.storyId === story.storyId} onClick={() => showStory(story)}>
                  <NoCover />
                  <Text fw={700} mt="xs" lineClamp={2}>{story.title}</Text>
                  {story.authors.length > 0 && <Text size="sm" c="dimmed" lineClamp={1}>{story.authors.join(', ')}</Text>}
                  <Text size="xs" c="dimmed" mt={4}>{statusLabel(story.status)}</Text>
                </UnstyledButton>
              ))}
            </SimpleGrid>
            {(page > 1 || results.page.nextPage) && (
              <Group>
                <Button variant="default" disabled={page === 1} onClick={() => setPage(value => value - 1)}>Previous</Button>
                <Button variant="default" disabled={!results.page.nextPage} onClick={() => setPage(value => value + 1)}>Next</Button>
              </Group>
            )}
          </Stack>
        )}
      </div>
      {selected && (
        <StoryInspector key={selected.storyId} story={selected} expanded={expanded} onExpand={() => setExpanded(value => !value)} onClose={closeInspector} />
      )}
      {opened && <AddToLibraryDialog onClose={close} onAdded={added} lastSearch={lastSearch} onSearch={setLastSearch} />}
    </div>
  );
}
