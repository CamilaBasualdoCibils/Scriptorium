export async function request<T>(path: string, options?: RequestInit): Promise<T> {
  const response = await fetch(path, options);
  if (!response.ok) {
    const body = await response.json().catch(() => null);
    const detail = typeof body?.error === 'string' ? body.error
      : typeof body?.message === 'string' ? body.message : '';
    throw new Error(detail ? `HTTP ${response.status}: ${detail}` : `Request failed (HTTP ${response.status}).`);
  }
  return response.status === 204 ? undefined as T : response.json();
}

export function requestError(error: unknown): string {
  return error instanceof Error ? error.message : 'An unexpected request error occurred.';
}

