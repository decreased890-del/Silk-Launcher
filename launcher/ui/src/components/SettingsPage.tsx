import { useState } from 'react';
import type { ReactNode } from 'react';
import { call, getAndroidSettings, saveAndroidSettings } from '../bridge';
import { Folder, SignOut } from '../icons';
import type { AndroidSettings, LauncherState } from '../types';
import { Avatar } from './Avatar';

function Row({ title, description, children }: { title: string; description?: string; children: ReactNode }) {
  return (
    <div className="setting">
      <div className="setting-text">
        <div className="setting-title">{title}</div>
        {description && <div className="setting-desc">{description}</div>}
      </div>
      <div className="setting-control">{children}</div>
    </div>
  );
}

function Switch({ checked, onChange, label }: { checked: boolean; onChange: (value: boolean) => void; label: string }) {
  return (
    <label className="switch-wrap">
      <input type="checkbox" role="switch" aria-label={label} checked={checked} onChange={(e) => onChange(e.target.checked)} />
      <span className="switch" aria-hidden="true" />
    </label>
  );
}

export function SettingsPage({ state }: { state: LauncherState }) {
  const account = state.account;
  const isAndroid = state.app.platform === 'android';
  const [androidCfg, setAndroidCfg] = useState<AndroidSettings>(() => getAndroidSettings());
  const [resetDone, setResetDone] = useState(false);
  const [offlineDraft, setOfflineDraft] = useState(account?.name ?? 'Player');
  const [offlineStatus, setOfflineStatus] = useState('');

  const updateAndroid = <K extends keyof AndroidSettings>(key: K, value: AndroidSettings[K]) => {
    const next = { ...androidCfg, [key]: value };
    setAndroidCfg(next);
    saveAndroidSettings(next);
  };

  const saveOfflineName = async () => {
    const trimmed = offlineDraft.trim();
    if (!/^[A-Za-z0-9_]{1,16}$/.test(trimmed)) {
      setOfflineStatus('Use 1–16 letters, numbers, or _');
      return;
    }
    try {
      await call('signInOffline', { username: trimmed });
      setOfflineStatus('Saved');
      setTimeout(() => setOfflineStatus(''), 1800);
    } catch (err) {
      setOfflineStatus(err instanceof Error ? err.message : 'Could not update name');
    }
  };

  return (
    <div className="page narrow">
      <header className="page-head">
        <div>
          <h1>Settings</h1>
          <p>How the launcher updates, where its files live, and the account it uses.</p>
        </div>
      </header>

      <section className="card">
        <h2>General</h2>
        {state.app.platform !== 'macos' && !isAndroid && (
          <Row title="Update Falcon automatically" description={state.app.platform === 'linux'
            ? 'Check GitHub at startup. The portable FalconLauncher-linux-x86_64 uses the verified update on its next launch.'
            : 'Check GitHub at startup and install verified updates for the launcher and bundled client.'}>
            <Switch label="Update Falcon automatically" checked={state.settings.autoUpdate} onChange={(value) => void call('setSetting', { key: 'autoUpdate', value })} />
          </Row>
        )}
        <Row title="Keep the launcher open while Falcon runs" description="Otherwise the launcher minimises when the game starts and comes back when you close it.">
          <Switch label="Keep the launcher open while Falcon runs" checked={state.settings.keepOpen} onChange={(value) => void call('setSetting', { key: 'keepOpen', value })} />
        </Row>
      </section>

      {isAndroid && (
        <section className="card">
          <h2>Touch Controls &amp; Renderer</h2>
          <Row title="Customize touch layout" description="Drag, resize, add, remove, or rebind every on-screen button just like Pojav / FCL.">
            <button className="btn small" onClick={() => window.falconAndroid?.openControlsEditor()}>
              Customize
            </button>
          </Row>
          <Row title="Graphics API" description="OpenGL ES 3 is recommended for broad compatibility; Vulkan offers lower driver overhead on supported GPUs.">
            <select
              className="android-select"
              aria-label="Graphics API"
              value={androidCfg.renderer}
              onChange={(e) => updateAndroid('renderer', e.target.value as AndroidSettings['renderer'])}
            >
              <option value="opengl">OpenGL ES 3</option>
              <option value="vulkan">Vulkan</option>
              <option value="software">Software (CPU)</option>
            </select>
          </Row>
          <Row title="Camera sensitivity" description={`${Math.round(androidCfg.sensitivity * 100)}% touch look speed`}>
            <input
              className="android-range"
              type="range"
              min={0.25}
              max={3.0}
              step={0.05}
              aria-label="Camera sensitivity"
              value={androidCfg.sensitivity}
              onChange={(e) => updateAndroid('sensitivity', parseFloat(e.target.value))}
            />
          </Row>
          <Row title="Control opacity" description={`${Math.round(androidCfg.buttonOpacity * 100)}% visibility while playing`}>
            <input
              className="android-range"
              type="range"
              min={0.2}
              max={1.0}
              step={0.05}
              aria-label="Control opacity"
              value={androidCfg.buttonOpacity}
              onChange={(e) => updateAndroid('buttonOpacity', parseFloat(e.target.value))}
            />
          </Row>
          <Row title="Button scale" description={`${Math.round(androidCfg.buttonScale * 100)}% overall size`}>
            <input
              className="android-range"
              type="range"
              min={0.6}
              max={1.6}
              step={0.05}
              aria-label="Button scale"
              value={androidCfg.buttonScale}
              onChange={(e) => updateAndroid('buttonScale', parseFloat(e.target.value))}
            />
          </Row>
          <Row title="Virtual mouse in menus" description="Drag to move a virtual cursor in inventory and screens (off = direct tap like Bedrock).">
            <Switch label="Virtual mouse in menus" checked={androidCfg.virtualMouseInMenus} onChange={(v) => updateAndroid('virtualMouseInMenus', v)} />
          </Row>
          <Row title="Invert camera Y axis" description="Flip vertical look direction when dragging on screen.">
            <Switch label="Invert camera Y axis" checked={androidCfg.invertLookY} onChange={(v) => updateAndroid('invertLookY', v)} />
          </Row>
          <Row title="Haptic feedback" description="Subtle vibration when pressing on-screen touch controls.">
            <Switch label="Haptic feedback" checked={androidCfg.hapticFeedback} onChange={(v) => updateAndroid('hapticFeedback', v)} />
          </Row>
          <Row title="Reset touch controls" description="Restore the default button positions, sizes, and keybindings.">
            <button
              className="btn small"
              onClick={() => {
                window.falconAndroid?.resetControlsLayout();
                setResetDone(true);
                setTimeout(() => setResetDone(false), 1800);
              }}
            >
              {resetDone ? 'Reset' : 'Restore defaults'}
            </button>
          </Row>
        </section>
      )}

      <section className="card">
        <h2>Files</h2>
        <Row title="Game files" description={state.app.gameDir}>
          <button className="btn small" onClick={() => void call('openFolder', { which: 'game' })}>
            <Folder size={14} /> Open
          </button>
        </Row>
        <Row title="Client logs" description="What the game did: latest.log while it runs, then a file named by the time it started.">
          <button className="btn small" onClick={() => void call('openFolder', { which: 'logs' })}>
            <Folder size={14} /> Open
          </button>
        </Row>
      </section>

      {account && account.hasProfile && (
        <section className="card">
          <h2>Account</h2>
          <div className="setting">
            <div className="setting-who">
              <Avatar name={account.name} avatar={account.avatar} size={40} />
              <div>
                <div className="setting-title">{account.name}</div>
                <div className="setting-desc">{account.offline ? 'Offline account' : 'Signed in with Microsoft'}</div>
              </div>
            </div>
            <div className="setting-control">
              <button className="btn small danger" onClick={() => void call('signOut')}>
                <SignOut size={14} /> Sign out
              </button>
            </div>
          </div>
          {account.offline && (
            <Row title="Change offline player name" description={offlineStatus || '1–16 characters (letters, numbers, underscore).'}>
              <div className="offline-rename">
                <input
                  className="offline-input small"
                  type="text"
                  maxLength={16}
                  value={offlineDraft}
                  autoComplete="off"
                  autoCapitalize="none"
                  autoCorrect="off"
                  spellCheck={false}
                  aria-label="Offline player name"
                  onChange={(e) => {
                    setOfflineDraft(e.target.value);
                    if (offlineStatus) setOfflineStatus('');
                  }}
                />
                <button className="btn small brand" onClick={() => void saveOfflineName()}>
                  Save
                </button>
              </div>
            </Row>
          )}
        </section>
      )}

      <section className="card">
        <h2>About</h2>
        <Row title="Falcon Launcher" description={`Version ${state.app.version}${state.app.mock ? ' · demo mode' : ''}`}>
          <span className="muted">Minecraft {state.app.gameVersion}</span>
        </Row>
      </section>
    </div>
  );
}
