import { Alert, Button, Group, Modal, Stack, Tabs, Text, TextInput, Title } from '@mantine/core';
import { useEffect, useRef, useState, type FormEvent } from 'react';
import {
  analyzeStory, cancelAnalysis, confirmImport, discardPreview,
  type ImportPreview, type LibraryAddition,
} from '../../api/catalog';
import { newInteractionToken } from '../../api/interactions';
import { requestError } from '../../api/request';
import { NoCover, OriginalLink, PublicationFacts } from './CatalogMetadata';
import CatalogSearchTab from './CatalogSearchTab';
import SearchWorksTab from './SearchWorksTab';

export default function AddToLibraryDialog({ onClose, onAdded, lastSearch, onSearch }: {
  onClose: () => void;
  onAdded: (story: LibraryAddition) => void;
  lastSearch: string | null;
  onSearch: (query: string) => void;
}) {
  const [tab, setTab] = useState<string | null>('url');
  const [url, setUrl] = useState('');
  const [preview, setPreview] = useState<ImportPreview | null>(null);
  const [analyzing, setAnalyzing] = useState(false);
  const [committing, setCommitting] = useState(false);
  const [error, setError] = useState('');
  const input = useRef<HTMLInputElement>(null);
  const previewHeading = useRef<HTMLHeadingElement>(null);
  const active = useRef<{ id: string; controller: AbortController } | null>(null);
  const previewId = useRef<string | null>(null);
  const confirming = useRef(false);

  function releaseAnalysis() {
    const pending = active.current;
    if (pending) {
      active.current = null;
      pending.controller.abort();
      void cancelAnalysis(pending.id).catch(() => {});
    }
    if (previewId.current) {
      void discardPreview(previewId.current).catch(() => {});
      previewId.current = null;
    }
  }

  useEffect(() => releaseAnalysis, []);
  useEffect(() => {
    if (tab === 'url' && preview) previewHeading.current?.focus();
    if (tab === 'url' && !preview && !analyzing) input.current?.focus();
  }, [tab, preview, analyzing]);

  async function analyze(storyUrl: string) {
    if (active.current || previewId.current || !storyUrl.trim()) return;
    const operation = { id: newInteractionToken(), controller: new AbortController() };
    active.current = operation;
    setError('');
    setAnalyzing(true);
    try {
      const result = await analyzeStory(storyUrl.trim(), operation.id, operation.controller.signal);
      if (active.current !== operation) {
        void discardPreview(result.previewId).catch(() => {});
        return;
      }
      previewId.current = result.previewId;
      setPreview(result);
    } catch (error) {
      if (!operation.controller.signal.aborted) setError(requestError(error));
    } finally {
      if (active.current === operation) {
        active.current = null;
        setAnalyzing(false);
      }
    }
  }

  function resetPreview() {
    releaseAnalysis();
    setAnalyzing(false);
    setPreview(null);
    setError('');
  }

  async function confirm() {
    if (!preview || confirming.current) return;
    confirming.current = true;
    setCommitting(true);
    setError('');
    try {
      const saved = await confirmImport(preview.previewId);
      previewId.current = null;
      onAdded(saved);
    } catch (error) {
      setError(requestError(error));
    } finally {
      confirming.current = false;
      setCommitting(false);
    }
  }

  return (
    <Modal opened onClose={onClose} title="Add to Library" size={800}
      closeButtonProps={{ "aria-label": "Close" }} closeOnClickOutside={!committing} closeOnEscape={!committing} withCloseButton={!committing}>
      <Tabs value={tab} onChange={value => {
        if (confirming.current) return;
        resetPreview();
        setTab(value);
      }}>
        <Tabs.List>
          <Tabs.Tab value="url">From URL</Tabs.Tab>
          <Tabs.Tab value="search" disabled={committing}>Search</Tabs.Tab>
          <Tabs.Tab value="discovery" disabled={committing}>Source discovery</Tabs.Tab>
        </Tabs.List>
        <Tabs.Panel value="url" pt="md">
          <Stack>
            {error && <Alert color="red" role="alert">{error}</Alert>}
            {preview ? (
              <>
                <Title order={2} size="h3" tabIndex={-1} ref={previewHeading}>
                  Is this the story you mean?
                </Title>
                <div className="catalog-details">
                  <NoCover compact />
                  <Stack gap="xs" className="catalog-text">
                    <Title order={3}>{preview.metadata.title}</Title>
                    {preview.providerName && <Text size="sm">{preview.providerName} · {preview.providerInstanceName}</Text>}
                    <Text>{preview.metadata.authors.join(', ')}</Text>
                    <PublicationFacts metadata={preview.metadata} full />
                    {preview.metadata.description && <Text size="sm" className="catalog-summary">{preview.metadata.description}</Text>}
                    <OriginalLink url={preview.metadata.canonicalUrl}>Open original publication</OriginalLink>
                  </Stack>
                </div>
                <Group justify="flex-end">
                  <Button variant="default" disabled={committing} onClick={resetPreview}>No</Button>
                  <Button loading={committing} onClick={() => void confirm()}>Yes and import to library</Button>
                </Group>
              </>
            ) : (
              <Stack component="form" onSubmit={(event: FormEvent) => { event.preventDefault(); void analyze(url); }}>
                <TextInput ref={input} data-autofocus label="Story or publication URL" type="url" required
                  maxLength={2048} placeholder="https://…"
                  disabled={analyzing} value={url} onChange={event => setUrl(event.currentTarget.value)} />
                {analyzing && <Text size="sm" role="status">Analyzing the publication URL…</Text>}
                <Group justify="flex-end">
                  {analyzing && <Button variant="default" onClick={resetPreview}>Cancel analysis</Button>}
                  <Button type="submit" loading={analyzing}>Analyze</Button>
                </Group>
              </Stack>
            )}
          </Stack>
        </Tabs.Panel>
        <Tabs.Panel value="search" pt="md">
          <CatalogSearchTab active={tab === 'search'} onImport={() => setTab('url')} onAdded={onAdded}
            lastSearch={lastSearch} onSearch={onSearch} />
        </Tabs.Panel>
        <Tabs.Panel value="discovery" pt="md">
          <SearchWorksTab active={tab === 'discovery'} onImport={storyUrl => {
            setUrl(storyUrl);
            setTab('url');
            void analyze(storyUrl);
          }} />
        </Tabs.Panel>
      </Tabs>
    </Modal>
  );
}
