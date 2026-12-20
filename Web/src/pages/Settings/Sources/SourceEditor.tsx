import { Fieldset, Select, Stack } from '@mantine/core';
import { useEffect, useState } from 'react';
import type { ComponentType } from 'react';
import { listRetrievers, sourceError } from '../../../api/sources';
import type { Retriever } from '../../../api/sources';
import { Alert } from '@mantine/core';
import type { ProviderType, SourceProvider, SourceSettings } from '../../../api/sources';
import SourceFormFields from './SourceFormFields';
import RedditSettings from './providers/RedditSettings';

const providerForms: Partial<Record<ProviderType, ComponentType<{
  settings: SourceSettings;
  onChange: (patch: Partial<SourceSettings>) => void;
}>>> = { reddit: RedditSettings };

export default function SourceEditor({ providers, settings, saving, onChange }: {
  providers: SourceProvider[];
  settings: SourceSettings | null;
  saving: boolean;
  onChange: (settings: SourceSettings) => void;
}) {
  const [retrievers, setRetrievers] = useState<Retriever[]>([]);
  const [error, setError] = useState('');
  useEffect(() => {
    const controller = new AbortController();
    listRetrievers(controller.signal).then(setRetrievers).catch((failure) => {
      if (!controller.signal.aborted) setError(sourceError(failure));
    });
    return () => controller.abort();
  }, []);
  const provider = providers.find((entry) => entry.type === settings?.providerType);
  const ProviderFields = provider ? providerForms[provider.type] : undefined;

  function chooseProvider(value: string | null) {
    const next = providers.find((entry) => entry.type === value);
    if (!next || next.type === settings?.providerType) return;
    onChange({ providerType: next.type, name: settings?.name ?? '', enabled: false,
      searchable: false, retriever: 'curl', accessMethod: 'public_web', configuration: {} });
  }

  function update(patch: Partial<SourceSettings>) {
    if (settings) onChange({ ...settings, ...patch });
  }

  return (
    <Fieldset disabled={saving} variant="unstyled">
      <Stack>
        <Select label="Provider" placeholder="Select a provider" required
          value={settings?.providerType ?? null} onChange={chooseProvider}
          data={providers.map(({ type, displayName }) => ({ value: type, label: displayName }))} />
        {settings && provider && <SourceFormFields provider={provider} settings={settings} onChange={update} />}
        {error && <Alert color="red">{error}</Alert>}
        {settings && <Select label="Retriever" value={settings.retriever} allowDeselect={false}
          description={retrievers.some((entry) => entry.id === settings.retriever && !entry.available)
            ? 'The selected retriever is unavailable in this build.' : undefined}
          data={retrievers.map((entry) => ({ value: entry.id, label: entry.name + (entry.available ? '' : ' (Unavailable)'), disabled: !entry.available }))}
          onChange={(value) => { if (value) update({ retriever: value }); }} />}
        {settings && ProviderFields && <ProviderFields settings={settings} onChange={update} />}
      </Stack>
    </Fieldset>
  );
}
