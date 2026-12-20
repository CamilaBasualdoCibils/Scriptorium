import { Switch, TextInput } from '@mantine/core';
import type { SourceProvider, SourceSettings } from '../../../api/sources';

export default function SourceFormFields({ provider, settings, onChange }: {
  provider: SourceProvider;
  settings: SourceSettings;
  onChange: (patch: Partial<SourceSettings>) => void;
}) {
  return (
    <>
      <TextInput label="Source name" required value={settings.name} maxLength={200}
        onChange={(event) => onChange({ name: event.currentTarget.value })} />
      <Switch label="Enabled" checked={settings.enabled} disabled={provider.requiresLlmParser}
        onChange={(event) => onChange({ enabled: event.currentTarget.checked })} />
      <Switch label="Enable Search" checked={settings.searchable} disabled={!provider.supportsSearch}
        onChange={(event) => onChange({ searchable: event.currentTarget.checked })} />
    </>
  );
}
