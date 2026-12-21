import { Select, Text, TextInput, PasswordInput } from '@mantine/core';
import type { SourceSettings } from '../../../../api/sources';

export default function RedditSettings({ settings, onChange }: {
  settings: SourceSettings;
  onChange: (patch: Partial<SourceSettings>) => void;
}) {
  const configuration = settings.configuration;
  return (
    <>
      <Select label="Access method" allowDeselect={false} value={settings.accessMethod}
        data={[{value: 'offline', label: 'Offline'}, {value: 'official_api', label: 'API Access'}, {value: 'devvit', label: 'Devvit Bot'}]}
        onChange={(value) => { if (value) onChange({ accessMethod: value, ...(value === 'devvit' || value === 'official_api' ? { retriever: 'curl' } : {}) }); }} />
      <Text size="sm" c="dimmed">{settings.accessMethod === 'official_api'
        ? 'Approved OAuth bearer token and identifying user agent are configured in the backend environment.'
        : settings.accessMethod === 'devvit' ? 'Uses the approved Devvit external HTTPS endpoint via standard cURL.' : 'Offline. Legacy Public Web configurations require reconfiguration for live Reddit search.'}</Text>
      {settings.accessMethod === 'devvit' && <>
        <TextInput label="Devvit endpoint" placeholder="https://app-installation-external.devvit.net" required
          value={configuration.devvitEndpoint ?? ''} onChange={(event) => onChange({ configuration: { ...configuration, devvitEndpoint: event.currentTarget.value } })} />
        <PasswordInput label="Managed token" placeholder={settings.devvitTokenConfigured ? 'Saved token — enter replacement' : 'devvit_at_…'}
          value={configuration.devvitToken ?? ''} onChange={(event) => onChange({ configuration: { ...configuration, devvitToken: event.currentTarget.value } })} />
      </>}
      <TextInput label="Subreddit" placeholder="HFY" required={settings.searchable}
        description="Required for search inclusion. Leave blank for URL-only use."
        value={configuration.subreddit ?? ''}
        onChange={(event) => onChange({ configuration: { ...configuration, subreddit: event.currentTarget.value } })} />
      <TextInput label="Story flair filter" placeholder="Optional" maxLength={200} value={configuration.flair ?? ''}
        onChange={(event) => onChange({ configuration: { ...configuration, flair: event.currentTarget.value } })} />
      <Text size="sm" c="dimmed">Search requires a Searching-enabled inference provider. Acquisition requires a separate parser profile.</Text>
    </>
  );
}
