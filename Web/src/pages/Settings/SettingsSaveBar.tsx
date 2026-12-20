import { Button, Group, Modal, Stack, Text, Title } from '@mantine/core';
import { useBlocker, useBeforeUnload } from 'react-router-dom';

export default function SettingsSaveBar({ title, dirty, saving, form, children }: {
  title: string;
  dirty: boolean;
  saving: boolean;
  form: string;
  children?: React.ReactNode;
}) {
  const blocker = useBlocker(({ currentLocation, nextLocation }) =>
    (dirty || saving) && currentLocation.pathname !== nextLocation.pathname);
  useBeforeUnload((event) => {
    if (dirty || saving) {
      event.preventDefault();
      event.returnValue = '';
    }
  });

  return (
    <>
      <Group justify="space-between">
        <Title order={1}>{title}</Title>
        <Group>
          {children}
          <Button type="submit" form={form} disabled={!dirty || blocker.state === 'blocked'} loading={saving}>Save</Button>
        </Group>
      </Group>
      <Modal opened={blocker.state === 'blocked'} onClose={() => blocker.reset?.()} title="Unsaved changes">
        <Stack>
          <Text>{saving ? 'Your settings are being saved.' : 'Leave this page and discard your unsaved changes?'}</Text>
          <Group justify="flex-end">
            <Button variant="default" onClick={() => blocker.reset?.()}>Stay</Button>
            <Button color="red" disabled={saving} onClick={() => blocker.proceed?.()}>Leave</Button>
          </Group>
        </Stack>
      </Modal>
    </>
  );
}
