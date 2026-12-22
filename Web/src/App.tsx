import { AppShell, Burger, Group, NavLink, Stack, Text, Title } from '@mantine/core';
import { useDisclosure } from '@mantine/hooks';
import { useEffect } from 'react';
import { NavLink as RouterNavLink, Navigate, Route, Routes, useLocation } from 'react-router-dom';
import Dashboard from './pages/Dashboard';
import InteractionList from './features/interactions/InteractionList';
import LibraryPage from './pages/LibraryPage';
import InferencePage from './pages/Settings/Inference/InferencePage';
import RetrieversPage from './pages/Settings/RetrieversPage';
import DiscoverySourcesPage from './pages/Settings/Sources/DiscoverySourcesPage';
import SourcesPage from './pages/Settings/Sources/SourcesPage';

const settingsNavigation = [
  { label: 'Providers', path: '/settings/providers' },
  { label: 'Discovery Sources', path: '/settings/discovery-sources' },
  { label: 'Retrievers', path: '/settings/retrievers' },
  { label: 'Inference', path: '/settings/inference' },
];

const navigation = [
  { label: 'Dashboard', path: '/' },
  { label: 'My Library', path: '/library' },
  { label: 'Activity', path: '/activity' },
] as const;

export default function App() {
  const [opened, { toggle, close }] = useDisclosure(false);
  const { pathname } = useLocation();
  const [settingsOpen, { open: openSettings, toggle: toggleSettings }] = useDisclosure(pathname.startsWith('/settings/'));

  useEffect(() => {
    if (pathname.startsWith('/settings/')) openSettings();
  }, [pathname, openSettings]);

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
          <NavLink component="button" type="button" label="Settings" opened={settingsOpen}
            onChange={toggleSettings} aria-expanded={settingsOpen} active={pathname.startsWith('/settings/')}>
            {settingsNavigation.map(({ label, path }) => (
              <NavLink key={path} component={RouterNavLink} to={path} end label={label}
                active={pathname.replace(/\/$/, "") === path} onClick={close} />
            ))}
          </NavLink>
        </Stack>
      </AppShell.Navbar>
      <AppShell.Main>
        <Routes>
          <Route path="/" element={<Dashboard />} />
          <Route path="/library" element={<LibraryPage />} />
          <Route path="/activity" element={<InteractionList />} />
          <Route path="/settings" element={<Navigate replace to="/settings/providers" />} />
          <Route path="/settings/sources" element={<Navigate replace to="/settings/providers" />} />
          <Route path="/settings/providers" element={<SourcesPage />} />
          <Route path="/settings/discovery-sources" element={<DiscoverySourcesPage />} />
          <Route path="/settings/retrievers" element={<RetrieversPage />} />
          <Route path="/settings/inference" element={<InferencePage />} />
          <Route path="*" element={<Title order={1}>Page not found</Title>} />
        </Routes>
      </AppShell.Main>
    </AppShell>
  );
}
