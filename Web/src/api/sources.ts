import { request } from './request';
export { requestError as sourceError } from './request';

export type ProviderType = 'ao3' | 'royalroad' | 'reddit';

export interface SourceProvider {
  type: ProviderType;
  displayName: string;
  supportsUrlImport: boolean;
  supportsSearch: boolean;
  searchRequiresSubreddit: boolean;
  requiresLlmParser: boolean;
  implemented: boolean;
  searchImplemented: boolean;
}

export interface SourceSettings {
  providerType: ProviderType;
  name: string;
  enabled: boolean;
  searchable: boolean;
  configuration: { subreddit?: string; flair?: string };
}

export interface SourceInstance extends SourceSettings {
  id: string;
  parserProfileId: string | null;
  acquisitionReady: boolean;
  searchAvailability: "available" | "blocked" | "disabled" | "not_implemented";
  eligibleForFutureSearch: boolean;
}

const sourcesPath = '/api/v1/sources';

export const listProviders = (signal: AbortSignal) =>
  request<SourceProvider[]>('/api/v1/providers/sources', { signal });

export const listSources = (signal: AbortSignal) =>
  request<SourceInstance[]>(sourcesPath, { signal });

export const saveSource = (settings: SourceSettings, id?: string) =>
  request<SourceInstance>(id ? `${sourcesPath}/${id}` : sourcesPath, {
    method: id ? 'PUT' : 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({
      providerType: settings.providerType, name: settings.name, enabled: settings.enabled,
      searchable: settings.searchable, configuration: settings.configuration,
    }),
  });

export const deleteSource = (id: string) =>
  request<void>(`${sourcesPath}/${id}`, { method: 'DELETE' });
