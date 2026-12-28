import { useEffect, useRef, useState } from 'react';
import horizonBg from './assets/silk-horizon.jpg';
import { ControlsPage } from './components/ControlsPage';
import { InstancePage } from './components/InstancePage';
import { LogsPage } from './components/LogsPage';
import { ModsPage } from './components/ModsPage';
import { SettingsPage } from './components/SettingsPage';
import { Setup } from './components/Setup';
import { SignIn } from './components/SignIn';
import { SilkWordmark } from './components/SilkBrand';
import { TopNav } from './components/TopNav';
import type { Page } from './components/TopNav';
import { useLauncher } from './hooks';

const pageFromHash = (): Page => {
  const hash = window.location.hash.replace('#', '');
  if (hash === 'settings' || hash === 'logs' || hash === 'mods' || hash === 'controls') return hash;
  return 'home';
};

function HorizonBackdrop({ dimmed }: { dimmed: boolean }) {
  return (
    <div className={`silk-backdrop ${dimmed ? 'dimmed' : ''}`} aria-hidden="true">
      <img className="silk-bg-img" src={horizonBg} alt="" decoding="async" draggable={false} />
      <div className="silk-bg-vignette" />
      <div className="silk-fireflies">
        <span className="ff ff-1" />
        <span className="ff ff-2" />
        <span className="ff ff-3" />
        <span className="ff ff-4" />
        <span className="ff ff-5" />
        <span className="ff ff-6" />
      </div>
    </div>
  );
}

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
        <HorizonBackdrop dimmed={false} />
        <div className="boot-screen">
          <div className="boot-glow">
            <SilkWordmark size="lg" />
          </div>
          <span className="boot-sub">NATIVE C++20 ENGINE</span>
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
        <HorizonBackdrop dimmed={page !== 'home'} />
        <TopNav
          page={page}
          onPage={setPage}
          account={state.account}
          accounts={state.accounts ?? []}
          running={state.game.status === 'running'}
          platform={state.app.platform}
        />
        <main className={`silk-main ${page === 'home' ? 'home-main' : 'panel-main'}`} ref={content}>
          <div className="page-spring" key={page}>
            {page === 'home' && <InstancePage state={state} onNavigate={setPage} />}
            {page === 'mods' && <ModsPage state={state} />}
            {page === 'controls' && <ControlsPage state={state} />}
            {page === 'logs' && <LogsPage />}
            {page === 'settings' && <SettingsPage state={state} />}
          </div>
        </main>
      </div>
    );
  }

  return (
    <div className="silk-app">
      <HorizonBackdrop dimmed={false} />
      {phase === 'setup' && (
        <header className="silk-topbar minimal-bar">
          <div className="silk-brand-static">
            <SilkWordmark size="md" />
          </div>
          <span className="glass-chip version-pill">MINECRAFT {state.game.version}</span>
        </header>
      )}
      <main className="silk-main full-stage">
        {phase === 'setup' ? <Setup state={state} /> : <SignIn state={state} />}
      </main>
    </div>
  );
}
