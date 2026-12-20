import { Button, Group, Title } from '@mantine/core';
import { useDisclosure } from '@mantine/hooks';
import AddToLibraryDialog from '../features/library/AddToLibraryDialog';

export default function LibraryPage() {
  const [opened, { open, close }] = useDisclosure(false);
  return (
    <>
      <Group justify="space-between">
        <Title order={1}>Library</Title>
        <Button onClick={open}>Add to Library</Button>
      </Group>
      {opened && <AddToLibraryDialog onClose={close} />}
    </>
  );
}
