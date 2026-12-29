import { call } from '../bridge';
import { Check, Cross, Spinner } from '../icons';
import type { LauncherState } from '../types';
import { ErrorCard } from './ErrorCard';

export function Setup({ state }: { state: LauncherState }) {
  const steps = state.setup.steps;
  const finished = steps.filter((s) => s.status === 'done' || s.status === 'skipped').length;
  const percent = steps.length ? Math.round((finished / steps.length) * 100) : 0;
  const activeStep = steps.find((s) => s.status === 'active') ?? steps[steps.length - 1];
  const error = state.setup.error;

  return (
    <div className="setup-horizon">
      {error && (
        <div className="setup-err">
          <ErrorCard error={error} onRetry={() => void call('retrySetup')} retryLabel="Retry setup" />
        </div>
      )}

      <section className="glass-panel setup-dock">
        <div className="setup-dock-head">
          <h1>PREPARING GAME FILES</h1>
          <span className="setup-pct">{percent}%</span>
        </div>

        <div className="bar thick" role="progressbar" aria-valuenow={percent} aria-valuemin={0} aria-valuemax={100}>
          <div className="bar-fill" style={{ width: `${Math.max(percent, 6)}%` }} />
        </div>

        {activeStep && (
          <p className="setup-detail">
            {activeStep.label}
            {activeStep.detail ? ` · ${activeStep.detail}` : ''}
          </p>
        )}

        <div className="setup-step-pills">
          {steps.map((step, i) => (
            <span key={step.id} className={`setup-pill ${step.status}`}>
              <span className="setup-pill-num">{i + 1}.</span>
              <span>{step.label}</span>
              {step.status === 'done' && <Check size={12} />}
              {step.status === 'active' && <Spinner size={12} />}
              {step.status === 'error' && <Cross size={12} />}
            </span>
          ))}
        </div>
      </section>
    </div>
  );
}
