import { Alert, Button, Group, Modal, Stack, Text } from '@mantine/core';
import { useEffect, useRef, useState } from 'react';
import { interactionAction, newInteractionToken, ownerHeaders } from '../../api/interactions';
import type { HumanInteraction } from '../../api/interactions';
import { requestError } from '../../api/request';

export default function InteractionViewer({ interaction, onClose }: { interaction: HumanInteraction; onClose: () => void }) {
  const controller = useRef(newInteractionToken());
  const [frame, setFrame] = useState('');
  const [error, setError] = useState('');
  const image = useRef<HTMLImageElement>(null);
  const destination = interaction.id;
  useEffect(() => {
    let stopped = false;
    let latest = '';
    let timer: number | undefined;
    const poll = async () => {
      if (stopped) return;
      try {
        const reply = await fetch(`/api/v1/interactions/${destination}/frame`, {
          headers: { ...ownerHeaders(), 'X-Scriptorium-Controller': controller.current },
          cache: 'no-store',
        });
        if (reply.ok) {
          const next = URL.createObjectURL(await reply.blob());
          if (stopped) URL.revokeObjectURL(next);
          else {
            setFrame(next);
            if (latest) URL.revokeObjectURL(latest);
            latest = next;
          }
        }
      } catch (failure) {
        if (!stopped) setError(requestError(failure));
      }
      if (!stopped) timer = window.setTimeout(poll, 200);
    };
    interactionAction(destination, 'claim', controller.current).then(() => {
      if (!stopped) void poll();
      else void interactionAction(destination, 'release', controller.current).catch(() => {});
    }).catch(failure => setError(requestError(failure)));
    return () => {
      stopped = true;
      if (timer) window.clearTimeout(timer);
      if (latest) URL.revokeObjectURL(latest);
      void interactionAction(destination, 'release', controller.current).catch(() => {});
    };
  }, [destination]);

  function input(payload: object) {
    void interactionAction(destination, 'input', controller.current, payload).catch(failure => setError(requestError(failure)));
  }
  function coordinates(x: number, y: number) {
    const rect = image.current!.getBoundingClientRect();
    return { x: Math.max(0, Math.min(799, Math.floor((x - rect.left) * 800 / rect.width))),
      y: Math.max(0, Math.min(599, Math.floor((y - rect.top) * 600 / rect.height))) };
  }
  const active = interaction.state === 'pending' || interaction.state === 'in_progress';
  return <Modal opened onClose={onClose} title="Human verification required" size="xl">
    <Stack>
      <Text size="sm">{interaction.origin}</Text>
      <Text size="sm">Use the website's own verification controls. The search resumes when the provider confirms usable content.</Text>
      {!active && <Alert>{interaction.state}</Alert>}
      {error && <Alert color="red">{error}</Alert>}
      {frame && active ? <img ref={image} tabIndex={0} src={frame} alt="Live browser page"
        style={{ width: '100%', aspectRatio: '4 / 3', objectFit: 'contain', cursor: 'pointer' }}
        onClick={event => { image.current?.focus(); input({ kind: 'click', ...coordinates(event.clientX, event.clientY) }); }}
        onWheel={event => input({ kind: 'scroll', ...coordinates(event.clientX, event.clientY), delta: Math.max(-1000, Math.min(1000, Math.round(-event.deltaY))) })}
        onKeyDown={event => {
          if (event.key.length === 1 || ['Enter', 'Backspace', 'Tab'].includes(event.key)) {
            event.preventDefault(); input({ kind: 'key', key: event.key });
          }
        }} /> : <Text c="dimmed">Waiting for the live browser frame.</Text>}
      <Group justify="flex-end">
        <Button variant="default" onClick={onClose}>Close</Button>
        <Button color="red" disabled={!active} onClick={() => void interactionAction(destination, 'cancel', controller.current).then(onClose).catch(failure => setError(requestError(failure)))}>Cancel verification</Button>
      </Group>
    </Stack>
  </Modal>;
}
