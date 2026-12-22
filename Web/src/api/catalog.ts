import { ownerHeaders } from './interactions';
import { request } from './request';

export type StoryStatus = 'ongoing' | 'completed';

export interface PublicationMetadata {
  providerType: string;
  externalId: string;
  canonicalUrl: string;
  title: string;
  authors: string[];
  description: string | null;
  status: StoryStatus | null;
  rating: string | null;
  language: string | null;
  publishedAt: string | null;
  updatedAt: string | null;
  chapters: number | null;
  chapterTotal: number | null;
  wordCount: number | null;
  fandoms: string[];
  tags: string[];
  characters?: string[];
  categories?: string[];
  characterPairings: string[];
  warnings: string[];
  series: { name: string; url: string; position: number | null }[];
}

export interface Story {
  storyId: string;
  title: string;
  authors: string[];
  description: string | null;
  status: StoryStatus | null;
  updatedAt: string | null;
  createdAt: string;
  inLibrary: boolean;
  publications: { publicationId: string; retrievedAt: string; metadata: PublicationMetadata }[];
}

export interface ImportPreview {
  providerName?: string;
  providerInstanceName?: string;
  previewId: string;
  metadata: PublicationMetadata;
}

export interface LibraryAddition extends Story {
  alreadyInLibrary: boolean;
}

export interface CatalogPage {
  stories: Story[];
  nextPage: number | null;
  libraryCount?: number;
}

export function listCatalog(library: boolean, filters: URLSearchParams, signal: AbortSignal) {
  return request<CatalogPage>(`/api/v1/${library ? 'library' : 'catalog'}?${filters}`, { signal });
}

export interface StoryRelationships {
  links: { storyId: string; title: string; seriesUrl: string; seriesName: string; originalUrl: string }[];
  truncated: boolean;
}

export function listRelationships(id: string, signal: AbortSignal) {
  return request<StoryRelationships>(`/api/v1/catalog/${id}/relationships`, { signal });
}

const importPath = '/api/v1/imports';

export function analyzeStory(url: string, operationId: string, signal: AbortSignal) {
  return request<ImportPreview>(`${importPath}/analyze`, {
    method: 'POST', headers: { ...ownerHeaders(), 'Content-Type': 'application/json' },
    body: JSON.stringify({ url, operationId }), signal,
  });
}

export function cancelAnalysis(operationId: string) {
  return request<void>(`${importPath}/analysis/${operationId}`, { method: 'DELETE', headers: ownerHeaders(), keepalive: true });
}

export function discardPreview(id: string) {
  return request<void>(`${importPath}/previews/${id}`, { method: 'DELETE', headers: ownerHeaders(), keepalive: true });
}

export function confirmImport(id: string) {
  return request<LibraryAddition & { publicationId: string }>(`${importPath}/previews/${id}`, {
    method: 'POST', headers: ownerHeaders(),
  });
}

export function addIndexedStory(id: string) {
  return request<LibraryAddition>(`/api/v1/library/${id}`, { method: 'PUT' });
}
