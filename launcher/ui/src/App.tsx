import { useEffect, useRef, useState } from 'react';
import { ControlsPage } from './components/ControlsPage';
import { InstancePage } from './components/InstancePage';
import { LogsPage } from './components/LogsPage';
import { ModsPage } from './components/ModsPage';
import { SettingsPage } from './components/SettingsPage';
import { Setup } from './components/Setup';
import { SignIn } from './components/SignIn';
import { TopNav } from './components/TopNav';
import type { Page } from './components/TopNav';
import { useLauncher } from './hooks';
import { falconLogo } from './logo';

const pageFromHash = (): Page => {
  const hash = window.location.hash.replace('#', '');
  if (hash === 'settings' || hash === 'logs' || hash === 'mods' || hash === 'controls') return hash;
  return 'home';
};

export default function App() {
  const state = useLauncher();
  const [page, setPage] = useState<Page>(pageFromHash);
  const content = useRef<HTMLDivElement>(null);
  const phase = state?.phase ?? 'boot';

  useEffect(() => {
    if (phase === 'signin' || phase === 'setup') setPage('home');
  }, [phase]);

  useEffect(() => {
    if (content.current) content.current.scrollTop = 0;
  }, [page]);

  if (!state || phase === 'boot') {
    return (
      <div className="silk-app">
        <div className="silk-backdrop" aria-hidden="true" />
        <TopNav page="home" onPage={setPage} account={null} accounts={[]} running={false} platform={state?.app.platform} minimal />
        <div className="boot-screen">
          <div className="boot-emblem">
            <img src={falconLogo} alt="" width={60} height={60} draggable={false} />
          </div>
          <span className="boot-wordmark">SILK</span>
          <div className="boot-bar">
            <div />
          </div>
        </div>
      </div>
    );
  }

  if (phase === 'home') {
    return (
      <div className="silk-app">
        <div className="silk-backdrop" aria-hidden="true" />
        <TopNav
          page={page}
          onPage={setPage}
          account={state.account}
          accounts={state.accounts ?? []}
          running={state.game.status === 'running'}
          platform={state.app.platform}
        />
        <main className="silk-main" ref={content}>
          {page === 'home' && <InstancePage state={state} onNavigate={setPage} />}
          {page === 'mods' && <ModsPage state={state} />}
          {page === 'controls' && <ControlsPage state={state} />}
          {page === 'logs' && <LogsPage />}
          {page === 'settings' && <SettingsPage state={state} />}
        </main>
      </div>
    );
  }

  return (
    <div className="silk-app">
      <div className="silk-backdrop" aria-hidden="true" />
      <TopNav
        page="home"
        onPage={setPage}
        account={state.account}
        accounts={state.accounts ?? []}
        running={false}
        platform={state.app.platform}
        minimal
      />
      <main className="silk-main centered-main">
        {phase === 'setup' ? <Setup state={state} /> : <SignIn state={state} />}
      </main>
    </div>
  );
}
