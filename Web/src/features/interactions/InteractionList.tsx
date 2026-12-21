import { Alert, Button, Card, Group, Stack, Text, Title } from '@mantine/core';
import { useEffect, useState } from 'react';
import { activeInteraction, interactionAction, listInteractions } from '../../api/interactions';
import type { HumanInteraction } from '../../api/interactions';
import InteractionViewer from './InteractionViewer';

export default function InteractionList({ operationId }: { operationId?: string }) {
  const [entries, setEntries] = useState<HumanInteraction[]>([]);
  const [opened, setOpened] = useState<string>();
  const [error, setError] = useState('');
  useEffect(() => {
    let stopped = false;
    const refresh = () => listInteractions().then(items => {
      if (!stopped) { setEntries(items); setError(''); }
    }).catch(() => { if (!stopped) setError('Human interactions unavailable.'); });
    void refresh();
    const timer = window.setInterval(refresh, 1000);
    return () => { stopped = true; window.clearInterval(timer); };
  }, []);
  const visible = operationId ? entries.filter(item => item.operationId === operationId) : entries;
  const selected = visible.find(item => item.id === opened);
  return <Stack>
    {!operationId && <Title order={1}>Activity</Title>}
    {error && <Alert color="yellow">{error}</Alert>}
    {!operationId && !visible.length && <Text c="dimmed">No human interactions.</Text>}
    {visible.map(item => <Card key={item.id} withBorder>
      <Group justify="space-between">
        <Stack gap={2}>
          <Text fw={600}>{item.source}: {item.prompt}</Text>
          <Text size="sm" c="dimmed">{item.state.replace('_', ' ')} · {activeInteraction(item) ? `${item.remainingSeconds}s remaining` : `${item.ageSeconds}s ago`}</Text>
        </Stack>
        {activeInteraction(item) && <Group>
          <Button onClick={() => setOpened(item.id)}>Open browser</Button>
          <Button color="red" variant="subtle" onClick={() => void interactionAction(item.id, 'cancel', '').catch(() => setError('Cancellation failed.'))}>Cancel</Button>
        </Group>}
      </Group>
    </Card>)}
    {selected && <InteractionViewer interaction={selected} onClose={() => setOpened(undefined)} />}
  </Stack>;
}
