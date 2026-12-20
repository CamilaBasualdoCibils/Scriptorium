import { Button, Group, Modal, Stack, Tabs, Text, TextInput } from '@mantine/core';
import { useState } from 'react';
import SearchWorksTab from './SearchWorksTab';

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
  return (
    <Modal opened onClose={onClose} title="Add to Library" size={900}>
      <Tabs value={tab} onChange={setTab}>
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
          <SearchWorksTab active={tab === 'search'} />
        </Tabs.Panel>
      </Tabs>
    </Modal>
  );
}
