import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import { call } from '../bridge';
import { Check, Copy, Folder, Refresh, Search } from '../icons';

type LevelFilter = 'all' | 'warn' | 'error';

function classifyLine(line: string): 'error' | 'warn' | 'info' {
  const u = line.toUpperCase();
  if (u.includes('ERROR') || u.includes('CRASH') || u.includes('FATAL') || u.includes('SIGSEGV') || u.includes('SIGABRT') || u.includes('FAIL')) {
    return 'error';
  }
  if (u.includes('WARN') || u.includes('FALLBACK') || u.includes('TIMEOUT')) {
    return 'warn';
  }
  return 'info';
}

export function LogsPage() {
  const [text, setText] = useState('');
  const [copied, setCopied] = useState(false);
  const [loaded, setLoaded] = useState(false);
  const [level, setLevel] = useState<LevelFilter>('all');
  const [query, setQuery] = useState('');
  const box = useRef<HTMLDivElement>(null);

  const load = useCallback(() => {
    call<{ text: string }>('getLog')
      .then((result) => setText(result.text))
      .catch(() => setText('The log could not be read.'))
      .finally(() => setLoaded(true));
  }, []);

  useEffect(() => {
    load();
    const timer = window.setInterval(load, 3500);
    return () => window.clearInterval(timer);
  }, [load]);

  const lines = useMemo(() => {
    if (!text) return [];
    const q = query.trim().toLowerCase();
    return text
      .split(/\r?\n/)
      .map((raw, idx) => ({ idx, raw, kind: classifyLine(raw) }))
      .filter((entry) => {
        if (level === 'error' && entry.kind !== 'error') return false;
        if (level === 'warn' && entry.kind === 'info') return false;
        if (q && !entry.raw.toLowerCase().includes(q)) return false;
        return true;
      });
  }, [text, level, query]);

  useEffect(() => {
    if (box.current) box.current.scrollTop = box.current.scrollHeight;
  }, [lines.length]);

  return (
    <div className="silk-page logs-page">
      <section className="glass-card logs-shell">
        <div className="logs-toolbar">
          <div className="logs-title-group">
            <span className="live-dot" />
            <h2>Live Console</h2>
            <span className="muted-tiny">{lines.length} lines</span>
          </div>

          <div className="seg-pills">
            {(['all', 'warn', 'error'] as const).map((lvl) => (
              <button
                key={lvl}
                type="button"
                className={`seg-pill ${level === lvl ? 'active' : ''}`}
                onClick={() => setLevel(lvl)}
              >
                {lvl === 'all' ? 'All' : lvl === 'warn' ? 'Warn+' : 'Errors'}
              </button>
            ))}
          </div>

          <label className="search-box compact">
            <Search size={13} />
            <input
              type="search"
              placeholder="Filter log…"
              value={query}
              onChange={(e) => setQuery(e.target.value)}
              spellCheck={false}
            />
          </label>

          <div className="btn-row">
            <button type="button" className="btn tiny" onClick={load}>
              <Refresh size={13} /> Refresh
            </button>
            <button
              type="button"
              className="btn tiny"
              onClick={() => {
                if (navigator.clipboard?.writeText) void navigator.clipboard.writeText(text).catch(() => undefined);
                setCopied(true);
                window.setTimeout(() => setCopied(false), 1600);
              }}
            >
              {copied ? <Check size={13} /> : <Copy size={13} />} {copied ? 'Copied' : 'Copy'}
            </button>
            <button type="button" className="btn tiny" onClick={() => void call('openFolder', { which: 'logs' })}>
              <Folder size={13} /> Folder
            </button>
          </div>
        </div>

        <div className="log-terminal" ref={box} tabIndex={0}>
          {lines.length > 0 ? (
            lines.map((entry) => (
              <div key={entry.idx} className={`log-line ${entry.kind}`}>
                {entry.raw || '\u00A0'}
              </div>
            ))
          ) : (
            <div className="log-empty">{loaded ? 'No log entries match this filter.' : 'Loading log…'}</div>
          )}
        </div>
      </section>
    </div>
  );
}
