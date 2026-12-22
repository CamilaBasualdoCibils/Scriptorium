import { Alert, Badge, Button, Card, Group, Loader, Modal, Select, SimpleGrid, Stack, Text, Title } from '@mantine/core';
import type { FormEvent } from 'react';
import { useEffect, useRef, useState } from 'react';
import { deleteSource, listProviders, listSources, saveSource, sourceError, listProviderConfigurations, resolveProviderConfiguration } from '../../../api/sources';
import type { SourceInstance, SourceProvider, SourceSettings } from '../../../api/sources';
import SourceEditor from './SourceEditor';
import SettingsSaveBar from '../SettingsSaveBar';

export default function SourcesPage() {
  const [data, setData] = useState<{ providers: SourceProvider[]; sources: SourceInstance[] }>();
  const [loadError, setLoadError] = useState('');
  const [loadAttempt, setLoadAttempt] = useState(0);
  const [editor, setEditor] = useState<{ source: SourceInstance | null; settings: SourceSettings | null }>();
  const [target, setTarget] = useState<SourceInstance>();
  const [resolution, setResolution] = useState<{ id: string; choices: SourceInstance[]; choice?: string }>();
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
    setLoadAttempt(attempt => attempt + 1);
    setEditor(undefined);
  }

  const dirty = Boolean(resolution?.choice || pendingDelete || (editor && JSON.stringify(editor.source) !== JSON.stringify(editor.settings)));
  const editing = Boolean(editor || pendingDelete || resolution);

  async function save(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    if (!dirty || saving) return;
    setSaving(true);
    setSaveError('');
    try {
      if (resolution?.choice) {
        const updated = await resolveProviderConfiguration(resolution.id, resolution.choice);
        setResolution(undefined);
        setNotice(`Resolved ${updated.name} configuration.`);
        setLoadAttempt(attempt => attempt + 1);
      } else if (pendingDelete) {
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
    setResolution(undefined);
    setPendingDelete(undefined);
    setSaveError('');
  }

  const availableProviders = data?.providers.filter(type => !data.sources.some(source => source.providerType === type.type));
  async function openResolution(source: SourceInstance) {
    setSaveError('');
    try {
      setResolution({ id: source.id, choices: await listProviderConfigurations(source.id) });
    } catch (error) {
      setSaveError(sourceError(error));
    }
  }

  return (
    <Stack>
      <SettingsSaveBar title="Providers" form="sources-settings" dirty={dirty} saving={saving}>
        {!!data?.sources.length && !!availableProviders?.length && <Button variant="default" disabled={editing}
          onClick={() => openEditor(null)}>Add Provider</Button>}
      </SettingsSaveBar>
      <form id="sources-settings" onSubmit={save}>
        <Stack>
          {saveError && <Alert ref={saveErrorRef} tabIndex={-1} color="red" title="Could not save source settings" role="alert">{saveError}</Alert>}
          {editor && data && (
            <Card withBorder>
              <Stack>
                <Title order={2}>{editor.source ? 'Edit Provider' : 'Add Provider'}</Title>
                <SourceEditor providers={editor.source ? data.providers : availableProviders ?? []} settings={editor.settings} saving={saving} editing={editor.source !== null}
                  onChange={(settings) => setEditor({ ...editor, settings })} />
                <Group><Button variant="default" disabled={saving} onClick={cancelEdit}>Cancel</Button></Group>
              </Stack>
            </Card>
          )}
          {resolution && <Card withBorder>
            <Stack>
              <Title order={2}>Resolve provider configuration</Title>
              <Text>Choose the saved connection to use for this platform. All discovery sources will use the selected connection.</Text>
              <Select label="Saved configuration" value={resolution.choice ?? null} disabled={saving}
                data={resolution.choices.map((entry, index) => ({
                  value: entry.id,
                  label: `${index + 1}. ${entry.savedConfigurationName || entry.name} · ${entry.accessMethod} · ${entry.retriever}${entry.configuration.devvitEndpoint ? ` · ${entry.configuration.devvitEndpoint}` : ''}`,
                }))}
                onChange={choice => setResolution({ ...resolution, choice: choice ?? undefined })} />
              <Group><Button variant="default" disabled={saving} onClick={cancelEdit}>Cancel</Button></Group>
            </Stack>
          </Card>}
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
            <Text>No providers configured.</Text>
            <Button onClick={() => openEditor(null)}>Add Provider</Button>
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

                    </Text>
                  </div>
                  <Group gap="xs">
                    <Badge color={source.enabled ? 'blue' : 'gray'} variant="light">
                      {source.enabled ? 'Enabled' : 'Disabled'}
                    </Badge>
                  </Group>
                  <Text size="sm" c="dimmed">{source.providerType === 'reddit' && source.accessMethod === 'offline' ? 'No live retrieval' : source.retriever === 'curl' ? 'cURL' : source.retriever === 'chromium' ? 'Chromium' : 'cURL Impersonate'}
                    {source.providerType === 'reddit' && (source.accessMethod === 'official_api' ? ' · API Access' : source.accessMethod === 'devvit' ? ' · Devvit Bot' : ' · Offline')}
                  </Text>
                  {source.configurationConflict && <Text size="sm" c="orange">Several saved connections exist. Choose one to enable this platform.</Text>}
                  {source.providerType === 'ao3' ?
                    <Text size="sm">Metadata import: {source.metadataImportReady ? 'Configured' : 'Unavailable'}</Text> :
                    <Text size="sm">Acquisition: {provider?.implemented ? 'Unavailable' : 'Not implemented'}</Text>}
                  <Group gap="xs" mt="auto">
                    {source.configurationConflict ?
                      <Button size="xs" disabled={editing} onClick={() => void openResolution(source)}>Resolve configuration</Button> :
                      <Button size="xs" variant="default" disabled={editing} onClick={() => openEditor(source)}>Edit</Button>}
                    <Button size="xs" variant="subtle" color="red" disabled={editing || source.configurationConflict} onClick={() => {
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
        <Modal opened onClose={() => setTarget(undefined)} title="Delete Provider">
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
