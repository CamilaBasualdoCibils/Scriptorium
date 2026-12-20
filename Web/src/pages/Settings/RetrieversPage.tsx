import { Alert, Badge, Card, Group, Loader, Stack, Text, Title } from '@mantine/core';
import { useEffect, useState } from 'react';
import { listRetrievers, sourceError } from '../../api/sources';
import type { Retriever } from '../../api/sources';

export default function RetrieversPage() {
  const [retrievers, setRetrievers] = useState<Retriever[]>();
  const [error, setError] = useState('');
  useEffect(() => {
    const controller = new AbortController();
    listRetrievers(controller.signal).then(setRetrievers).catch((failure) => {
      if (!controller.signal.aborted) setError(sourceError(failure));
    });
    return () => controller.abort();
  }, []);
  return (
    <Stack>
      <Title order={1}>Retrievers</Title>
      {error && <Alert color="red">{error}</Alert>}
      {!retrievers && !error && <Loader />}
      {retrievers?.map((retriever) => (
        <Card key={retriever.id} withBorder>
          <Group justify="space-between">
            <Title order={2} size="h4">{retriever.name}</Title>
            <Badge color={retriever.available ? 'blue' : 'gray'}>{retriever.available ? 'Available' : 'Unavailable'}</Badge>
          </Group>
          <Text size="sm" c="dimmed">{retriever.available ? 'HTTP(S) requests with TLS verification and bounded response sizes.' : 'This backend is not included in the current build.'}</Text>
        </Card>
      ))}
    </Stack>
  );
}
