import { call } from '../bridge';
import { Check, Cross, Minus, Spinner } from '../icons';
import { falconLogo } from '../logo';
import type { LauncherState, StepState } from '../types';
import { ErrorCard } from './ErrorCard';

function StepIcon({ status }: { status: StepState['status'] }) {
  if (status === 'done') return <span className="step-icon done"><Check size={12} /></span>;
  if (status === 'error') return <span className="step-icon error"><Cross size={12} /></span>;
  if (status === 'active') return <span className="step-icon active"><Spinner size={14} /></span>;
  if (status === 'skipped') return <span className="step-icon skipped"><Minus size={12} /></span>;
  return <span className="step-icon pending" />;
}

export function Setup({ state }: { state: LauncherState }) {
  const steps = state.setup.steps;
  const finished = steps.filter((s) => s.status === 'done' || s.status === 'skipped').length;
  const percent = steps.length ? Math.round((finished / steps.length) * 100) : 0;
  const error = state.setup.error;

  return (
    <div className="setup-shell">
      <section className="glass-card setup-card">
        <header className="setup-head">
          <img src={falconLogo} alt="" width={42} height={42} draggable={false} />
          <div>
            <span className="eyebrow">FIRST-TIME INITIALIZATION</span>
            <h1>Setting up Silk Launcher</h1>
          </div>
          <span className="setup-pct">{percent}%</span>
        </header>

        <div className="bar" role="progressbar" aria-valuenow={percent} aria-valuemin={0} aria-valuemax={100}>
          <div className="bar-fill" style={{ width: `${percent}%` }} />
        </div>

        <ul className="steps-list">
          {steps.map((step) => (
            <li key={step.id} className={`step-row ${step.status}`}>
              <StepIcon status={step.status} />
              <div className="step-text">
                <div className="step-label">{step.label}</div>
                {step.detail && <div className="step-detail">{step.detail}</div>}
              </div>
            </li>
          ))}
        </ul>
      </section>
      {error && <ErrorCard error={error} onRetry={() => void call('retrySetup')} retryLabel="Retry setup" />}
    </div>
  );
}
