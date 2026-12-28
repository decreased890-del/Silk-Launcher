import { useState } from 'react';
import { call, getAndroidSettings, saveAndroidSettings } from '../bridge';
import { buyUrl, formatBytes, profileUrl } from '../format';
import { Cpu, Download, External, Folder, Gamepad, Play, Plus, ShieldAlert, Spinner } from '../icons';
import type { AndroidSettings, LauncherState } from '../types';
import { Avatar } from './Avatar';
import { ErrorCard } from './ErrorCard';
import { accountBadgeClass, accountTypeLabel } from './TopNav';
import type { Page } from './TopNav';

export function InstancePage({ state, onNavigate }: { state: LauncherState; onNavigate: (p: Page) => void }) {
  const { game, account } = state;
  const isAndroid = state.app.platform === 'android';
  const [androidCfg, setAndroidCfg] = useState<AndroidSettings>(() => getAndroidSettings());

  const setRenderer = (renderer: AndroidSettings['renderer']) => {
    const next = { ...androidCfg, renderer };
    setAndroidCfg(next);
    saveAndroidSettings(next);
  };

  const working = game.status === 'working';
  const running = game.status === 'running';
  const missing = game.status === 'missing';
  const blockedOwnership = account && !account.offline && account.type !== 'elyby' && !account.owns;
  const blockedProfile = account && !account.offline && account.type !== 'elyby' && !account.hasProfile;
  const canLaunch = !working && !running && !blockedOwnership && !blockedProfile && game.data;

  const known = game.total > 0;
  const percent = known ? Math.min(100, Math.round((game.done / game.total) * 100)) : 0;
  const detail = !known
    ? ''
    : game.phase === 'extract'
      ? `${game.done} of ${game.total} files`
      : `${formatBytes(game.done)} of ${formatBytes(game.total)}`;

  const statusText = running
    ? 'Running'
    : working
      ? game.label || 'Preparing files…'
      : missing
        ? 'Needs Download'
        : 'Ready to Play';

  const statusTone = running ? 'running' : working || missing ? 'warn' : 'good';

  return (
    <div className="silk-page home-hero-page">
      {/* Main 16:9 Horizon Hero */}
      <section className="hero-stage">
        <div className="hero-left">
          <div className="hero-pills">
            <span className="version-chip">MINECRAFT {game.version}</span>
            <span className={`status-chip ${statusTone}`}>
              <span className={`dot ${statusTone}`} />
              {statusText}
            </span>
          </div>

          <h1 className="hero-title">Silk Client</h1>
          <p className="hero-subtitle">
            Native C++20 Minecraft: Java Edition engine — ultra-fast chunk meshing, custom shaders, and full MJLauncher touch controls.
          </p>

          {/* Primary Play Action + Live Progress */}
          <div className="hero-cta-row">
            <button
              type="button"
              className={`play-cta ${running ? 'running' : ''}`}
              disabled={!canLaunch}
              onClick={() => void call('launch')}
            >
              {working ? (
                <>
                  <Spinner size={20} />
                  <span>{known ? `${percent}%` : 'PREPARING…'}</span>
                </>
              ) : running ? (
                <>
                  <span className="pulse-dot" />
                  <span>PLAYING</span>
                </>
              ) : missing ? (
                <>
                  <Download size={20} />
                  <span>INSTALL &amp; PLAY</span>
                </>
              ) : (
                <>
                  <Play size={20} />
                  <span>PLAY</span>
                </>
              )}
            </button>

            {working && (
              <button type="button" className="btn ghost" onClick={() => void call('cancelLaunch')}>
                Cancel
              </button>
            )}

            {isAndroid && !working && (
              <button type="button" className="btn glass-btn" onClick={() => onNavigate('controls')}>
                <Gamepad size={16} /> Controls Studio
              </button>
            )}
          </div>

          {/* Inline download / extract bar */}
          {working && (
            <div className="hero-progress glass-card" role="status">
              <div className="hero-progress-head">
                <span>{game.label || 'Working…'}</span>
                <span>{detail || (known ? `${percent}%` : '')}</span>
              </div>
              <div className="bar">
                <div className={`bar-fill ${known ? '' : 'indeterminate'}`} style={known ? { width: `${percent}%` } : undefined} />
              </div>
            </div>
          )}

          {/* Error & Account Entitlement Notices */}
          {game.error && <ErrorCard error={game.error} onRetry={() => void call('launch')} retryLabel="Try again" />}

          {!game.data && (
            <div className="inline-alert">
              <ShieldAlert size={18} />
              <span>Bundled client data is missing. Try reinstalling Silk Launcher.</span>
            </div>
          )}

          {blockedOwnership && (
            <div className="inline-alert">
              <ShieldAlert size={18} />
              <div>
                <strong>Minecraft: Java Edition not found on this Microsoft account.</strong>
                <div className="alert-actions">
                  <button type="button" className="btn tiny brand" onClick={() => void call('openUrl', { url: buyUrl })}>
                    <External size={12} /> Get Minecraft
                  </button>
                  <button type="button" className="btn tiny" onClick={() => void call('openAddAccount')}>
                    Add Ely.by / Offline
                  </button>
                </div>
              </div>
            </div>
          )}

          {!blockedOwnership && blockedProfile && (
            <div className="inline-alert">
              <ShieldAlert size={18} />
              <div>
                <strong>No Minecraft profile name yet.</strong> Set your in-game name on minecraft.net, then relaunch.
                <div className="alert-actions">
                  <button type="button" className="btn tiny brand" onClick={() => void call('openUrl', { url: profileUrl })}>
                    <External size={12} /> Set Profile Name
                  </button>
                </div>
              </div>
            </div>
          )}
        </div>
      </section>

      {/* Bottom 3 Floating Console-Glass Cards */}
      <section className="hero-cards-grid">
        {/* Card 1: Version & Files */}
        <div className="glass-card info-tile">
          <div className="tile-head">
            <span className="eyebrow">INSTANCE</span>
            <button type="button" className="icon-link" onClick={() => void call('openFolder', { which: 'game' })} title="Open game folder">
              <Folder size={14} /> Folder
            </button>
          </div>
          <div className="tile-main">Minecraft {game.version}</div>
          <div className="tile-sub">
            Silk v{state.app.version} · {missing ? 'Downloads ~400 MB on first launch' : 'Verified assets ready'}
          </div>
        </div>

        {/* Card 2: Graphics Renderer Quick Selector */}
        <div className="glass-card info-tile">
          <div className="tile-head">
            <span className="eyebrow">GRAPHICS ENGINE</span>
            <Cpu size={14} className="muted-icon" />
          </div>
          {isAndroid ? (
            <>
              <div className="seg-pills">
                {(
                  [
                    ['opengl', 'GLES3'],
                    ['vulkan', 'Vulkan'],
                    ['software', 'CPU'],
                  ] as const
                ).map(([val, label]) => (
                  <button
                    key={val}
                    type="button"
                    className={`seg-pill ${androidCfg.renderer === val ? 'active' : ''}`}
                    onClick={() => setRenderer(val)}
                  >
                    {label}
                  </button>
                ))}
              </div>
              <div className="tile-sub">
                {androidCfg.renderer === 'vulkan'
                  ? 'Low-overhead Vulkan pipeline'
                  : androidCfg.renderer === 'software'
                    ? 'CPU fallback renderer'
                    : 'Recommended OpenGL ES 3.0'}
              </div>
            </>
          ) : (
            <>
              <div className="tile-main">C++20 Native OpenGL</div>
              <div className="tile-sub">Zero-JVM · Hardware accelerated</div>
            </>
          )}
        </div>

        {/* Card 3: Active Account */}
        <div className="glass-card info-tile">
          <div className="tile-head">
            <span className="eyebrow">ACTIVE ACCOUNT</span>
            <button type="button" className="icon-link" onClick={() => void call('openAddAccount')}>
              <Plus size={13} /> Add
            </button>
          </div>
          {account ? (
            <div className="tile-account">
              <Avatar name={account.name} avatar={account.avatar} size={36} />
              <div className="tile-account-meta">
                <div className="tile-main small">{account.name}</div>
                <div className="tile-account-tags">
                  <span className={accountBadgeClass(account.type, account.offline)}>
                    {accountTypeLabel(account.type, account.offline)}
                  </span>
                  {(state.accounts?.length ?? 0) > 1 && (
                    <span className="muted-tiny">{state.accounts?.length} saved</span>
                  )}
                </div>
              </div>
            </div>
          ) : (
            <div className="tile-sub">Not signed in</div>
          )}
        </div>
      </section>
    </div>
  );
}
