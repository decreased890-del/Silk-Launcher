import { useState } from 'react';
import type { FormEvent } from 'react';
import { call } from '../bridge';
import { Lock, Microsoft, Play, Spinner } from '../icons';
import { falconLogo } from '../logo';
import type { LauncherState } from '../types';
import { ErrorCard } from './ErrorCard';

const VALID_OFFLINE_NAME = /^[A-Za-z0-9_]{1,16}$/;

export function SignIn({ state }: { state: LauncherState }) {
  const { auth } = state;
  const waiting = auth.status === 'waiting';
  const busy = auth.status === 'working';
  const [offlineName, setOfflineName] = useState('Player');
  const [offlineError, setOfflineError] = useState('');
  const [offlineBusy, setOfflineBusy] = useState(false);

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

  return (
    <main className="page centered">
      <div className="auth-stack">
        <section className="auth-card">
          <header className="auth-banner">
            <img className="auth-logo" src={falconLogo} alt="" width={64} height={64} draggable={false} />
            <h1>{waiting ? 'Finish in the Microsoft window' : 'Sign in to Silk Launcher'}</h1>
          </header>
          <div className="auth-body">
            {waiting ? (
              <>
                <p>Sign in with the account you play Minecraft with. This page continues by itself.</p>
                <div className="auth-wait">
                  <Spinner size={18} /> Waiting for Microsoft…
                </div>
                <button className="btn" onClick={() => void call('cancelSignIn')}>
                  Cancel
                </button>
              </>
            ) : (
              <>
                <p>Sign in with Microsoft for online servers, or jump straight into the dashboard with an offline player name.</p>
                <button className="btn microsoft" disabled={busy || offlineBusy || !auth.configured} onClick={() => void call('signIn')}>
                  {busy ? <Spinner size={18} /> : <Microsoft size={18} />}
                  {busy ? auth.message || 'Signing you in…' : 'Sign in with Microsoft'}
                </button>

                <div className="auth-divider" aria-hidden="true">
                  <span>or play offline</span>
                </div>

                <form className="offline-form" onSubmit={(e) => void handleOfflineSubmit(e)}>
                  <label className="offline-label" htmlFor="offline-username">
                    Offline player name
                  </label>
                  <input
                    id="offline-username"
                    className="offline-input"
                    type="text"
                    value={offlineName}
                    maxLength={16}
                    autoComplete="off"
                    autoCapitalize="none"
                    autoCorrect="off"
                    spellCheck={false}
                    placeholder="Player"
                    disabled={busy || offlineBusy}
                    onChange={(e) => {
                      setOfflineName(e.target.value);
                      if (offlineError) setOfflineError('');
                    }}
                  />
                  {offlineError && <div className="offline-error" role="alert">{offlineError}</div>}
                  <button className="btn brand offline" type="submit" disabled={busy || offlineBusy}>
                    {offlineBusy ? <Spinner size={16} /> : <Play size={16} />}
                    {offlineBusy ? 'Opening dashboard…' : 'Continue with Offline Account'}
                  </button>
                </form>

                {!busy && auth.message && <div className="auth-note">{auth.message}</div>}
                <div className="auth-fine">
                  <Lock size={13} /> {state.app.platform === 'windows' ? 'Your sign-in is stored encrypted for your Windows user only.' : 'Your account is kept locally on this device.'}
                </div>
              </>
            )}
          </div>
        </section>
        {auth.error && <ErrorCard error={auth.error} onRetry={auth.configured ? () => void call('signIn') : undefined} retryLabel="Try again" />}
      </div>
    </main>
  );
}
