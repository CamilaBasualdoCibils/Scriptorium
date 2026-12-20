import { Alert, Button, Group, Loader, Modal, Select, Stack, Tabs, Text, TextInput } from '@mantine/core';
import { useEffect, useState } from 'react';
import { listSources, sourceError } from '../../api/sources';
import type { SourceInstance } from '../../api/sources';

function isPublicationUrl(value: string): boolean {
  const candidate = value.trim();
  if (!/^https?:\/\/[^/\s]/i.test(candidate) || /[\s\\]/.test(candidate)) return false;
  try {
    return Boolean(new URL(candidate).hostname);
  } catch {
    return false;
  }
}

export default function AddToLibraryDialog({ onClose }: { onClose: () => void }) {
  const [tab, setTab] = useState<string | null>('url');
  const [url, setUrl] = useState('');
  const [urlTouched, setUrlTouched] = useState(false);
  const [query, setQuery] = useState('');
  const [source, setSource] = useState<string | null>(null);
  const [sources, setSources] = useState<SourceInstance[]>();
  const [error, setError] = useState('');

  useEffect(() => {
    if (tab !== 'search') return;
    const controller = new AbortController();
    listSources(controller.signal).then((entries) => {
      if (controller.signal.aborted) return;
      const eligible = entries.filter((entry) => entry.eligibleForFutureSearch);
      setSources(eligible);
      setSource((selected) => eligible.some((entry) => entry.id === selected) ? selected : null);
    }).catch((failure) => {
      if (!controller.signal.aborted) setError(sourceError(failure));
    });
    return () => controller.abort();
  }, [tab]);

  return (
    <Modal opened onClose={onClose} title="Add to Library">
      <Tabs value={tab} onChange={(next) => {
        if (next === 'search') {
          setError('');
          setSources(undefined);
        }
        setTab(next);
      }}>
        <Tabs.List>
          <Tabs.Tab value="url">From URL</Tabs.Tab>
          <Tabs.Tab value="search">Search</Tabs.Tab>
        </Tabs.List>
        <Tabs.Panel value="url" pt="md">
          <Stack>
            <TextInput label="Story or publication URL" type="url" placeholder="https://example.com/story"
              value={url} onChange={(event) => setUrl(event.currentTarget.value)} onBlur={() => setUrlTouched(true)}
              error={urlTouched && url.trim() && !isPublicationUrl(url) ? 'Enter a valid HTTP or HTTPS URL.' : undefined} />
            <Text size="sm" c="dimmed">URL import is not implemented yet.</Text>
            <Group justify="flex-end"><Button disabled>Continue</Button></Group>
          </Stack>
        </Tabs.Panel>
        <Tabs.Panel value="search" pt="md">
          <Stack>
            <TextInput label="Search for a work" type="search" value={query}
              onChange={(event) => setQuery(event.currentTarget.value)} />
            {error && <Alert color="red" role="alert">{error}</Alert>}
            {!sources && !error && tab === 'search' && <Loader size="sm" aria-label="Loading sources" />}
            <Select label="Source" placeholder={sources?.length === 0 ? 'No eligible sources' : 'All eligible sources'}
              clearable disabled={!sources?.length} value={source} onChange={setSource}
              data={sources?.map((entry) => ({ label: entry.name, value: entry.id })) ?? []} />
            <Text size="sm" c="dimmed">Search is not implemented yet.</Text>
          </Stack>
        </Tabs.Panel>
      </Tabs>
    </Modal>
  );
}
