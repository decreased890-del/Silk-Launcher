import { type CSSProperties, useEffect, useRef, useState } from 'react';
import horizonBg from './assets/silk-horizon.jpg';
import {
  getSkinsState,
  getWallpapersState,
  subscribeSkinsChanged,
  subscribeWallpapersChanged,
} from './bridge';
import { ControlsPage } from './components/ControlsPage';
import { InstancePage } from './components/InstancePage';
import { LogsPage } from './components/LogsPage';
import { ModsPage } from './components/ModsPage';
import { SettingsPage } from './components/SettingsPage';
import { Setup } from './components/Setup';
import { SignIn } from './components/SignIn';
import { SilkWordmark } from './components/SilkBrand';
import { SkinsPage } from './components/SkinsPage';
import { TopNav } from './components/TopNav';
import type { Page } from './components/TopNav';
import { WallpapersPage } from './components/WallpapersPage';
import { useLauncher } from './hooks';
import type { SkinsState, WallpapersState } from './types';

const pageFromHash = (): Page => {
  const hash = window.location.hash.replace('#', '');
  if (
    hash === 'settings' ||
    hash === 'logs' ||
    hash === 'mods' ||
    hash === 'controls' ||
    hash === 'wallpapers' ||
    hash === 'skins'
  ) {
    return hash;
  }
  return 'home';
};

function HorizonBackdrop({ dimmed, wallpapers, nativeVideo }: { dimmed: boolean; wallpapers: WallpapersState; nativeVideo: boolean }) {
  const active = wallpapers.active;
  const isCustomVideo = Boolean(active && active.kind === 'video' && active.mediaUrl);
  const isCustomImage = Boolean(active && active.kind === 'image' && active.mediaUrl);

  return (
    <div className={`silk-backdrop ${dimmed ? 'dimmed' : ''} ${nativeVideo ? 'native-video' : ''}`} aria-hidden="true">
      {nativeVideo ? null : isCustomVideo && active ? (
        <video
          key={active.mediaUrl}
          className="silk-bg-img silk-bg-video"
          src={active.mediaUrl}
          poster={active.thumbUrl || horizonBg}
          autoPlay
          loop
          muted
          playsInline
          preload="auto"
        />
      ) : (
        <img
          className="silk-bg-img"
          src={isCustomImage && active ? active.mediaUrl : horizonBg}
          alt=""
          decoding="async"
          draggable={false}
        />
      )}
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
  const [wallpapers, setWallpapers] = useState<WallpapersState>(() => getWallpapersState());
  const [skins, setSkins] = useState<SkinsState>(() => getSkinsState());
  const content = useRef<HTMLDivElement>(null);
  const phase = state?.phase ?? 'boot';

  useEffect(() => {
    const offWp = subscribeWallpapersChanged(setWallpapers);
    const offSk = subscribeSkinsChanged(setSkins);
    return () => {
      offWp();
      offSk();
    };
  }, []);

  useEffect(() => {
    if (phase === 'signin' || phase === 'setup') setPage('home');
  }, [phase]);

  useEffect(() => {
    if (content.current) content.current.scrollTop = 0;
  }, [page]);

  const theme = wallpapers.theme;
  const adaptiveVars = (
    wallpapers.adaptiveThemeEnabled && theme
      ? {
          '--silk-accent': theme.accent,
          '--silk-accent-rgb': theme.accentRgb,
          '--silk-accent-2': theme.accentSecondary,
          '--silk-accent-2-rgb': theme.accentSecondaryRgb,
          '--silk-glow-rgb': theme.glowRgb,
          '--silk-surface-tint-rgb': theme.surfaceTintRgb,
        }
      : {}
  ) as CSSProperties;

  const hasNativeVideo = Boolean(
    window.falconAndroid && wallpapers.active && wallpapers.active.kind === 'video' && wallpapers.active.mediaUrl
  );

  useEffect(() => {
    document.documentElement.classList.toggle('has-native-video', hasNativeVideo);
    document.body.classList.toggle('has-native-video', hasNativeVideo);
    return () => {
      document.documentElement.classList.remove('has-native-video');
      document.body.classList.remove('has-native-video');
    };
  }, [hasNativeVideo]);

  if (!state || phase === 'boot') {
    return (
      <div className={`silk-app ${hasNativeVideo ? 'has-native-video' : ''}`} style={adaptiveVars}>
        <HorizonBackdrop dimmed={false} wallpapers={wallpapers} nativeVideo={hasNativeVideo} />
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
      <div className={`silk-app ${hasNativeVideo ? 'has-native-video' : ''}`} style={adaptiveVars}>
        <HorizonBackdrop dimmed={page !== 'home'} wallpapers={wallpapers} nativeVideo={hasNativeVideo} />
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
            {page === 'skins' && <SkinsPage state={state} skins={skins} onUpdate={setSkins} />}
            {page === 'wallpapers' && <WallpapersPage wallpapers={wallpapers} onUpdate={setWallpapers} />}
            {page === 'controls' && <ControlsPage state={state} />}
            {page === 'logs' && <LogsPage />}
            {page === 'settings' && <SettingsPage state={state} />}
          </div>
        </main>
      </div>
    );
  }

  return (
    <div className={`silk-app ${hasNativeVideo ? 'has-native-video' : ''}`} style={adaptiveVars}>
      <HorizonBackdrop dimmed={false} wallpapers={wallpapers} nativeVideo={hasNativeVideo} />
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
