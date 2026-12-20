import { Fieldset, Select, Stack } from '@mantine/core';
import type { ComponentType } from 'react';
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
  const provider = providers.find((entry) => entry.type === settings?.providerType);
  const ProviderFields = provider ? providerForms[provider.type] : undefined;

  function chooseProvider(value: string | null) {
    const next = providers.find((entry) => entry.type === value);
    if (!next || next.type === settings?.providerType) return;
    onChange({ providerType: next.type, name: settings?.name ?? '', enabled: false,
      searchable: false, configuration: {} });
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
        {settings && ProviderFields && <ProviderFields settings={settings} onChange={update} />}
      </Stack>
    </Fieldset>
  );
}
