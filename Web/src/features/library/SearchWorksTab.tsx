import { Alert, Button, Group, Loader, MultiSelect, ScrollArea, Stack, Text, TextInput } from '@mantine/core';
import { useEffect, useRef, useState } from 'react';
import type { FormEvent } from 'react';
import { requestError } from '../../api/request';
import { searchWorks, pollSearch, cancelSearch } from '../../api/search';
import InteractionList from '../interactions/InteractionList';
import type { SearchResponse, SearchResultGroup } from '../../api/search';
import { listDiscoverySources } from '../../api/sources';
import type { DiscoverySource } from '../../api/sources';
import { PublicationSelection, SearchResults } from './SearchResults';
import { initialPublicationSelection } from './publicationDisplay';

export default function SearchWorksTab({ active, onImport }: { active: boolean; onImport: (url: string) => void }) {
  const [query, setQuery] = useState('');
  const [author, setAuthor] = useState('');
  const [sourceIds, setSourceIds] = useState<string[]>([]);
  const [sources, setSources] = useState<DiscoverySource[]>();
  const [sourceError, setSourceError] = useState('');
  const [sourceAttempt, setSourceAttempt] = useState(0);
  const [response, setResponse] = useState<SearchResponse>();
  const [submitted, setSubmitted] = useState<{ title: string; author: string; sources: string[]; page: number }>();
  const [error, setError] = useState('');
  const [loading, setLoading] = useState(false);
  const [preview, setPreview] = useState<SearchResultGroup>();
  const [selections, setSelections] = useState<Record<string, string[]>>({});
  const request = useRef<AbortController | null>(null);
  const pendingId = useRef<string | undefined>(undefined);
  const [operationId, setOperationId] = useState<string>();
  const eligible = sources?.filter((source) => source.searchAvailability === 'available') ?? [];
  const authorSupported = eligible.some((source) =>
    source.providerType === 'reddit' && (!sourceIds.length || sourceIds.includes(source.id)));
  const blockedReddit = sources?.some((source) => source.searchAvailability === 'blocked');

  useEffect(() => {
    if (!active) return;
    const controller = new AbortController();
    listDiscoverySources(controller.signal).then((entries) => {
      if (controller.signal.aborted) return;
      setSources(entries);
      setSourceIds((current) => current.filter((id) =>
        entries.some((entry) => entry.id === id && entry.searchAvailability === 'available')));
    }).catch((failure) => {
      if (!controller.signal.aborted) setSourceError(requestError(failure));
    });
    return () => controller.abort();
  }, [active, sourceAttempt]);

  useEffect(() => () => request.current?.abort(), []);

  useEffect(() => {
    if (!active || request.current) return;
    const id = sessionStorage.getItem('scriptorium-active-search');
    if (!id) return;
    const controller = new AbortController();
    request.current = controller;
    pendingId.current = id;
    setOperationId(id);
    setLoading(true);
    void (async () => {
      try {
        while (!controller.signal.aborted) {
          const next = await pollSearch(id, controller.signal);
          if (controller.signal.aborted) break;
          setResponse(next);
          if (next.complete) { pendingId.current = undefined; break; }
          await new Promise(resolve => window.setTimeout(resolve, 500));
        }
      } catch (failure) {
        if (!controller.signal.aborted) { sessionStorage.removeItem('scriptorium-active-search'); setError(requestError(failure)); }
      } finally {
        if (!controller.signal.aborted) setLoading(false);
      }
    })();
  }, [active]);

  async function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    if (!eligible.length) return;
    const title = query.trim();
    const authorCriterion = authorSupported ? author.trim() : '';
    if ((!title && !authorCriterion) || new TextEncoder().encode(title).length > 300 ||
      new TextEncoder().encode(authorCriterion).length > 32) {
      request.current?.abort();
      setLoading(false);
      setResponse(undefined);
      setSubmitted(undefined);
      setError(authorSupported ? 'Enter a title, a Reddit author, or both.' : 'Enter a title query of at most 300 UTF-8 bytes.');
      return;
    }
    void runSearch(title, authorCriterion, sourceIds, 1);
  }

  async function runSearch(title: string, author: string, sources: string[], page: number) {
    request.current?.abort();
    if (pendingId.current) void cancelSearch(pendingId.current).catch(() => {});
    pendingId.current = undefined;
    sessionStorage.removeItem('scriptorium-active-search');
    setOperationId(undefined);
    const controller = new AbortController();
    request.current = controller;
    setSubmitted({ title, author, sources, page });
    setLoading(true);
    setResponse(undefined);
    setError('');
    setSelections({});
    try {
      let next = await searchWorks(title, author, sources, page, controller.signal);
      if (next.operationId) {
        const id = next.operationId;
        pendingId.current = id;
        sessionStorage.setItem('scriptorium-active-search', id);
        setOperationId(id);
        while (!controller.signal.aborted && !next.complete) {
          await new Promise(resolve => window.setTimeout(resolve, 500));
          if (controller.signal.aborted) break;
          next = await pollSearch(id, controller.signal);
          if (!controller.signal.aborted) setResponse(next);
        }
        if (next.complete) pendingId.current = undefined;
      }
      if (!controller.signal.aborted) setResponse(next);
    } catch (failure) {
      if (!controller.signal.aborted) setError(requestError(failure));
    } finally {
      if (!controller.signal.aborted) setLoading(false);
    }
  }

  return (
    <ScrollArea.Autosize mah="min(62dvh, 640px)" type="auto" offsetScrollbars>
      {preview ? (
        <PublicationSelection result={preview}
          selected={selections[preview.transientResultId] ?? initialPublicationSelection(preview.publications)}
          onChange={(selection) => setSelections((current) => ({ ...current, [preview.transientResultId]: selection }))}
          onBack={() => setPreview(undefined)} onImport={onImport} />
      ) : (
        <Stack>
          <form onSubmit={submit}>
            <Stack gap="xs">
              <TextInput label="Search by title" type="search" required={!authorSupported || !author.trim()} maxLength={300} value={query}
                onChange={(event) => setQuery(event.currentTarget.value)} />
              {authorSupported && <TextInput label="Reddit author" maxLength={32} value={author}
                description="Royal Road is skipped when an author is specified."
                onChange={(event) => setAuthor(event.currentTarget.value)} />}
              <Group align="end">
                <MultiSelect label="Sources" placeholder={eligible.length ? 'All eligible sources' : 'No eligible sources'}
                  style={{ flex: 1 }} disabled={!eligible.length} value={sourceIds} onChange={setSourceIds}
                  data={eligible.map(({ name, id }) => ({ label: name, value: id }))} />
                <Button type="submit" disabled={!eligible.length}>Search</Button>
              </Group>
            </Stack>
          </form>
          {active && !sources && !sourceError && <Loader size="sm" aria-label="Loading sources" />}
          {sourceError && <Alert color="red" role="alert">
            <Group justify="space-between">
              <Text size="sm">{sourceError}</Text>
              <Button size="xs" variant="light" onClick={() => {
                setSourceError('');
                setSourceAttempt((attempt) => attempt + 1);
              }}>Retry loading sources</Button>
            </Group>
          </Alert>}
          {!sourceError && sources && !eligible.length && !blockedReddit && (
            <Alert color="yellow" title="Search unavailable">
              Enable a discovery source and its provider to search.
            </Alert>
          )}
          {blockedReddit && !response && <Alert color="yellow" title="Source search unavailable">
            Check API credentials, if applicable, and the selected retriever in Providers settings.
          </Alert>}
          {loading && <Loader size="sm" aria-label="Searching sources" />}
          {error && <Alert color="red" role="alert">{error}</Alert>}
          {operationId && <InteractionList operationId={operationId} />}
          {response?.sourceStatuses.map((status) => {
            if (status.status === 'success' || status.status === 'empty' || (loading && status.status === 'available')) return null;
            const reason = status.status === 'awaiting_user_interaction' ? 'Awaiting human verification' : status.errorCode === 'verification_required' ? 'Verification required'
              : status.errorCode === 'javascript_required' ? 'JavaScript required' : null;
            return <Alert key={status.sourceInstanceId} color="yellow" title={reason ? `${status.sourceName}: ${reason}` : status.sourceName}>
              {status.message ?? 'This source could not run the search.'}
            </Alert>;
          })}
          {!loading && response?.results.length === 0 && response.sourceStatuses.some(({ status }) => status === 'empty' || status === 'success') &&
            <Text c="dimmed" role="status">No matching publications.</Text>}
          {response?.message && <Text c="dimmed" role="status">{response.message}</Text>}
          {response && <SearchResults results={response.results} onSelect={setPreview} />}
          {submitted && (error || response?.sourceStatuses.some(({ status }) => status === 'failed')) && !loading && (
            <Group><Button variant="light" onClick={() => void runSearch(submitted.title, submitted.author, submitted.sources, submitted.page)}>Retry search</Button></Group>
          )}
          {submitted && response && (submitted.page > 1 || response.nextPage) && (
            <Group justify="flex-end">
              <Button variant="default" disabled={submitted.page <= 1}
                onClick={() => void runSearch(submitted.title, submitted.author, submitted.sources, submitted.page - 1)}>Previous page</Button>
              {response.nextPage && <Button variant="light"
                onClick={() => void runSearch(submitted.title, submitted.author, submitted.sources, submitted.page + 1)}>Next page</Button>}
            </Group>
          )}
        </Stack>
      )}
    </ScrollArea.Autosize>
  );
}
