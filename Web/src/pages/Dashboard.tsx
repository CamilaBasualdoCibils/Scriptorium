import { Badge, Group, Stack, Title } from '@mantine/core';
import { useEffect, useState } from 'react';

type Connection = 'checking' | 'connected' | 'disconnected';

const indicators = {
  checking: { color: 'gray', label: 'Checking connection' },
  connected: { color: 'green', label: 'Connected' },
  disconnected: { color: 'red', label: 'Disconnected' },
} as const;

export default function Dashboard() {
  const [connection, setConnection] = useState<Connection>('checking');

  useEffect(() => {
    let cancelled = false;
    let controller: AbortController | undefined;
    let timer: ReturnType<typeof setTimeout>;

    async function checkHealth() {
      controller = new AbortController();
      const timeout = setTimeout(() => controller?.abort(), 4000);
      try {
        const response = await fetch('/api/v1/health', {
          signal: controller.signal,
          cache: 'no-store',
        });
        if (!response.ok) throw new Error('Health request failed');
        const body: unknown = await response.json();
        if (typeof body !== 'object' || body === null ||
            !('status' in body) || body.status !== 'ok' ||
            !('service' in body) || body.service !== 'scriptorium') {
          throw new Error('Invalid health response');
        }
        if (!cancelled) setConnection('connected');
      } catch {
        if (!cancelled) setConnection('disconnected');
      } finally {
        clearTimeout(timeout);
        if (!cancelled) timer = setTimeout(checkHealth, 5000);
      }
    }

    void checkHealth();
    return () => {
      cancelled = true;
      clearTimeout(timer);
      controller?.abort();
    };
  }, []);

  const { color, label } = indicators[connection];
  return (
    <Stack gap="sm">
      <Title order={1}>Scriptorium</Title>
      <Group role="status" aria-live="polite">
        <Badge color={color} variant="light">{label}</Badge>
      </Group>
    </Stack>
  );
}
