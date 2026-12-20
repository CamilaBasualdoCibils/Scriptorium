import { Select, Text, TextInput } from '@mantine/core';
import type { SourceSettings } from '../../../../api/sources';

export default function RedditSettings({ settings, onChange }: {
  settings: SourceSettings;
  onChange: (patch: Partial<SourceSettings>) => void;
}) {
  const configuration = settings.configuration;
  return (
    <>
      <Select label="Access method" allowDeselect={false} value={settings.accessMethod}
        data={[{value: 'public_web', label: 'Public Web (Accountless)'}, {value: 'official_api', label: 'Official API'}]}
        onChange={(value) => { if (value) onChange({ accessMethod: value }); }} />
      <Text size="sm" c="dimmed">{settings.accessMethod === 'official_api'
        ? 'Approved OAuth bearer token and identifying user agent are configured in the backend environment.'
        : 'Public Web does not require an account or token. Respect Reddit access policies.'}</Text>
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
