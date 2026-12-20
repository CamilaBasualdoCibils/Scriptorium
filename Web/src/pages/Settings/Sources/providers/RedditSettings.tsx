import { Text, TextInput } from '@mantine/core';
import type { SourceSettings } from '../../../../api/sources';

export default function RedditSettings({ settings, onChange }: {
  settings: SourceSettings;
  onChange: (patch: Partial<SourceSettings>) => void;
}) {
  const configuration = settings.configuration;
  return (
    <>
      <TextInput label="Subreddit" placeholder="HFY" required={settings.searchable}
        description="Required for search inclusion. Leave blank for URL-only use."
        value={configuration.subreddit ?? ''}
        onChange={(event) => onChange({ configuration: { ...configuration, subreddit: event.currentTarget.value } })} />
      <TextInput label="Story flair filter" placeholder="Optional" maxLength={200} value={configuration.flair ?? ''}
        onChange={(event) => onChange({ configuration: { ...configuration, flair: event.currentTarget.value } })} />
      <Text size="sm" c="dimmed">Search requires approved Reddit access and a Searching-enabled inference provider. Acquisition requires a separate parser profile.</Text>
    </>
  );
}
