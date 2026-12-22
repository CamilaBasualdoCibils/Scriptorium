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
  searchable: boolean;
  retriever: string;
  accessMethod: string;
  configuration: { subreddit?: string; flair?: string; devvitEndpoint?: string; devvitToken?: string };
  devvitTokenConfigured?: boolean;
  retrievalOptions?: Record<string, number>;
  retrieverConfiguration?: Record<string, Record<string, number>>;
}

export interface SourceInstance extends SourceSettings {
  id: string;
  parserProfileId: string | null;
  acquisitionReady: boolean;
  metadataImportReady: boolean;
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
      searchable: settings.searchable, retriever: settings.retriever, accessMethod: settings.accessMethod, configuration: settings.providerType === 'reddit' ? {
        subreddit: settings.configuration.subreddit,
        flair: settings.configuration.flair,
        devvitEndpoint: settings.configuration.devvitEndpoint,
        devvitToken: settings.configuration.devvitToken,
      } : {},
      retrievalOptions: settings.retrievalOptions, retrieverConfiguration: settings.retrieverConfiguration,
    }),
  });

export const deleteSource = (id: string) =>
  request<void>(`${sourcesPath}/${id}`, { method: 'DELETE' });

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
