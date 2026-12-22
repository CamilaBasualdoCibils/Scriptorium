import { Fieldset, NumberInput, Select, SimpleGrid, Stack, Text } from '@mantine/core';
import { useEffect, useState } from 'react';
import type { ComponentType } from 'react';
import { listRetrievers, sourceError } from '../../../api/sources';
import type { RetrievalField, Retriever } from '../../../api/sources';
import { Alert } from '@mantine/core';
import type { ProviderType, SourceProvider, SourceSettings } from '../../../api/sources';
import SourceFormFields from './SourceFormFields';
import RedditSettings from './providers/RedditSettings';

const providerForms: Partial<Record<ProviderType, ComponentType<{
  settings: SourceSettings;
  onChange: (patch: Partial<SourceSettings>) => void;
}>>> = { reddit: RedditSettings };

function NumericFields({ fields, values, onChange, providerDefaults = false }: {
  fields: RetrievalField[];
  values?: Record<string, number>;
  providerDefaults?: boolean;
  onChange: (values: Record<string, number>) => void;
}) {
  return (
    <SimpleGrid cols={{ base: 1, sm: 2 }} spacing="sm">
      {fields.map(field => (
        <NumberInput key={field.key} label={field.label} min={field.min} max={field.max}
          allowDecimal={false} allowNegative={false} clampBehavior="none"
          placeholder={providerDefaults ? "Inherited" : String(field.defaultValue)} value={values?.[field.key] ?? ''}
          description={`${providerDefaults ? "Provider default" : `Default ${field.defaultValue}`} · ${field.min}–${field.max}`}
          error={values?.[field.key] !== undefined && (!Number.isInteger(values[field.key]) ||
            values[field.key] < field.min || values[field.key] > field.max)
            ? `Enter a whole number from ${field.min} to ${field.max}.` : undefined}
          onChange={value => {
            const next = { ...values };
            if (value === '') delete next[field.key];
            else next[field.key] = Number(value);
            onChange(next);
          }} />
      ))}
    </SimpleGrid>
  );
}

export default function SourceEditor({ providers, settings, saving, editing, onChange }: {
  providers: SourceProvider[];
  settings: SourceSettings | null;
  saving: boolean;
  editing: boolean;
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
  const compatible = retrievers.filter((entry) =>
    provider?.compatibleRetrievers?.[settings?.accessMethod ?? 'public_web']?.includes(entry.id));
  const invalidSelection = settings && retrievers.length > 0 && !compatible.some(({ id, available }) => id === settings.retriever && available);
  const selected = retrievers.find(entry => entry.id === settings?.retriever);
  const offline = settings?.providerType === 'reddit' && settings.accessMethod === 'offline';
  const scopedDocument = settings?.providerType === 'ao3';
  const ProviderFields = provider ? providerForms[provider.type] : undefined;

  function chooseProvider(value: string | null) {
    const next = providers.find((entry) => entry.type === value);
    if (!next || next.type === settings?.providerType) return;
    onChange({ providerType: next.type, name: settings?.name ?? '', enabled: false,
      retriever: settings?.retriever ?? 'curl', accessMethod: next.type === 'reddit' ? 'offline' : 'public_web', configuration: {}, retrievalOptions: settings?.retrievalOptions, retrieverConfiguration: settings?.retrieverConfiguration });
  }

  function update(patch: Partial<SourceSettings>) {
    if (settings) onChange({ ...settings, ...patch });
  }

  return (
    <Fieldset disabled={saving} variant="unstyled">
      <Stack>
        <Select label="Provider" placeholder="Select a provider" required disabled={editing}
          value={settings?.providerType ?? null} onChange={chooseProvider}
          data={providers.map(({ type, displayName }) => ({ value: type, label: displayName }))} />
        {settings && provider && <SourceFormFields provider={provider} settings={settings} onChange={update} />}
        {error && <Alert color="red">{error}</Alert>}
        {settings && <Select label="Retriever" value={settings.retriever} allowDeselect={false}
          description={invalidSelection
            ? compatible.length ? 'The saved retriever is unavailable or incompatible. Select a compatible retriever.'
              : 'No compatible retriever is available for this access method.'
            : undefined}
          data={[
            ...compatible.map(entry => ({ value: entry.id, label: entry.available ? entry.name : `${entry.name} (unavailable)`, disabled: !entry.available })),
            ...(invalidSelection && !compatible.some(entry => entry.id === settings.retriever) ? [{ value: settings.retriever, label: `${selected?.name ?? settings.retriever} (unavailable)`, disabled: true }] : []),
          ]}
          onChange={(value) => { if (value) update({ retriever: value }); }} />}
        {settings && ProviderFields && <ProviderFields settings={settings} onChange={update} />}
        {settings && selected && !offline && (
          <>
            <Fieldset legend={`${selected.name} settings`}>
              {selected.transportFields.length > 0 ? <NumericFields fields={selected.transportFields}
                values={settings.retrieverConfiguration?.[selected.id]}
                onChange={values => update({ retrieverConfiguration: {
                  ...settings.retrieverConfiguration, [selected.id]: values,
                } })} /> :
                <Text size="sm" c="dimmed">Chromium navigation uses the retrieval limits and provider readiness policy.</Text>}
            </Fieldset>
            <Fieldset legend="Retrieval options">
              <Stack gap="xs">
                <Text size="sm" c="dimmed">Clear a field to inherit defaults. Provider and operation limits can lower these values.</Text>
                {scopedDocument && <Text size="sm" c="dimmed">
                  AO3 analysis allows up to 5 minutes and 5 HTTP requests including robots.txt.
                  The publication fetch is capped at 4 requests and 4 MiB. Chromium and cURL Impersonate
                  validate redirects individually within this shared budget.
                </Text>}
                {selected.category === 'Browser' && !scopedDocument && <Text size="sm" c="dimmed">
                  Full-page browser limits include subresources. HTTP retry and redirect overrides are retained for other retrievers.
                </Text>}
                <NumericFields fields={selected.retrievalFields.filter(field =>
                  selected.category !== 'Browser' || scopedDocument || !['maxAttempts', 'maxRedirects'].includes(field.key))}
                  providerDefaults={selected.category === 'Browser' && !scopedDocument} values={settings.retrievalOptions} onChange={values => update({ retrievalOptions: values })} />
              </Stack>
            </Fieldset>
          </>
        )}
      </Stack>
    </Fieldset>
  );
}
