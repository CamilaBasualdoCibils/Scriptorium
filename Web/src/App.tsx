import { AppShell, Burger, Group, NavLink, Stack, Text, Title } from '@mantine/core';
import { useDisclosure } from '@mantine/hooks';
import { NavLink as RouterNavLink, Route, Routes, useLocation } from 'react-router-dom';
import Dashboard from './pages/Dashboard';

const navigation = [
  { label: 'Dashboard', path: '/' },
  { label: 'Library', path: '/library' },
  { label: 'Activity', path: '/activity' },
  { label: 'Settings', path: '/settings' },
] as const;

export default function App() {
  const [opened, { toggle, close }] = useDisclosure(false);
  const { pathname } = useLocation();

  return (
    <AppShell
      header={{ height: 56 }}
      navbar={{ width: 230, breakpoint: 'sm', collapsed: { mobile: !opened } }}
      padding="lg"
    >
      <AppShell.Header>
        <Group h="100%" px="md">
          <Burger opened={opened} onClick={toggle} hiddenFrom="sm" size="sm"
            aria-label="Toggle navigation" aria-expanded={opened} aria-controls="navigation" />
          <Text fw={700}>Scriptorium</Text>
        </Group>
      </AppShell.Header>
      <AppShell.Navbar id="navigation" p="sm">
        <Stack gap={4} component="nav" aria-label="Main navigation">
          {navigation.map(({ label, path }) => (
            <NavLink key={path} component={RouterNavLink} to={path} end
              label={label} active={(pathname.replace(/\/$/, '') || '/') === path} onClick={close} />
          ))}
        </Stack>
      </AppShell.Navbar>
      <AppShell.Main>
        <Routes>
          <Route path="/" element={<Dashboard />} />
          {navigation.slice(1).map(({ label, path }) => (
            <Route key={path} path={path} element={<Title order={1}>{label}</Title>} />
          ))}
          <Route path="*" element={<Title order={1}>Page not found</Title>} />
        </Routes>
      </AppShell.Main>
    </AppShell>
  );
}
