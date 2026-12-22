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
  compatibleRetrievers: Record<string, string[]>;
}

export interface SourceSettings {
  providerType: ProviderType;
  name: string;
  enabled: boolean;
  directImport?: boolean;
  storyInferenceId?: string | null;
  retriever: string;
  accessMethod: string;
  configuration: { devvitEndpoint?: string; devvitToken?: string };
  devvitTokenConfigured?: boolean;
  retrievalOptions?: Record<string, number>;
  retrieverConfiguration?: Record<string, Record<string, number>>;
}

export interface SourceInstance extends SourceSettings {
  id: string;
  providerId: string;
  configurationConflict: boolean;
  savedConfigurationName?: string;
  acquisitionReady: boolean;
  metadataImportReady: boolean;
}

const sourcesPath = '/api/v1/providers';
const providerItem = (id: string) => `${sourcesPath}/instances/${id}`;

export const listProviders = (signal: AbortSignal) =>
  request<SourceProvider[]>('/api/v1/providers/sources', { signal });

export const listSources = (signal: AbortSignal) =>
  request<SourceInstance[]>(sourcesPath, { signal });

export const saveSource = (settings: SourceSettings, id?: string) =>
  request<SourceInstance>(id ? providerItem(id) : sourcesPath, {
    method: id ? 'PUT' : 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({
      providerType: settings.providerType, name: settings.name, enabled: settings.enabled,
      storyInferenceId: settings.storyInferenceId ?? null, directImport: settings.directImport, retriever: settings.retriever, accessMethod: settings.accessMethod, configuration: settings.providerType === 'reddit' ? {
        devvitEndpoint: settings.configuration.devvitEndpoint,
        devvitToken: settings.configuration.devvitToken,
      } : {},
      retrievalOptions: settings.retrievalOptions, retrieverConfiguration: settings.retrieverConfiguration,
    }),
  });

export const deleteSource = (id: string) =>
  request<void>(providerItem(id), { method: 'DELETE' });

export interface RetrievalField { key: string; label: string; min: number; max: number; defaultValue: number }

export interface Retriever {
  category: string;
  id: string;
  name: string;
  available: boolean;
  http: boolean;
  sessions: boolean;
  retrievalFields: RetrievalField[];
  transportFields: RetrievalField[];
}

export const listRetrievers = (signal: AbortSignal) =>
  request<Retriever[]>('/api/v1/retrievers', { signal });

export interface DiscoverySource extends DiscoveryDraft {
  id: string;
  providerType: ProviderType;
  providerEnabled: boolean;
  searchAvailability: 'available' | 'blocked' | 'disabled' | 'not_implemented';
}

export const listProviderConfigurations = (id: string) =>
  request<SourceInstance[]>(providerItem(id) + '/configuration');

export const resolveProviderConfiguration = (id: string, choice: string) =>
  request<SourceInstance>(providerItem(id) + '/configuration', {
    method: 'PUT', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ choice }),
  });

export const listDiscoverySources = (signal?: AbortSignal) =>
  request<DiscoverySource[]>('/api/v1/discovery-sources', { signal });

export interface DiscoveryDraft {
  providerId: string;
  name: string;
  enabled: boolean;
  subreddit: string;
  flair: string;
  matchMode: 'auto' | 'exact' | 'loose';
  maxCandidates: number;
  searchInferenceId?: string | null;
}

export const saveDiscoverySource = (draft: DiscoveryDraft, id?: string) =>
  request<{ id: string }>(id ? `/api/v1/discovery-sources/${id}` : '/api/v1/discovery-sources', {
    method: id ? 'PUT' : 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(draft),
  });

export const deleteDiscoverySource = (id: string) =>
  request<{ id: string }>(`/api/v1/discovery-sources/${id}`, { method: 'DELETE' });
