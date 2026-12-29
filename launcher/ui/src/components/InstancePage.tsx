import { useState } from 'react';
import { call, getAndroidSettings, saveAndroidSettings } from '../bridge';
import { buyUrl, formatBytes, profileUrl } from '../format';
import { Box, Cpu, Download, External, Folder, Gamepad, Play, ShieldAlert, Spinner } from '../icons';
import type { AndroidSettings, LauncherState } from '../types';
import { ErrorCard } from './ErrorCard';
import type { Page } from './TopNav';

export function InstancePage({ state, onNavigate }: { state: LauncherState; onNavigate: (p: Page) => void }) {
  const { game, account } = state;
  const isAndroid = state.app.platform === 'android';
  const [androidCfg, setAndroidCfg] = useState<AndroidSettings>(() => getAndroidSettings());

  const cycleRenderer = () => {
    const order: AndroidSettings['renderer'][] = ['opengl', 'vulkan', 'software'];
    const idx = order.indexOf(androidCfg.renderer);
    const next = { ...androidCfg, renderer: order[(idx + 1) % order.length] };
    setAndroidCfg(next);
    saveAndroidSettings(next);
  };

  const rendererLabel =
    androidCfg.renderer === 'vulkan' ? 'VULKAN' : androidCfg.renderer === 'software' ? 'CPU' : 'GLES3';

  const working = game.status === 'working';
  const running = game.status === 'running';
  const missing = game.status === 'missing';
  const blockedOwnership = Boolean(account && !account.offline && account.type !== 'elyby' && !account.owns);
  const blockedProfile = Boolean(account && !account.offline && account.type !== 'elyby' && !account.hasProfile);
  // IMPORTANT: Never block on !game.data! On fresh installs before downloading 26.4 assets,
  // game.status === 'missing' and game.data === false — clicking INSTALL & PLAY downloads them.
  const canLaunch = !working && !running && !blockedOwnership && !blockedProfile;

  const known = game.total > 0;
  const percent = known ? Math.min(100, Math.round((game.done / game.total) * 100)) : 0;
  const detail = !known
    ? ''
    : game.phase === 'extract'
      ? `${game.done} / ${game.total} files`
      : `${formatBytes(game.done)} / ${formatBytes(game.total)}`;

  const statusTag = running
    ? 'RUNNING'
    : working
      ? (game.label || 'PREPARING').toUpperCase()
      : missing
        ? 'NEEDS DOWNLOAD'
        : 'READY';

  return (
    <div className="home-horizon">
      {/* Alerts / Errors float gently in upper-middle only when actually needed */}
      {(game.error || blockedOwnership || blockedProfile) && (
        <div className="home-notices">
          {game.error && <ErrorCard error={game.error} onRetry={() => void call('launch')} retryLabel="Try again" />}

          {blockedOwnership && (
            <div className="glass-alert">
              <ShieldAlert size={18} />
              <div className="glass-alert-body">
                <strong>Minecraft: Java Edition not owned on this Microsoft account.</strong>
                <div className="btn-row">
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
            <div className="glass-alert">
              <ShieldAlert size={18} />
              <div className="glass-alert-body">
                <strong>Pick your Java username on minecraft.net before playing.</strong>
                <div className="btn-row">
                  <button type="button" className="btn tiny brand" onClick={() => void call('openUrl', { url: profileUrl })}>
                    <External size={12} /> Open minecraft.net
                  </button>
                  <button type="button" className="btn tiny" onClick={() => void call('refreshAccount')}>
                    Check again
                  </button>
                </div>
              </div>
            </div>
          )}
        </div>
      )}

      {/* Live download / extract progress dock */}
      {working && (
        <div className="home-progress-dock glass-panel" role="status">
          <div className="progress-dock-head">
            <span className="progress-dock-title">
              <Spinner size={15} /> {game.label || 'Preparing game files…'}
            </span>
            <div className="progress-dock-right">
              {detail && <span className="progress-dock-detail">{detail}</span>}
              {known && <span className="progress-dock-pct">{percent}%</span>}
              <button type="button" className="pill-btn tiny" onClick={() => void call('cancelLaunch')}>
                Cancel
              </button>
            </div>
          </div>
          <div className="bar">
            <div className={`bar-fill ${known ? '' : 'indeterminate'}`} style={known ? { width: `${percent}%` } : undefined} />
          </div>
        </div>
      )}

      {/* Bottom 16:9 Horizon Action Bar — matches approved mockup */}
      <footer className="home-footer">
        <div className="home-meta">
          <div className="home-version-row">
            <h1 className="home-version-title">MINECRAFT {game.version}</h1>
            <div className="version-switcher" role="group" aria-label="Switch Minecraft version">
              {(['26.3', '1.21.11', '26.4'] as const).map((ver) => (
                <button
                  key={ver}
                  type="button"
                  disabled={working || running}
                  className={`ver-chip ${game.version === ver ? 'active' : ''}`}
                  onClick={() => void call('setGameVersion', { version: ver })}
                  title={`Switch Minecraft version to ${ver}`}
                >
                  {ver}
                </button>
              ))}
            </div>
          </div>
          <p className="home-spec-line">
            NATIVE C++ &nbsp;·&nbsp; {isAndroid ? 'ARM64' : state.app.platform.toUpperCase()} &nbsp;·&nbsp;{' '}
            <span className={`spec-status ${running ? 'running' : missing || working ? 'warn' : 'ready'}`}>
              {statusTag}
            </span>
          </p>

          <div className="home-quick-pills">
            {isAndroid ? (
              <button
                type="button"
                className="pill-btn"
                onClick={cycleRenderer}
                title="Tap to switch graphics API (GLES3 / Vulkan / CPU)"
              >
                <Cpu size={14} />
                <span>{rendererLabel}</span>
              </button>
            ) : (
              <button type="button" className="pill-btn" onClick={() => void call('openDataDir')}>
                <Folder size={14} />
                <span>FOLDER</span>
              </button>
            )}

            <button type="button" className="pill-btn" onClick={() => onNavigate('controls')}>
              <Gamepad size={14} />
              <span>TOUCH HUD</span>
            </button>

            <button type="button" className="pill-btn" onClick={() => onNavigate('skins')}>
              <Box size={14} />
              <span>SKINS</span>
            </button>

            <button type="button" className="pill-btn" onClick={() => onNavigate('wallpapers')}>
              <Download size={14} />
              <span>WALLPAPERS</span>
            </button>
          </div>
        </div>

        <button
          type="button"
          className={`liquid-play-btn ${running ? 'running' : ''} ${working ? 'working' : ''}`}
          disabled={!canLaunch}
          onClick={() => void call('launch')}
        >
          {working ? (
            <>
              <Spinner size={22} />
              <span>{known ? `${percent}%` : 'LOADING'}</span>
            </>
          ) : running ? (
            <>
              <span className="pulse-dot" />
              <span>PLAYING</span>
            </>
          ) : missing ? (
            <>
              <Download size={22} />
              <span>INSTALL &amp; PLAY</span>
            </>
          ) : (
            <>
              <span>PLAY</span>
              <Play size={22} />
            </>
          )}
        </button>
      </footer>
    </div>
  );
}
