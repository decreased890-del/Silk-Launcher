import { useState } from 'react';
import type { FormEvent } from 'react';
import { call } from '../bridge';
import { ElyByMark, Lock, Microsoft, Play, Spinner, User } from '../icons';
import type { LauncherState } from '../types';
import { Avatar } from './Avatar';
import { ErrorCard } from './ErrorCard';
import { SilkWordmark } from './SilkBrand';
import { accountBadgeClass, accountTypeLabel } from './TopNav';

const VALID_OFFLINE_NAME = /^[A-Za-z0-9_]{1,16}$/;
type AuthTab = 'microsoft' | 'elyby' | 'offline';

export function SignIn({ state }: { state: LauncherState }) {
  const { auth } = state;
  const savedAccounts = state.accounts ?? [];
  const waiting = auth.status === 'waiting';
  const busy = auth.status === 'working';

  const [tab, setTab] = useState<AuthTab>('microsoft');

  const [elyUser, setElyUser] = useState('');
  const [elyPass, setElyPass] = useState('');
  const [elyTotp, setElyTotp] = useState('');
  const [elyNeeds2FA, setElyNeeds2FA] = useState(false);
  const [elyBusy, setElyBusy] = useState(false);
  const [elyError, setElyError] = useState('');

  const [offlineName, setOfflineName] = useState('Player');
  const [offlineError, setOfflineError] = useState('');
  const [offlineBusy, setOfflineBusy] = useState(false);

  const handleElySubmit = async (e: FormEvent) => {
    e.preventDefault();
    const u = elyUser.trim();
    if (!u || !elyPass) {
      setElyError('Enter your Ely.by email/username and password.');
      return;
    }
    setElyError('');
    setElyBusy(true);
    try {
      await call('signInElyBy', {
        username: u,
        password: elyPass,
        totp: elyNeeds2FA ? elyTotp.trim() : '',
      });
    } catch (err) {
      const msg = err instanceof Error ? err.message : 'Ely.by sign-in failed.';
      if (msg.toLowerCase().includes('two-factor') || msg.toLowerCase().includes('2fa') || msg.toLowerCase().includes('totp')) {
        setElyNeeds2FA(true);
      }
      setElyError(msg);
    } finally {
      setElyBusy(false);
    }
  };

  const handleOfflineSubmit = async (e: FormEvent) => {
    e.preventDefault();
    const trimmed = offlineName.trim() || 'Player';
    if (!VALID_OFFLINE_NAME.test(trimmed)) {
      setOfflineError('Use 1–16 letters, numbers, or underscore (_).');
      return;
    }
    setOfflineError('');
    setOfflineBusy(true);
    try {
      await call('signInOffline', { username: trimmed });
    } catch (err) {
      setOfflineError(err instanceof Error ? err.message : 'Could not sign in offline.');
    } finally {
      setOfflineBusy(false);
    }
  };

  const anyBusy = busy || elyBusy || offlineBusy;

  return (
    <div className="signin-stage">
      {/* Left hero brand — exact mockup layout */}
      <div className="signin-hero">
        <div className="signin-hero-logo">
          <SilkWordmark size="lg" />
        </div>
        <p className="signin-tagline">MINECRAFT JAVA {state.game.version} · NATIVE MOBILE ENGINE</p>
        <span className="glass-chip">
          {state.app.platform === 'android' ? 'ARM64 · OPENGL ES & VULKAN' : 'NATIVE C++20 · DESKTOP'}
        </span>

        {savedAccounts.length > 0 && (
          <div className="saved-quick-box">
            <span className="eyebrow">SAVED ACCOUNTS</span>
            <div className="quick-chips">
              {savedAccounts.map((acc) => (
                <button
                  key={acc.id}
                  type="button"
                  className="pill-btn tiny"
                  onClick={() => void call('switchAccount', { id: acc.id })}
                >
                  <Avatar name={acc.name} avatar={acc.avatar} size={18} />
                  <span>{acc.name}</span>
                  <span className={accountBadgeClass(acc.type)}>{accountTypeLabel(acc.type)}</span>
                </button>
              ))}
            </div>
            <button type="button" className="pill-btn tiny" onClick={() => void call('cancelAddAccount')}>
              ← Back to Launcher
            </button>
          </div>
        )}
      </div>

      {/* Right Liquid Glass auth card */}
      <section className="glass-panel signin-glass-card">
        <h2 className="signin-card-title">{savedAccounts.length > 0 ? 'ADD ACCOUNT' : 'WELCOME BACK'}</h2>

        {waiting ? (
          <div className="waiting-box">
            <Spinner size={24} />
            <p>Finish signing in inside the Microsoft browser window…</p>
            <button type="button" className="pill-btn" onClick={() => void call('cancelSignIn')}>
              Cancel
            </button>
          </div>
        ) : (
          <>
            <div className="auth-tabs" role="tablist">
              <button
                type="button"
                role="tab"
                aria-selected={tab === 'microsoft'}
                className={`auth-tab ${tab === 'microsoft' ? 'active' : ''}`}
                onClick={() => setTab('microsoft')}
              >
                <Microsoft size={13} /> Microsoft
              </button>
              <button
                type="button"
                role="tab"
                aria-selected={tab === 'elyby'}
                className={`auth-tab ${tab === 'elyby' ? 'active' : ''}`}
                onClick={() => setTab('elyby')}
              >
                <ElyByMark size={13} /> Ely.by
              </button>
              <button
                type="button"
                role="tab"
                aria-selected={tab === 'offline'}
                className={`auth-tab ${tab === 'offline' ? 'active' : ''}`}
                onClick={() => setTab('offline')}
              >
                <User size={13} /> Offline
              </button>
            </div>

            {tab === 'microsoft' && (
              <div className="auth-panel">
                <button
                  type="button"
                  className="liquid-cta full"
                  disabled={anyBusy || !auth.configured}
                  onClick={() => void call('signIn')}
                >
                  {busy ? <Spinner size={17} /> : <Microsoft size={17} />}
                  <span>{busy ? auth.message || 'Signing in…' : 'SIGN IN WITH MICROSOFT'}</span>
                </button>
                {!auth.configured && <p className="muted-tiny">Microsoft OAuth is not configured in this build.</p>}

                <div className="auth-divider"><span>OR PLAY OFFLINE</span></div>

                <form className="quick-offline-form" onSubmit={(e) => void handleOfflineSubmit(e)}>
                  <input
                    className="silk-input"
                    type="text"
                    maxLength={16}
                    value={offlineName}
                    placeholder="Player"
                    disabled={anyBusy}
                    onChange={(e) => {
                      setOfflineName(e.target.value);
                      if (offlineError) setOfflineError('');
                    }}
                  />
                  <button type="submit" className="pill-btn full center" disabled={anyBusy}>
                    {offlineBusy ? <Spinner size={15} /> : <Play size={14} />}
                    <span>CONTINUE OFFLINE</span>
                  </button>
                </form>
                {offlineError && <div className="form-error">{offlineError}</div>}
              </div>
            )}

            {tab === 'elyby' && (
              <form className="auth-panel" onSubmit={(e) => void handleElySubmit(e)}>
                <input
                  className="silk-input"
                  type="text"
                  value={elyUser}
                  placeholder="Ely.by email or username"
                  autoCapitalize="none"
                  spellCheck={false}
                  disabled={anyBusy}
                  onChange={(e) => {
                    setElyUser(e.target.value);
                    if (elyError) setElyError('');
                  }}
                />
                <input
                  className="silk-input"
                  type="password"
                  value={elyPass}
                  placeholder="Password"
                  disabled={anyBusy}
                  onChange={(e) => {
                    setElyPass(e.target.value);
                    if (elyError) setElyError('');
                  }}
                />
                {elyNeeds2FA ? (
                  <input
                    className="silk-input totp-input"
                    type="text"
                    inputMode="numeric"
                    maxLength={8}
                    value={elyTotp}
                    placeholder="6-digit 2FA code"
                    disabled={anyBusy}
                    onChange={(e) => setElyTotp(e.target.value)}
                  />
                ) : (
                  <button type="button" className="link-btn" onClick={() => setElyNeeds2FA(true)}>
                    Have 2FA enabled? Enter TOTP code
                  </button>
                )}
                {elyError && <div className="form-error">{elyError}</div>}
                <button type="submit" className="liquid-cta elyby full" disabled={anyBusy}>
                  {elyBusy ? <Spinner size={16} /> : <ElyByMark size={16} />}
                  <span>{elyBusy ? 'AUTHENTICATING…' : 'SIGN IN WITH ELY.BY'}</span>
                </button>
              </form>
            )}

            {tab === 'offline' && (
              <form className="auth-panel" onSubmit={(e) => void handleOfflineSubmit(e)}>
                <input
                  className="silk-input"
                  type="text"
                  maxLength={16}
                  value={offlineName}
                  placeholder="Offline username"
                  autoCapitalize="none"
                  spellCheck={false}
                  disabled={anyBusy}
                  onChange={(e) => {
                    setOfflineName(e.target.value);
                    if (offlineError) setOfflineError('');
                  }}
                />
                {offlineError && <div className="form-error">{offlineError}</div>}
                <button type="submit" className="liquid-cta full" disabled={anyBusy}>
                  {offlineBusy ? <Spinner size={16} /> : <Play size={16} />}
                  <span>{offlineBusy ? 'OPENING…' : 'CONTINUE OFFLINE'}</span>
                </button>
              </form>
            )}

            <div className="signin-lock-note">
              <Lock size={12} />
              <span>Encrypted locally on this device</span>
            </div>
          </>
        )}

        {auth.error && <ErrorCard error={auth.error} onRetry={auth.configured ? () => void call('signIn') : undefined} retryLabel="Try again" />}
      </section>
    </div>
  );
}
