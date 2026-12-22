import { Alert, Button, Card, Group, NumberInput, Select, Stack, Switch, Text, TextInput } from '@mantine/core';
import { useEffect, useState } from 'react';
import { deleteDiscoverySource, listDiscoverySources, listProviders, listSources, saveDiscoverySource, sourceError } from '../../../api/sources';
import type { DiscoveryDraft, DiscoverySource, SourceInstance } from '../../../api/sources';
import SettingsSaveBar from '../SettingsSaveBar';
import { loadInferenceSettings } from '../../../api/inferenceSettings';

function discoveryDraft(source: DiscoverySource): DiscoveryDraft {
  return { providerId: source.providerId, name: source.name, enabled: source.enabled,
    subreddit: source.subreddit, flair: source.flair, matchMode: source.matchMode, maxCandidates: source.maxCandidates, searchInferenceId: source.searchInferenceId ?? null };
}

const blank: DiscoveryDraft = { providerId: '', name: '', enabled: true, subreddit: '', flair: '', matchMode: 'auto', maxCandidates: 40, searchInferenceId: null };

export default function DiscoverySourcesPage() {
  const [searchModels, setSearchModels] = useState<{ value: string; label: string }[]>([]);
  const [providers, setProviders] = useState<SourceInstance[]>([]);
  const [sources, setSources] = useState<DiscoverySource[]>([]);
  const [editing, setEditing] = useState<{ id?: string; draft: DiscoveryDraft; remove?: boolean }>();
  const [saving, setSaving] = useState(false);
  const [error, setError] = useState('');
  const [revision, setRevision] = useState(0);
  useEffect(() => {
    const abort = new AbortController();
    Promise.all([listProviders(abort.signal), listSources(abort.signal), listDiscoverySources(abort.signal)])
      .then(([types, instances, locations]) => {
        if (abort.signal.aborted) return;
        setProviders(instances.filter(instance => types.some(type => type.type === instance.providerType && type.searchImplemented)));
        setSources(locations);
      }).catch(error => { if (!abort.signal.aborted) setError(sourceError(error)); });
    loadInferenceSettings(abort.signal).then(({ providers }) => {
      if (!abort.signal.aborted) setSearchModels(providers.filter(provider => provider.enabled &&
        provider.type === 'ollama' && provider.tasks.includes('searching') && provider.searchModel)
        .map(provider => ({ value: provider.id, label: `${provider.name} · ${provider.searchModel}` })));
    }).catch(() => {});
    return () => abort.abort();
  }, [revision]);

  const selected = providers.find(provider => provider.providerId === editing?.draft.providerId);
  const original = sources.find(source => source.id === editing?.id);
  const dirty = Boolean(editing && (editing.remove || !original ||
    JSON.stringify(editing.draft) !== JSON.stringify(discoveryDraft(original))));
  function patch(value: Partial<DiscoveryDraft>) {
    setEditing(current => current && { ...current, draft: { ...current.draft, ...value } });
  }

  return <Stack>
    <SettingsSaveBar title="Discovery Sources" dirty={dirty} saving={saving} form="discovery-settings">
      <Button disabled={!providers.length || Boolean(editing)} onClick={() => setEditing({ draft: blank })}>Add Discovery Source</Button>
    </SettingsSaveBar>
    {error && <Alert color="red">{error}</Alert>}
    {!providers.length && <Text c="dimmed">Configure a provider that supports discovery to add a source.</Text>}
    {editing && <Card withBorder>
      <form id="discovery-settings" onSubmit={async event => {
        event.preventDefault();
        if (!dirty || saving) return;
        setSaving(true);
        setError('');
        try {
          if (editing.remove && editing.id) await deleteDiscoverySource(editing.id);
          else await saveDiscoverySource(editing.draft, editing.id);
          setEditing(undefined);
          setRevision(value => value + 1);
        } catch (error) { setError(sourceError(error)); }
        finally { setSaving(false); }
      }}>
        <Stack>
          {editing.remove ? <Text>Remove {editing.draft.name} from discovery?</Text> : <>
            <Select label="Provider" required value={editing.draft.providerId || null}
              data={providers.map(provider => ({ value: provider.providerId, label: provider.name }))}
              onChange={providerId => patch({ providerId: providerId ?? '', subreddit: '', flair: '', matchMode: 'auto', searchInferenceId: null })} />
            <TextInput label="Discovery source name" required maxLength={200} value={editing.draft.name}
              onChange={event => patch({ name: event.currentTarget.value })} />
            {selected?.providerType === 'reddit' && <>
              <TextInput label="Subreddit" required value={editing.draft.subreddit}
                onChange={event => patch({ subreddit: event.currentTarget.value })} />
              <Select label="Search inference provider" allowDeselect={false}
                value={editing.draft.searchInferenceId ?? 'automatic'}
                data={[{ value: 'automatic', label: 'Use the Searching-enabled provider' }, ...searchModels,
                  ...(editing.draft.searchInferenceId && !searchModels.some(model => model.value === editing.draft.searchInferenceId)
                    ? [{ value: editing.draft.searchInferenceId, label: 'Saved provider unavailable', disabled: true }] : [])]}
                onChange={value => patch({ searchInferenceId: value === 'automatic' ? null : value })} />
              <TextInput label="Story flair filter" value={editing.draft.flair}
                onChange={event => patch({ flair: event.currentTarget.value })} />
            </>}
            {selected?.providerType === 'royalroad' && <Text size="sm">Scope: entire catalog</Text>}
            {selected?.accessMethod === 'devvit' && <Select label="Match strategy" allowDeselect={false}
              value={editing.draft.matchMode} data={[{ value: 'auto', label: 'Automatic' },
                { value: 'exact', label: 'Exact' }, { value: 'loose', label: 'Loose' }]}
              onChange={value => patch({ matchMode: value === 'exact' || value === 'loose' ? value : 'auto' })} />}
            {selected?.accessMethod !== 'devvit' && editing.draft.matchMode !== 'auto' &&
              <Button variant="light" onClick={() => patch({ matchMode: 'auto' })}>Reset match strategy</Button>}
            <NumberInput label="Maximum candidates per search" min={1} max={40} allowDecimal={false}
              value={editing.draft.maxCandidates} onChange={value => patch({ maxCandidates: typeof value === 'number' ? value : 40 })} />
            <Switch label="Enabled" checked={editing.draft.enabled}
              onChange={event => patch({ enabled: event.currentTarget.checked })} />
          </>}
          <Group><Button variant="default" disabled={saving} onClick={() => setEditing(undefined)}>Cancel</Button></Group>
        </Stack>
      </form>
    </Card>}
    {sources.map(source => {
      const draft = discoveryDraft(source);
      return <Card key={source.id} withBorder>
        <Group justify="space-between">
          <div><Text fw={600}>{source.name}</Text>
            <Text size="sm" c="dimmed">{providers.find(provider => provider.providerId === source.providerId)?.name}
              {draft.subreddit && ` · r/${draft.subreddit}`} · {source.providerEnabled && draft.enabled ? 'Enabled' : 'Inactive'}</Text>
          </div>
          <Group>
            <Button size="xs" variant="default" disabled={Boolean(editing)} onClick={() => setEditing({ id: source.id, draft })}>Edit</Button>
            <Button size="xs" color="red" variant="subtle" disabled={Boolean(editing)} onClick={() => setEditing({ id: source.id, draft, remove: true })}>Remove</Button>
          </Group>
        </Group>
      </Card>;
    })}
  </Stack>;
}
