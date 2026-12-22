import { Alert, Badge, Button, Card, Fieldset, Group, Loader, Select, SimpleGrid, Stack, Switch, Text, TextInput, Title } from '@mantine/core';
import { useEffect, useState } from 'react';
import type { FormEvent } from 'react';
import { inferenceProviderTypes, loadInferenceSettings, saveInferenceSettings } from '../../../api/inferenceSettings';
import type { InferenceProvider, InferenceSettings } from '../../../api/inferenceSettings';
import { requestError } from '../../../api/request';
import SettingsSaveBar from '../SettingsSaveBar';

const providerOptions = Object.entries(inferenceProviderTypes).map(([value, label]) => ({ value, label }));

function defaultProvider(): InferenceProvider {
  const id = Array.from(crypto.getRandomValues(new Uint8Array(16)), (byte) => byte.toString(16).padStart(2, '0')).join('');
  return { id, type: 'ollama', name: '', endpoint: '', timeoutSeconds: 120, maxConcurrentRequests: 1, enabled: false, tasks: [], searchModel: '' };
}

export default function InferencePage() {
  const [saved, setSaved] = useState<InferenceSettings>();
  const [providers, setProviders] = useState<InferenceProvider[]>([]);
  const [expanded, setExpanded] = useState<string>();
  const [loadingError, setLoadingError] = useState('');
  const [loadAttempt, setLoadAttempt] = useState(0);
  const [saveError, setSaveError] = useState('');
  const [saving, setSaving] = useState(false);
  const [notice, setNotice] = useState(false);
  const dirty = Boolean(saved && JSON.stringify(saved.providers) !== JSON.stringify(providers));

  useEffect(() => {
    const controller = new AbortController();
    loadInferenceSettings(controller.signal).then((settings) => {
      if (controller.signal.aborted) return;
      setSaved(settings);
      setProviders(settings.providers);
    }).catch((error) => {
      if (!controller.signal.aborted) setLoadingError(requestError(error));
    });
    return () => controller.abort();
  }, [loadAttempt]);

  function update(id: string, patch: Partial<InferenceProvider>) {
    setNotice(false);
    setProviders((current) => current.map((entry) => entry.id === id ? { ...entry, ...patch } : entry));
  }

  async function save(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    if (!saved || !dirty || saving) return;
    setSaving(true);
    setSaveError('');
    setNotice(false);
    try {
      const settings = await saveInferenceSettings({
        revision: saved.revision,
        providers: providers.map((provider) => ({
          ...provider, name: provider.name.trim(), endpoint: provider.endpoint.trim(),
        })),
      });
      setSaved(settings);
      setProviders(settings.providers);
      setNotice(true);
    } catch (error) {
      setSaveError(requestError(error));
    } finally {
      setSaving(false);
    }
  }

  return (
    <Stack>
      <SettingsSaveBar title="Inference" form="inference-settings" dirty={dirty} saving={saving}>
        <Button variant="default" disabled={!saved || saving || providers.length >= 100} onClick={() => {
          const provider = defaultProvider();
          setNotice(false);
          setProviders((current) => [...current, provider]);
          setExpanded(provider.id);
        }}>Add Provider</Button>
      </SettingsSaveBar>
      <Text c="dimmed" size="sm">Manage inference providers and choose which tasks they may perform.</Text>
      {notice && <Alert color="green" role="status">Inference settings saved.</Alert>}
      {saveError && <Alert color="red" role="alert">{saveError}</Alert>}
      {loadingError && (
        <Alert color="red" title="Could not load inference settings" role="alert">
          <Group justify="space-between">
            <Text size="sm">{loadingError}</Text>
            <Button size="xs" variant="light" onClick={() => {
              setLoadingError('');
              setLoadAttempt((attempt) => attempt + 1);
            }}>Retry</Button>
          </Group>
        </Alert>
      )}
      {!saved && !loadingError && <Loader size="sm" aria-label="Loading inference settings" />}
      {saved && providers.length === 0 && <Card withBorder><Text>No inference providers configured.</Text></Card>}
      <form id="inference-settings" onSubmit={save}>
        <Stack>
          {providers.map((provider) => (
            <Card key={provider.id} withBorder>
              <Stack>
                <Group justify="space-between">
                  <div>
                    <Title order={2} size="h4">{provider.name || 'New inference provider'}</Title>
                    <Text size="sm" c="dimmed" style={{ overflowWrap: 'anywhere' }}>
                      {inferenceProviderTypes[provider.type]}{provider.endpoint && ` · ${provider.endpoint}`}
                    </Text>
                  </div>
                  <Group gap="xs">
                    <Badge variant="light" color={provider.enabled ? 'blue' : 'gray'}>
                      {provider.enabled ? 'Enabled preference' : 'Disabled'}
                    </Badge>
                    {provider.tasks.includes('searching') && <Badge variant="outline">Searching</Badge>}
                    <Button size="xs" variant="default" disabled={saving}
                      onClick={() => setExpanded(expanded === provider.id ? undefined : provider.id)}>
                      {expanded === provider.id ? 'Collapse' : 'Edit'}
                    </Button>
                    <Button size="xs" variant="subtle" color="red" disabled={saving} onClick={() => {
                      setNotice(false);
                      setProviders((current) => current.filter((entry) => entry.id !== provider.id));
                    }}>Remove</Button>
                  </Group>
                </Group>
                {expanded === provider.id && (
                  <Fieldset variant="unstyled" disabled={saving}>
                    <Stack>
                      <Select label="Provider type" data={providerOptions} allowDeselect={false} value={provider.type}
                        onChange={(type) => {
                          if (type && Object.hasOwn(inferenceProviderTypes, type))
                            update(provider.id, { type: type as InferenceProvider['type'] });
                        }} />
                      <TextInput label="Name" required maxLength={200} value={provider.name}
                        onChange={(event) => update(provider.id, { name: event.currentTarget.value })} />
                      <TextInput label="Endpoint" type="url" required maxLength={512}
                        placeholder={provider.type === 'ollama' ? 'http://127.0.0.1:11434' : 'http://localhost:8080/v1'}
                        value={provider.endpoint} onChange={(event) => update(provider.id, { endpoint: event.currentTarget.value })} />
                      <SimpleGrid cols={{ base: 1, sm: 2 }}>
                        <TextInput label="Request timeout (seconds)" type="number" min={1} max={3600} required
                          value={provider.timeoutSeconds || ''}
                          onChange={(event) => update(provider.id, { timeoutSeconds: Number(event.currentTarget.value) })} />
                        <TextInput label="Maximum concurrent requests" type="number" min={1} max={100} required
                          value={provider.maxConcurrentRequests || ''}
                          onChange={(event) => update(provider.id, { maxConcurrentRequests: Number(event.currentTarget.value) })} />
                      </SimpleGrid>
                      <Title order={3} size="h5">Tasks</Title>
                      <Switch label="Searching" checked={provider.tasks.includes('searching')}
                        onChange={(event) => update(provider.id, { tasks: event.currentTarget.checked ? [...provider.tasks, 'searching'] : provider.tasks.filter(task => task !== 'searching') })} />
                      {provider.tasks.includes('searching') && (
                        <TextInput label="Search model" required placeholder="qwen3:4b-instruct" maxLength={150}
                          description="Reddit discovery uses one enabled local Ollama provider with a tool-capable model."
                          value={provider.searchModel} onChange={(event) => update(provider.id, { searchModel: event.currentTarget.value })} />
                      )}
                      {provider.type === 'ollama' && <>
                        <Switch label="Story analysis" checked={provider.tasks.includes('story_analysis')}
                          onChange={event => update(provider.id, { tasks: event.currentTarget.checked
                            ? [...provider.tasks, 'story_analysis'] : provider.tasks.filter(task => task !== 'story_analysis') })} />
                        {provider.tasks.includes('story_analysis') && <TextInput label="Story analysis model" required maxLength={150}
                          value={provider.storyModel ?? ''} onChange={event => update(provider.id, { storyModel: event.currentTarget.value })} />}
                      </>}
                      <Switch label="Enabled" checked={provider.enabled}
                        onChange={(event) => update(provider.id, { enabled: event.currentTarget.checked })} />
                    </Stack>
                  </Fieldset>
                )}
              </Stack>
            </Card>
          ))}
        </Stack>
      </form>
    </Stack>
  );
}
