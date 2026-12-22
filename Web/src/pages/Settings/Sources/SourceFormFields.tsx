import { Switch, TextInput } from '@mantine/core';
import type { SourceProvider, SourceSettings } from '../../../api/sources';

export default function SourceFormFields({ provider, settings, onChange }: {
  provider: SourceProvider;
  settings: SourceSettings;
  onChange: (patch: Partial<SourceSettings>) => void;
}) {
  return (
    <>
      <TextInput label="Provider name" required value={settings.name} maxLength={200}
        onChange={(event) => onChange({ name: event.currentTarget.value })} />
      <Switch label="Enabled" checked={settings.enabled}
        onChange={(event) => onChange({ enabled: event.currentTarget.checked })} />
      {provider.supportsUrlImport && <>
        <Switch label="Enable direct imports" checked={settings.directImport ?? true}
          onChange={event => onChange({ directImport: event.currentTarget.checked })} />
      </>}
    </>
  );
}
