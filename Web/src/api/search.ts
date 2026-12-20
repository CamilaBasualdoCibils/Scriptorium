import { request } from './request';

export interface PublicationMetrics {
  reportedPages?: { count: number; unit: string };
  reportedChapters?: number;
  wordCount?: number;
  followerCount?: number;
  favoriteCount?: number;
  viewCount?: number;
  rating?: number;
  ratingScale?: number;
  updatedAt?: string;
  publishedAtUtc?: number;
}

export interface PublicationCandidate {
  providerType: string;
  externalWorkId: string;
  canonicalUrl: string;
  title: string;
  author?: string;
  description?: string;
  coverUrl?: string;
  metrics: PublicationMetrics;
  sources: { id: string; name: string }[];
}

export interface SearchResultGroup {
  transientResultId: string;
  provisional?: boolean;
  publications: PublicationCandidate[];
}

export interface SearchResponse {
  results: SearchResultGroup[];
  nextPage?: number;
  message?: string;
  sourceStatuses: {
    sourceInstanceId: string;
    sourceName: string;
    status: 'available' | 'success' | 'empty' | 'failed' | 'partial' | 'blocked' | 'ineligible' | 'not_implemented' | 'disabled';
    message?: string;
    errorCode?: string;
  }[];
}

export function searchWorks(query: string, author: string, sources: string[], page: number, signal: AbortSignal) {
  return request<SearchResponse>('/api/v1/search', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ query, author, sort: 'relevance', limit: 40, page, sourceInstanceIds: sources.length ? sources : undefined }),
    signal,
  });
}
