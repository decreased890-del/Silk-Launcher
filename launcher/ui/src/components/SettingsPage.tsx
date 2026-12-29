import { useState } from 'react';
import type { ReactNode } from 'react';
import { call, getAndroidSettings, saveAndroidSettings } from '../bridge';
import { Check, Folder, Plus, SignOut, Trash } from '../icons';
import type { AccountType, AndroidSettings, LauncherState } from '../types';
import { Avatar } from './Avatar';
import { accountBadgeClass, accountTypeLabel } from './TopNav';

type SettingsTab = 'graphics' | 'gameplay' | 'storage' | 'account' | 'about';

function SettingRow({ title, description, children }: { title: string; description?: string; children: ReactNode }) {
  return (
    <div className="setting-row">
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

const TABS: { id: SettingsTab; label: string }[] = [
  { id: 'graphics', label: 'GRAPHICS' },
  { id: 'gameplay', label: 'GAMEPLAY' },
  { id: 'storage', label: 'STORAGE' },
  { id: 'account', label: 'ACCOUNT' },
  { id: 'about', label: 'ABOUT' },
];

export function SettingsPage({ state }: { state: LauncherState }) {
  const account = state.account;
  const accounts = state.accounts ?? [];
  const isAndroid = state.app.platform === 'android';
  const [tab, setTab] = useState<SettingsTab>('graphics');
  const [androidCfg, setAndroidCfg] = useState<AndroidSettings>(() => getAndroidSettings());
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

  const displayAccounts =
    accounts.length > 0
      ? accounts
      : account
        ? [
            {
              id: account.id ?? 'active',
              type: (account.type ?? (account.offline ? 'offline' : 'microsoft')) as AccountType,
              name: account.name,
              uuid: account.uuid,
              avatar: account.avatar,
              active: true,
            },
          ]
        : [];

  return (
    <div className="settings-split">
      {/* Left rail of liquid-glass category pills — exact mockup layout */}
      <aside className="settings-rail" role="tablist" aria-label="Settings categories">
        {TABS.map((t) => (
          <button
            key={t.id}
            type="button"
            role="tab"
            aria-selected={tab === t.id}
            className={`rail-pill ${tab === t.id ? 'active' : ''}`}
            onClick={() => setTab(t.id)}
          >
            {t.label}
          </button>
        ))}
      </aside>

      {/* Right glass panel */}
      <section className="glass-panel settings-body" key={tab}>
        {tab === 'graphics' && (
          <>
            <h2 className="panel-heading">GRAPHICS &amp; RENDERER</h2>

            {isAndroid && (
              <SettingRow
                title="RENDERER API"
                description="OpenGL ES 3 is stable on all mobile GPUs; Vulkan uses low-overhead pipelines."
              >
                <div className="seg-pills">
                  {(
                    [
                      ['opengl', 'OPENGL ES'],
                      ['vulkan', 'VULKAN'],
                      ['software', 'CPU'],
                    ] as const
                  ).map(([val, label]) => (
                    <button
                      key={val}
                      type="button"
                      className={`seg-pill ${androidCfg.renderer === val ? 'active' : ''}`}
                      onClick={() => updateAndroid('renderer', val)}
                    >
                      {label}
                    </button>
                  ))}
                </div>
              </SettingRow>
            )}

            <SettingRow
              title="KEEP LAUNCHER OPEN"
              description="Keep Silk running in the background while Minecraft is active."
            >
              <Switch
                label="Keep launcher open"
                checked={state.settings.keepOpen}
                onChange={(v) => void call('setSetting', { key: 'keepOpen', value: v })}
              />
            </SettingRow>

            {state.app.platform !== 'macos' && !isAndroid && (
              <SettingRow
                title="AUTOMATIC UPDATES"
                description="Check GitHub at startup for verified launcher and bundled client updates."
              >
                <Switch
                  label="Automatic updates"
                  checked={state.settings.autoUpdate}
                  onChange={(v) => void call('setSetting', { key: 'autoUpdate', value: v })}
                />
              </SettingRow>
            )}
          </>
        )}

        {tab === 'gameplay' && (
          <>
            <h2 className="panel-heading">GAMEPLAY &amp; TOUCH INPUT</h2>

            {isAndroid ? (
              <>
                <SettingRow title="HOTBAR TOUCH OVERLAY" description="Tap hotbar slots directly on screen in-game.">
                  <Switch
                    label="Hotbar touch overlay"
                    checked={androidCfg.showHotbarTouch}
                    onChange={(v) => updateAndroid('showHotbarTouch', v)}
                  />
                </SettingRow>

                <SettingRow title="HAPTIC FEEDBACK" description="Subtle tactile vibration on touch button presses.">
                  <Switch
                    label="Haptic feedback"
                    checked={androidCfg.hapticFeedback}
                    onChange={(v) => updateAndroid('hapticFeedback', v)}
                  />
                </SettingRow>

                <SettingRow title="VIRTUAL MOUSE IN MENUS" description="Show touch trackpad cursor in inventories and crafting tables.">
                  <Switch
                    label="Virtual mouse in menus"
                    checked={androidCfg.virtualMouseInMenus}
                    onChange={(v) => updateAndroid('virtualMouseInMenus', v)}
                  />
                </SettingRow>

                <SettingRow title="INVERT LOOK Y-AXIS" description="Invert vertical camera drag direction.">
                  <Switch
                    label="Invert look Y-axis"
                    checked={androidCfg.invertLookY}
                    onChange={(v) => updateAndroid('invertLookY', v)}
                  />
                </SettingRow>

                <SettingRow title={`HUD OPACITY · ${Math.round(androidCfg.buttonOpacity * 100)}%`}>
                  <input
                    className="silk-slider"
                    type="range"
                    min={0.2}
                    max={1}
                    step={0.05}
                    value={androidCfg.buttonOpacity}
                    onChange={(e) => updateAndroid('buttonOpacity', parseFloat(e.target.value))}
                  />
                </SettingRow>

                <SettingRow title={`BUTTON SCALE · ${Math.round(androidCfg.buttonScale * 100)}%`}>
                  <input
                    className="silk-slider"
                    type="range"
                    min={0.65}
                    max={1.5}
                    step={0.05}
                    value={androidCfg.buttonScale}
                    onChange={(e) => updateAndroid('buttonScale', parseFloat(e.target.value))}
                  />
                </SettingRow>

                <SettingRow title={`LOOK SENSITIVITY · ${androidCfg.sensitivity.toFixed(2)}x`}>
                  <input
                    className="silk-slider"
                    type="range"
                    min={0.3}
                    max={2.5}
                    step={0.05}
                    value={androidCfg.sensitivity}
                    onChange={(e) => updateAndroid('sensitivity', parseFloat(e.target.value))}
                  />
                </SettingRow>
              </>
            ) : (
              <SettingRow
                title="AUTOMATIC UPDATES"
                description="Check GitHub at startup for verified launcher and bundled client updates."
              >
                <Switch
                  label="Automatic updates"
                  checked={state.settings.autoUpdate}
                  onChange={(v) => void call('setSetting', { key: 'autoUpdate', value: v })}
                />
              </SettingRow>
            )}
          </>
        )}

        {tab === 'storage' && (
          <>
            <h2 className="panel-heading">STORAGE &amp; GAME FILES</h2>

            <SettingRow title="MINECRAFT VERSION" description="Target Java Edition game data managed by Silk.">
              <span className="pill-tag">{state.game.version}</span>
            </SettingRow>

            <SettingRow
              title="GAME ASSETS STATUS"
              description={state.game.status === 'missing' ? 'Will download automatically when you tap Install & Play.' : 'Installed and verified on this device.'}
            >
              <span className={`pill-tag ${state.game.status === 'missing' ? 'warn' : 'good'}`}>
                {state.game.status === 'missing' ? 'NEEDS DOWNLOAD' : 'INSTALLED'}
              </span>
            </SettingRow>

            <SettingRow title="INSTANCE DIRECTORY" description={state.app.gameDir || 'App-private storage'}>
              <button type="button" className="btn small" onClick={() => void call('openDataDir')}>
                <Folder size={14} /> Open Folder
              </button>
            </SettingRow>
          </>
        )}

        {tab === 'account' && (
          <>
            <div className="panel-head-row">
              <h2 className="panel-heading">ACCOUNTS VAULT</h2>
              <button type="button" className="btn small brand" onClick={() => void call('openAddAccount')}>
                <Plus size={14} /> Add Account
              </button>
            </div>

            <div className="accounts-grid">
              {displayAccounts.map((acc) => (
                <div key={acc.id} className={`account-tile ${acc.active ? 'active' : ''}`}>
                  <Avatar name={acc.name} avatar={acc.avatar} size={34} />
                  <div className="account-tile-meta">
                    <span className="account-tile-name">{acc.name}</span>
                    <span className={accountBadgeClass(acc.type)}>{accountTypeLabel(acc.type)}</span>
                  </div>
                  <div className="account-tile-actions">
                    {acc.active ? (
                      <span className="active-tag">
                        <Check size={12} /> Active
                      </span>
                    ) : (
                      <button type="button" className="btn tiny" onClick={() => void call('switchAccount', { id: acc.id })}>
                        Switch
                      </button>
                    )}
                    {displayAccounts.length > 1 && (
                      <button
                        type="button"
                        className="btn tiny ghost danger-text"
                        onClick={() => void call('removeAccount', { id: acc.id })}
                        title={`Remove ${acc.name}`}
                      >
                        <Trash size={13} />
                      </button>
                    )}
                  </div>
                </div>
              ))}
            </div>

            {account && (account.offline || account.type === 'offline') && (
              <div className="rename-strip">
                <input
                  className="silk-input compact-input"
                  type="text"
                  maxLength={16}
                  value={offlineDraft}
                  placeholder="Offline name"
                  onChange={(e) => setOfflineDraft(e.target.value)}
                />
                <button type="button" className="btn small" onClick={() => void saveOfflineName()}>
                  Update Name
                </button>
                {offlineStatus && <span className="muted-tiny">{offlineStatus}</span>}
              </div>
            )}

            <div className="panel-foot-row">
              <button type="button" className="btn small ghost danger-text" onClick={() => void call('signOut')}>
                <SignOut size={14} /> Sign Out Active
              </button>
            </div>
          </>
        )}

        {tab === 'about' && (
          <>
            <h2 className="panel-heading">ABOUT SILK LAUNCHER</h2>
            <SettingRow title="GAME VERSION" description="Switch between Minecraft 26.3, 1.21.11 (proto 774), and 26.4">
              <div className="seg-group">
                {(['26.3', '1.21.11', '26.4'] as const).map((ver) => (
                  <button
                    key={ver}
                    type="button"
                    className={`seg-btn ${state.game.version === ver ? 'active' : ''}`}
                    disabled={state.game.status === 'running' || state.game.status === 'working'}
                    onClick={() => void call('setGameVersion', { version: ver })}
                  >
                    {ver}
                  </button>
                ))}
              </div>
            </SettingRow>
            <SettingRow title="VERSION" description="Silk Launcher · Native C++20 Minecraft: Java Edition">
              <span className="pill-tag">v1.7.0</span>
            </SettingRow>
            <SettingRow title="PLATFORM" description="Hardware-accelerated Liquid Glass UI + MJLauncher v8 Controls">
              <span className="pill-tag">{state.app.platform.toUpperCase()}</span>
            </SettingRow>
            <SettingRow title="ENGINE" description="Direct C++20 renderer (OpenGL ES 3 / Universal Vulkan), AAudio, & WASM mods.">
              <span className="pill-tag good">MINECRAFT {state.game.version}</span>
            </SettingRow>
          </>
        )}
      </section>
    </div>
  );
}
