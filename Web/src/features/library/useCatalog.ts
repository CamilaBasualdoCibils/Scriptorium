import { useEffect, useState } from 'react';
import { listCatalog, type CatalogPage } from '../../api/catalog';
import { requestError } from '../../api/request';

type Result =
  | { state: 'loading' }
  | { state: 'ready'; page: CatalogPage }
  | { state: 'error'; message: string };

export function useCatalog(library: boolean, filters: URLSearchParams, revision: number, active = true) {
  const query = filters.toString();
  const [result, setResult] = useState<Result>({ state: 'loading' });
  useEffect(() => {
    if (!active) return;
    const controller = new AbortController();
    setResult({ state: 'loading' });
    listCatalog(library, new URLSearchParams(query), controller.signal)
      .then(page => { if (!controller.signal.aborted) setResult({ state: 'ready', page }); })
      .catch(error => {
        if (!controller.signal.aborted) setResult({ state: 'error', message: requestError(error) });
      });
    return () => controller.abort();
  }, [library, query, revision, active]);
  return result;
}
