import { useState } from 'react';
import type { FormEvent } from 'react';
import { call } from '../bridge';
import { ElyByMark, Lock, Microsoft, Play, Spinner, User } from '../icons';
import { falconLogo } from '../logo';
import type { LauncherState } from '../types';
import { Avatar } from './Avatar';
import { ErrorCard } from './ErrorCard';
import { accountBadgeClass, accountTypeLabel } from './TopNav';

const VALID_OFFLINE_NAME = /^[A-Za-z0-9_]{1,16}$/;
type AuthTab = 'microsoft' | 'elyby' | 'offline';

export function SignIn({ state }: { state: LauncherState }) {
  const { auth } = state;
  const savedAccounts = state.accounts ?? [];
  const waiting = auth.status === 'waiting';
  const busy = auth.status === 'working';

  const [tab, setTab] = useState<AuthTab>('microsoft');

  // Ely.by credentials + optional 2FA TOTP
  const [elyUser, setElyUser] = useState('');
  const [elyPass, setElyPass] = useState('');
  const [elyTotp, setElyTotp] = useState('');
  const [elyNeeds2FA, setElyNeeds2FA] = useState(false);
  const [elyBusy, setElyBusy] = useState(false);
  const [elyError, setElyError] = useState('');

  // Offline player name
  const [offlineName, setOfflineName] = useState('Player');
  const [offlineError, setOfflineError] = useState('');
  const [offlineBusy, setOfflineBusy] = useState(false);

  const handleElySubmit = async (e: FormEvent) => {
    e.preventDefault();
    const u = elyUser.trim();
    if (!u || !elyPass) {
      setElyError('Enter your Ely.by email or username and password.');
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
      setOfflineError('Use 1–16 characters: letters, numbers, or underscore (_).');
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
    <div className="signin-shell">
      <section className="glass-card signin-card">
        {/* Left brand panel */}
        <div className="signin-left">
          <img className="signin-logo" src={falconLogo} alt="" width={54} height={54} draggable={false} />
          <h1>{savedAccounts.length > 0 ? 'Add Account' : 'Welcome to Silk'}</h1>
          <p>
            Sign in with Microsoft, Ely.by, or an Offline profile. Switch seamlessly between unlimited saved accounts anytime from the top bar.
          </p>

          {savedAccounts.length > 0 && (
            <div className="saved-accounts-quick">
              <span className="eyebrow">SAVED ACCOUNTS</span>
              <div className="quick-account-chips">
                {savedAccounts.map((acc) => (
                  <button
                    key={acc.id}
                    type="button"
                    className="quick-account-chip"
                    onClick={() => void call('switchAccount', { id: acc.id })}
                  >
                    <Avatar name={acc.name} avatar={acc.avatar} size={22} />
                    <span>{acc.name}</span>
                    <span className={accountBadgeClass(acc.type)}>{accountTypeLabel(acc.type)}</span>
                  </button>
                ))}
              </div>
              <button type="button" className="btn small ghost" onClick={() => void call('cancelAddAccount')}>
                ← Back to Launcher
              </button>
            </div>
          )}

          <div className="signin-fine">
            <Lock size={13} />
            <span>
              {state.app.platform === 'windows'
                ? 'Accounts are encrypted for your Windows user.'
                : 'Credentials stay local and encrypted on this device.'}
            </span>
          </div>
        </div>

        {/* Right auth methods panel */}
        <div className="signin-right">
          {waiting ? (
            <div className="waiting-box">
              <Spinner size={24} />
              <h2>Finish in the Microsoft window</h2>
              <p>Sign in with your Minecraft account — Silk continues automatically once verified.</p>
              <button type="button" className="btn" onClick={() => void call('cancelSignIn')}>
                Cancel Sign-In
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
                  <Microsoft size={15} /> Microsoft
                </button>
                <button
                  type="button"
                  role="tab"
                  aria-selected={tab === 'elyby'}
                  className={`auth-tab ${tab === 'elyby' ? 'active' : ''}`}
                  onClick={() => setTab('elyby')}
                >
                  <ElyByMark size={15} /> Ely.by
                </button>
                <button
                  type="button"
                  role="tab"
                  aria-selected={tab === 'offline'}
                  className={`auth-tab ${tab === 'offline' ? 'active' : ''}`}
                  onClick={() => setTab('offline')}
                >
                  <User size={15} /> Offline
                </button>
              </div>

              {tab === 'microsoft' && (
                <div className="auth-panel">
                  <p className="muted">
                    Full access to official Mojang &amp; Microsoft online servers, skins, and Realms.
                  </p>
                  <button
                    type="button"
                    className="btn microsoft-cta full"
                    disabled={anyBusy || !auth.configured}
                    onClick={() => void call('signIn')}
                  >
                    {busy ? <Spinner size={18} /> : <Microsoft size={18} />}
                    <span>{busy ? auth.message || 'Signing you in…' : 'Sign in with Microsoft'}</span>
                  </button>
                  {!auth.configured && (
                    <p className="muted tiny-note">Microsoft OAuth client ID is not configured in this build.</p>
                  )}
                </div>
              )}

              {tab === 'elyby' && (
                <form className="auth-panel" onSubmit={(e) => void handleElySubmit(e)}>
                  <p className="muted">
                    Authenticate with your <strong>Ely.by</strong> account for custom HD skins and Ely.by-enabled servers.
                  </p>
                  <label className="field-label">
                    Email or Username
                    <input
                      className="silk-input"
                      type="text"
                      value={elyUser}
                      autoComplete="username"
                      autoCapitalize="none"
                      spellCheck={false}
                      placeholder="player@example.com"
                      disabled={anyBusy}
                      onChange={(e) => {
                        setElyUser(e.target.value);
                        if (elyError) setElyError('');
                      }}
                    />
                  </label>
                  <label className="field-label">
                    Password
                    <input
                      className="silk-input"
                      type="password"
                      value={elyPass}
                      autoComplete="current-password"
                      placeholder="••••••••"
                      disabled={anyBusy}
                      onChange={(e) => {
                        setElyPass(e.target.value);
                        if (elyError) setElyError('');
                      }}
                    />
                  </label>

                  {elyNeeds2FA && (
                    <label className="field-label">
                      Two-Factor Code (6-digit TOTP)
                      <input
                        className="silk-input totp-input"
                        type="text"
                        inputMode="numeric"
                        maxLength={8}
                        value={elyTotp}
                        placeholder="123456"
                        disabled={anyBusy}
                        onChange={(e) => setElyTotp(e.target.value)}
                      />
                    </label>
                  )}

                  {!elyNeeds2FA && (
                    <button
                      type="button"
                      className="link-btn"
                      onClick={() => setElyNeeds2FA(true)}
                    >
                      Have 2FA enabled? Enter code
                    </button>
                  )}

                  {elyError && (
                    <div className="form-error" role="alert">
                      {elyError}
                    </div>
                  )}

                  <button type="submit" className="btn elyby-cta full" disabled={anyBusy}>
                    {elyBusy ? <Spinner size={16} /> : <ElyByMark size={16} />}
                    <span>{elyBusy ? 'Authenticating with Ely.by…' : 'Sign in with Ely.by'}</span>
                  </button>
                </form>
              )}

              {tab === 'offline' && (
                <form className="auth-panel" onSubmit={(e) => void handleOfflineSubmit(e)}>
                  <p className="muted">
                    Jump straight into singleplayer worlds or offline-mode LAN &amp; community servers.
                  </p>
                  <label className="field-label">
                    Offline Player Name
                    <input
                      className="silk-input"
                      type="text"
                      value={offlineName}
                      maxLength={16}
                      autoComplete="off"
                      autoCapitalize="none"
                      autoCorrect="off"
                      spellCheck={false}
                      placeholder="Player"
                      disabled={anyBusy}
                      onChange={(e) => {
                        setOfflineName(e.target.value);
                        if (offlineError) setOfflineError('');
                      }}
                    />
                  </label>
                  {offlineError && (
                    <div className="form-error" role="alert">
                      {offlineError}
                    </div>
                  )}
                  <button type="submit" className="btn brand full" disabled={anyBusy}>
                    {offlineBusy ? <Spinner size={16} /> : <Play size={16} />}
                    <span>{offlineBusy ? 'Opening dashboard…' : 'Continue with Offline Account'}</span>
                  </button>
                </form>
              )}

              {!busy && auth.message && <div className="inline-toast">{auth.message}</div>}
            </>
          )}
        </div>
      </section>

      {auth.error && (
        <ErrorCard
          error={auth.error}
          onRetry={auth.configured ? () => void call('signIn') : undefined}
          retryLabel="Try again"
        />
      )}
    </div>
  );
}
