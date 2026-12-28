import { useState } from 'react';
import type { ReactNode } from 'react';
import { call, getAndroidSettings, saveAndroidSettings } from '../bridge';
import { Check, Folder, Plus, SignOut, Trash } from '../icons';
import type { AccountType, AndroidSettings, LauncherState } from '../types';
import { Avatar } from './Avatar';
import { accountBadgeClass, accountTypeLabel } from './TopNav';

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

export function SettingsPage({ state }: { state: LauncherState }) {
  const account = state.account;
  const accounts = state.accounts ?? [];
  const isAndroid = state.app.platform === 'android';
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

  return (
    <div className="silk-page settings-page">
      <div className="settings-bento">
        {/* Card 1: Engine & Graphics */}
        <section className="glass-card">
          <span className="eyebrow">ENGINE &amp; BEHAVIOR</span>
          <h2>Renderer &amp; General</h2>

          {isAndroid && (
            <SettingRow
              title="Graphics API"
              description="OpenGL ES 3 is recommended; Vulkan uses low-overhead GPU pipelines; Software runs on CPU."
            >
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
                    onClick={() => updateAndroid('renderer', val)}
                  >
                    {label}
                  </button>
                ))}
              </div>
            </SettingRow>
          )}

          {state.app.platform !== 'macos' && !isAndroid && (
            <SettingRow
              title="Update Silk automatically"
              description="Check GitHub on startup for verified launcher and bundled client updates."
            >
              <Switch
                label="Update Silk automatically"
                checked={state.settings.autoUpdate}
                onChange={(v) => void call('setSetting', { key: 'autoUpdate', value: v })}
              />
            </SettingRow>
          )}

          <SettingRow
            title="Keep launcher open while playing"
            description="Otherwise the launcher hides while Minecraft is active."
          >
            <Switch
              label="Keep launcher open"
              checked={state.settings.keepOpen}
              onChange={(v) => void call('setSetting', { key: 'keepOpen', value: v })}
            />
          </SettingRow>
        </section>

        {/* Card 2: Touch & Input (Android) */}
        {isAndroid && (
          <section className="glass-card">
            <span className="eyebrow">MOBILE INPUT</span>
            <h2>Touch &amp; Controls</h2>

            <SettingRow title="Virtual mouse in menus" description="Use a draggable cursor in inventory (off = direct tap).">
              <Switch
                label="Virtual mouse"
                checked={androidCfg.virtualMouseInMenus}
                onChange={(v) => updateAndroid('virtualMouseInMenus', v)}
              />
            </SettingRow>

            <SettingRow title="Invert camera Y axis" description="Flip vertical look direction while dragging.">
              <Switch
                label="Invert camera Y"
                checked={androidCfg.invertLookY}
                onChange={(v) => updateAndroid('invertLookY', v)}
              />
            </SettingRow>

            <SettingRow title="Haptic feedback" description="Subtle vibration when tapping touch controls.">
              <Switch
                label="Haptic feedback"
                checked={androidCfg.hapticFeedback}
                onChange={(v) => updateAndroid('hapticFeedback', v)}
              />
            </SettingRow>

            <SettingRow title="Hotbar touch strip" description="Tap slots 1–9 directly at the bottom of the screen.">
              <Switch
                label="Hotbar touch strip"
                checked={androidCfg.showHotbarTouch}
                onChange={(v) => updateAndroid('showHotbarTouch', v)}
              />
            </SettingRow>
          </section>
        )}

        {/* Card 3: Multi-Account Vault */}
        <section className="glass-card">
          <div className="card-head-row">
            <div>
              <span className="eyebrow">MULTI-ACCOUNT VAULT</span>
              <h2>Accounts</h2>
            </div>
            <button type="button" className="btn tiny brand" onClick={() => void call('openAddAccount')}>
              <Plus size={13} /> Add Account
            </button>
          </div>

          <ul className="vault-list">
            {(accounts.length > 0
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
                : []
            ).map((acc) => (
              <li key={acc.id} className={`vault-row ${acc.active ? 'active' : ''}`}>
                <div className="vault-who">
                  <Avatar name={acc.name} avatar={acc.avatar} size={34} />
                  <div>
                    <div className="setting-title">{acc.name}</div>
                    <span className={accountBadgeClass(acc.type)}>{accountTypeLabel(acc.type)}</span>
                  </div>
                </div>
                <div className="btn-row">
                  {acc.active ? (
                    <span className="active-tag">
                      <Check size={12} /> Active
                    </span>
                  ) : (
                    <button type="button" className="btn tiny" onClick={() => void call('switchAccount', { id: acc.id })}>
                      Switch
                    </button>
                  )}
                  <button
                    type="button"
                    className="btn tiny ghost danger-text"
                    title="Remove account"
                    onClick={() => void call(acc.active && accounts.length <= 1 ? 'signOut' : 'removeAccount', { id: acc.id })}
                  >
                    {acc.active && accounts.length <= 1 ? <SignOut size={12} /> : <Trash size={12} />}
                  </button>
                </div>
              </li>
            ))}
          </ul>

          {account?.offline && (
            <SettingRow title="Quick offline player name" description={offlineStatus || '1–16 characters (letters, numbers, _)'}>
              <div className="inline-rename">
                <input
                  className="silk-input small"
                  type="text"
                  maxLength={16}
                  value={offlineDraft}
                  onChange={(e) => setOfflineDraft(e.target.value)}
                />
                <button type="button" className="btn tiny brand" onClick={() => void saveOfflineName()}>
                  Save
                </button>
              </div>
            </SettingRow>
          )}
        </section>

        {/* Card 4: Storage & About */}
        <section className="glass-card">
          <span className="eyebrow">STORAGE &amp; BUILD</span>
          <h2>Files &amp; Diagnostics</h2>

          <SettingRow title="Game directory" description={state.app.gameDir}>
            <button type="button" className="btn tiny" onClick={() => void call('openFolder', { which: 'game' })}>
              <Folder size={13} /> Open
            </button>
          </SettingRow>

          <SettingRow title="Client logs" description="latest.log and Android crash diagnostics">
            <button type="button" className="btn tiny" onClick={() => void call('openFolder', { which: 'logs' })}>
              <Folder size={13} /> Open
            </button>
          </SettingRow>

          <SettingRow
            title="Silk Launcher"
            description={`Version ${state.app.version} · Minecraft ${state.app.gameVersion} · ${state.app.platform}`}
          >
            <span className="format-pill">Native C++20</span>
          </SettingRow>
        </section>
      </div>
    </div>
  );
}
