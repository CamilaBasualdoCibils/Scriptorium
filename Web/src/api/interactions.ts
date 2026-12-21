import { request } from './request';

export function newInteractionToken() {
  return Array.from(crypto.getRandomValues(new Uint8Array(16)), byte => byte.toString(16).padStart(2, '0')).join('');
}

export function ownerHeaders() {
  let owner = sessionStorage.getItem('scriptorium-interaction-owner');
  if (!owner) {
    owner = newInteractionToken();
    sessionStorage.setItem('scriptorium-interaction-owner', owner);
  }
  return { 'X-Scriptorium-Interaction-Owner': owner };
}

export interface HumanInteraction {
  id: string;
  operationId: string;
  source: string;
  origin: string;
  prompt: string;
  state: 'pending' | 'in_progress' | 'completed' | 'cancelled' | 'expired' | 'failed';
  ageSeconds: number;
  remainingSeconds: number;
}

export const listInteractions = () => request<HumanInteraction[]>('/api/v1/interactions', { headers: ownerHeaders() });
export const activeInteraction = (entry: HumanInteraction) => entry.state === 'pending' || entry.state === 'in_progress';

export function interactionAction(id: string, action: string, controller: string, input?: object) {
  return request<unknown>(`/api/v1/interactions/${id}/${action}`, {
    method: 'POST',
    headers: { ...ownerHeaders(), 'X-Scriptorium-Controller': controller, 'Content-Type': 'application/json' },
    body: JSON.stringify(input ?? {}),
  });
}
