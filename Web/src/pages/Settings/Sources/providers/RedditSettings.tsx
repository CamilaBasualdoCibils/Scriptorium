import { Select, Text, TextInput, PasswordInput } from '@mantine/core';
import { useEffect, useState } from 'react';
import { loadInferenceSettings } from '../../../../api/inferenceSettings';
import type { InferenceProvider } from '../../../../api/inferenceSettings';
import type { SourceSettings } from '../../../../api/sources';

export default function RedditSettings({ settings, onChange }: {
  settings: SourceSettings;
  onChange: (patch: Partial<SourceSettings>) => void;
}) {
  const configuration = settings.configuration;
  const [models, setModels] = useState<InferenceProvider[]>([]);
  const [failed, setFailed] = useState(false);
  useEffect(() => {
    const abort = new AbortController();
    loadInferenceSettings(abort.signal).then(({ providers }) => {
      if (!abort.signal.aborted) setModels(providers.filter(provider =>
        provider.enabled && provider.type === 'ollama' && provider.storyModel && provider.tasks.includes('story_analysis')));
    }).catch(() => { if (!abort.signal.aborted) setFailed(true); });
    return () => abort.abort();
  }, []);
  const storyInference = settings.storyInferenceId ?? '';

  return (
    <>
      <Select label="Access method" allowDeselect={false} value={settings.accessMethod}
        data={[{value: 'offline', label: 'Offline'}, {value: 'official_api', label: 'API Access'}, {value: 'devvit', label: 'Devvit Bot'}]}
        onChange={(value) => { if (value) onChange({ accessMethod: value }); }} />
      <Text size="sm" c="dimmed">{settings.accessMethod === 'official_api'
        ? 'Approved OAuth bearer token and identifying user agent are configured in the backend environment.'
        : settings.accessMethod === 'devvit' ? 'Uses the approved Devvit external HTTPS endpoint via standard cURL.' : 'Offline. Legacy Public Web configurations require reconfiguration for live Reddit search.'}</Text>
      {settings.accessMethod === 'devvit' && <>
        <TextInput label="Devvit endpoint" placeholder="https://app-installation-external.devvit.net" required
          value={configuration.devvitEndpoint ?? ''} onChange={(event) => onChange({ configuration: { ...configuration, devvitEndpoint: event.currentTarget.value } })} />
        <PasswordInput label="Managed token" placeholder={settings.devvitTokenConfigured ? 'Saved token — enter replacement' : 'devvit_at_…'}
          value={configuration.devvitToken ?? ''} onChange={(event) => onChange({ configuration: { ...configuration, devvitToken: event.currentTarget.value } })} />
      </>}
      {settings.accessMethod !== 'offline' && <Select label="Story analysis model"
        value={storyInference || 'metadata'} allowDeselect={false}
        description={failed ? 'Could not load inference providers.' : 'Optional. Verify narrative evidence from the selected Reddit post before previewing its metadata.'}
        data={[{ value: 'metadata', label: 'Metadata only' },
          ...models.map(model => ({ value: model.id, label: `${model.name} · ${model.storyModel}` })),
          ...(storyInference && !models.some(model => model.id === storyInference)
            ? [{ value: storyInference, label: 'Saved model unavailable', disabled: true }] : [])]}
        onChange={value => onChange({ storyInferenceId: value === 'metadata' ? null : value })} />}
    </>
  );
}
