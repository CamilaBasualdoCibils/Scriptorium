import { request } from './request';

export const inferenceProviderTypes = {
  ollama: 'Ollama',
  'llama-cpp': 'llama.cpp',
  'openai-compatible': 'OpenAI-compatible API',
} as const;

export interface InferenceProvider {
  id: string;
  type: keyof typeof inferenceProviderTypes;
  name: string;
  endpoint: string;
  timeoutSeconds: number;
  maxConcurrentRequests: number;
  enabled: boolean;
  tasks: ('searching' | 'story_analysis')[];
  searchModel: string;
  storyModel?: string;
}

export interface InferenceSettings {
  revision: number;
  providers: InferenceProvider[];
}

const path = '/api/v1/settings/inference';

export const loadInferenceSettings = (signal: AbortSignal) =>
  request<InferenceSettings>(path, { signal });

export const saveInferenceSettings = (settings: InferenceSettings) =>
  request<InferenceSettings>(path, {
    method: 'PUT',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(settings),
  });
