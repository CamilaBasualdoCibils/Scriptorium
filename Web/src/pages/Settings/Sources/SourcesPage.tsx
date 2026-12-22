import { Alert, Badge, Button, Card, Group, Loader, Modal, SimpleGrid, Stack, Text, Title } from '@mantine/core';
import type { FormEvent } from 'react';
import { useEffect, useRef, useState } from 'react';
import { deleteSource, listProviders, listSources, saveSource, sourceError } from '../../../api/sources';
import type { SourceInstance, SourceProvider, SourceSettings } from '../../../api/sources';
import SourceEditor from './SourceEditor';
import SettingsSaveBar from '../SettingsSaveBar';

export default function SourcesPage() {
  const [data, setData] = useState<{ providers: SourceProvider[]; sources: SourceInstance[] }>();
  const [loadError, setLoadError] = useState('');
  const [loadAttempt, setLoadAttempt] = useState(0);
  const [editor, setEditor] = useState<{ source: SourceInstance | null; settings: SourceSettings | null }>();
  const [target, setTarget] = useState<SourceInstance>();
  const [pendingDelete, setPendingDelete] = useState<SourceInstance>();
  const [saving, setSaving] = useState(false);
  const [saveError, setSaveError] = useState('');
  const saveErrorRef = useRef<HTMLDivElement>(null);
  useEffect(() => {
    if (!saveError) return;
    saveErrorRef.current?.scrollIntoView({ block: 'nearest' });
    saveErrorRef.current?.focus({ preventScroll: true });
  }, [saveError]);
  const [notice, setNotice] = useState('');

  useEffect(() => {
    const controller = new AbortController();
    Promise.all([listProviders(controller.signal), listSources(controller.signal)])
      .then(([providers, sources]) => {
        if (!controller.signal.aborted) setData({ providers, sources });
      })
      .catch((error) => {
        if (!controller.signal.aborted) setLoadError(sourceError(error));
      });
    return () => controller.abort();
  }, [loadAttempt]);

  function saved(source: SourceInstance) {
    setData((current) => current && {
      ...current,
      sources: editor?.source
        ? current.sources.map((entry) => entry.id === source.id ? source : entry)
        : [...current.sources, source],
    });
    setNotice(`Saved ${source.name}.`);
    setEditor(undefined);
  }

  const dirty = Boolean(pendingDelete || (editor && JSON.stringify(editor.source) !== JSON.stringify(editor.settings)));
  const editing = Boolean(editor || pendingDelete);

  async function save(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    if (!dirty || saving) return;
    setSaving(true);
    setSaveError('');
    try {
      if (pendingDelete) {
        await deleteSource(pendingDelete.id);
        setData((current) => current && {
          ...current, sources: current.sources.filter((entry) => entry.id !== pendingDelete.id),
        });
        setNotice(`Deleted ${pendingDelete.name}.`);
        setPendingDelete(undefined);
      } else if (editor?.settings) {
        saved(await saveSource(editor.settings, editor.source?.id));
      }
    } catch (error) {
      setSaveError(sourceError(error));
    } finally {
      setSaving(false);
    }
  }

  function openEditor(source: SourceInstance | null) {
    setSaveError('');
    setEditor({ source, settings: source });
  }

  function cancelEdit() {
    setEditor(undefined);
    setPendingDelete(undefined);
    setSaveError('');
  }

  return (
    <Stack>
      <SettingsSaveBar title="Sources" form="sources-settings" dirty={dirty} saving={saving}>
        {!!data?.sources.length && <Button variant="default" disabled={editing}
          onClick={() => openEditor(null)}>Add Source</Button>}
      </SettingsSaveBar>
      <form id="sources-settings" onSubmit={save}>
        <Stack>
          {saveError && <Alert ref={saveErrorRef} tabIndex={-1} color="red" title="Could not save source settings" role="alert">{saveError}</Alert>}
          {editor && data && (
            <Card withBorder>
              <Stack>
                <Title order={2}>{editor.source ? 'Edit Source' : 'Add Source'}</Title>
                <SourceEditor providers={data.providers} settings={editor.settings} saving={saving}
                  onChange={(settings) => setEditor({ ...editor, settings })} />
                <Group><Button variant="default" disabled={saving} onClick={cancelEdit}>Cancel</Button></Group>
              </Stack>
            </Card>
          )}
          {pendingDelete && <Alert color="orange">
            <Group justify="space-between">
              <Text>{pendingDelete.name} will be deleted when you save.</Text>
              <Button variant="default" size="xs" disabled={saving} onClick={cancelEdit}>Undo</Button>
            </Group>
          </Alert>}
        </Stack>
      </form>
      {notice && <Alert color="green" role="status" withCloseButton onClose={() => setNotice('')}>{notice}</Alert>}
      {loadError && (
        <Alert color="red" title="Could not load sources" role="alert">
          <Stack align="flex-start" gap="xs">
            <Text size="sm">{loadError}</Text>
            <Button size="xs" variant="light" onClick={() => {
              setLoadError('');
              setLoadAttempt((attempt) => attempt + 1);
            }}>Retry</Button>
          </Stack>
        </Alert>
      )}
      {!data && !loadError && <Loader size="sm" aria-label="Loading sources" />}
      {data?.sources.length === 0 && !editing && (
        <Card withBorder>
          <Stack align="flex-start">
            <Text>No sources configured.</Text>
            <Button onClick={() => openEditor(null)}>Add Source</Button>
          </Stack>
        </Card>
      )}
      {!!data?.sources.length && (
        <SimpleGrid cols={{ base: 1, md: 2, xl: 3 }}>
          {data.sources.map((source) => {
            const provider = data.providers.find((entry) => entry.type === source.providerType);
            return (
              <Card key={source.id} withBorder component="article">
                <Stack gap="sm">
                  <div>
                    <Title order={3} style={{ overflowWrap: 'anywhere' }}>{source.name}</Title>
                    <Text size="sm" c="dimmed">{provider?.displayName ?? source.providerType}
                      {source.configuration.subreddit && ` · r/${source.configuration.subreddit}`}
                    </Text>
                  </div>
                  <Group gap="xs">
                    <Badge color={source.enabled ? 'blue' : 'gray'} variant="light">
                      {source.enabled ? 'Enabled' : 'Disabled'}
                    </Badge>
                    <Badge color="gray" variant="outline">
                      {source.searchable ? 'Search enabled' : 'Search disabled'}
                    </Badge>
                  </Group>
                  <Text size="sm" c="dimmed">{source.providerType === 'reddit' && source.accessMethod === 'offline' ? 'No live retrieval' : source.retriever === 'curl' ? 'cURL' : source.retriever === 'chromium' ? 'Chromium' : 'cURL Impersonate'}
                    {source.providerType === 'reddit' && (source.accessMethod === 'official_api' ? ' · API Access' : source.accessMethod === 'devvit' ? ' · Devvit Bot' : ' · Offline')}
                  </Text>
                  {source.searchAvailability === 'blocked' && <Text size="sm" c="orange">Search blocked. Check retrieval and access settings.</Text>}
                  {source.providerType === 'ao3' ?
                    <Text size="sm">Metadata import: {source.metadataImportReady ? 'Configured' : 'Unavailable'}</Text> :
                    <Text size="sm">Acquisition: {provider?.implemented ? 'Unavailable' : 'Not implemented'}</Text>}
                  {provider?.requiresLlmParser && !source.parserProfileId &&
                    <Text size="sm" c="dimmed">Requires an LLM parser profile</Text>}
                  <Group gap="xs" mt="auto">
                    <Button size="xs" variant="default" disabled={editing} onClick={() => openEditor(source)}>Edit</Button>
                    <Button size="xs" variant="subtle" color="red" disabled={editing} onClick={() => {
                      setSaveError('');
                      setTarget(source);
                    }}>Delete</Button>
                  </Group>
                </Stack>
              </Card>
            );
          })}
        </SimpleGrid>
      )}
      {target && (
        <Modal opened onClose={() => setTarget(undefined)} title="Delete Source">
          <Stack>
            <Text>Mark {target.name} for deletion?</Text>
            <Group justify="flex-end">
              <Button variant="default" onClick={() => setTarget(undefined)}>Cancel</Button>
              <Button color="red" onClick={() => {
                setPendingDelete(target);
                setTarget(undefined);
              }}>Mark for deletion</Button>
            </Group>
          </Stack>
        </Modal>
      )}
    </Stack>
  );
}
