export async function request<T>(path: string, options?: RequestInit): Promise<T> {
  const response = await fetch(path, options);
  if (!response.ok) {
    const body = await response.json().catch(() => null);
    throw new Error(typeof body?.error === 'string' ? body.error : `Request failed (${response.status}).`);
  }
  return response.status === 204 ? undefined as T : response.json();
}

export function requestError(error: unknown): string {
  return error instanceof Error ? error.message : 'An unexpected request error occurred.';
}

