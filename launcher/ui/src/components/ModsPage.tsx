import { useCallback, useEffect, useRef, useState } from 'react';
import { call } from '../bridge';
import { formatCount } from '../format';
import { Box, Check, Download, Folder, Search, ShieldAlert, Sparkles, Spinner } from '../icons';
import type { LauncherState, ModHit, ModSearchResult } from '../types';
import { ErrorCard } from './ErrorCard';
import { ShadersPage } from './ShadersPage';

const loaders = [
  { value: '', label: 'All' },
  { value: 'fabric', label: 'Fabric' },
  { value: 'neoforge', label: 'NeoForge' },
  { value: 'forge', label: 'Forge' },
  { value: 'quilt', label: 'Quilt' },
];

function ModCard({ hit, state, onInstall, failure }: { hit: ModHit; state: LauncherState; onInstall: (hit: ModHit) => void; failure?: string }) {
  const installed = state.mods.installed[hit.projectId];
  const busy = state.mods.busy[hit.projectId];
  return (
    <li className={`glass-card mod-card ${hit.blocked ? 'blocked' : ''}`}>
      {hit.icon ? (
        <img className="mod-icon" src={hit.icon} alt="" width={54} height={54} draggable={false} />
      ) : (
        <span className="mod-icon placeholder" aria-hidden="true">
          <Box size={22} />
        </span>
      )}
      <div className="mod-body">
        <div className="mod-head">
          <span className="mod-title">{hit.title}</span>
          {hit.author && <span className="mod-author">by {hit.author}</span>}
        </div>
        <p className="mod-desc">{hit.description}</p>
        <div className="mod-meta">
          <span className="dl-count">
            <Download size={12} /> {formatCount(hit.downloads)}
          </span>
          {hit.categories.slice(0, 3).map((cat) => (
            <span className="chip" key={cat}>
              {cat}
            </span>
          ))}
        </div>
        {hit.blocked && <div className="mod-err">{hit.blockedReason || 'Optimization mods are not compatible with Silk.'}</div>}
        {failure && <div className="mod-err">{failure}</div>}
      </div>
      <div className="mod-action">
        {hit.blocked ? (
          <button type="button" className="btn tiny" disabled title={hit.blockedReason}>
            <ShieldAlert size={13} /> Blocked
          </button>
        ) : busy ? (
          <button type="button" className="btn tiny" disabled>
            <Spinner size={13} /> Installing
          </button>
        ) : installed ? (
          <button type="button" className="btn tiny installed" disabled title={installed.file}>
            <Check size={13} /> Installed
          </button>
        ) : (
          <button type="button" className="btn tiny brand" onClick={() => onInstall(hit)}>
            <Download size={13} /> Install
          </button>
        )}
        {installed && !busy && <span className="mod-ver">{installed.version}</span>}
      </div>
    </li>
  );
}

export function ModsPage({ state }: { state: LauncherState }) {
  const [section, setSection] = useState<'mods' | 'shaders'>('mods');
  const [text, setText] = useState('');
  const [loader, setLoader] = useState('');
  const [hits, setHits] = useState<ModHit[]>([]);
  const [total, setTotal] = useState(0);
  const [loading, setLoading] = useState(true);
  const [error, setError] = useState<{ code?: string; message?: string } | null>(null);
  const [failures, setFailures] = useState<Record<string, string>>({});
  const latest = useRef(0);

  const search = useCallback((query: string, loaderValue: string, offset: number) => {
    const mine = ++latest.current;
    setLoading(true);
    setError(null);
    call<ModSearchResult>('searchMods', { query, loader: loaderValue, offset })
      .then((result) => {
        if (mine !== latest.current || result.superseded) return;
        setHits((prev) => (offset === 0 ? result.hits : [...prev, ...result.hits]));
        setTotal(result.total);
        setLoading(false);
      })
      .catch((reason: Error) => {
        if (mine !== latest.current) return;
        setError({ code: 'network', message: reason.message });
        setLoading(false);
      });
  }, []);

  useEffect(() => {
    if (section !== 'mods') return;
    const timer = window.setTimeout(() => search(text.trim(), loader, 0), text === '' ? 0 : 350);
    return () => window.clearTimeout(timer);
  }, [text, loader, section, search]);

  const install = (hit: ModHit) => {
    setFailures((prev) => {
      const rest = { ...prev };
      delete rest[hit.projectId];
      return rest;
    });
    call('installMod', { projectId: hit.projectId, title: hit.title, loader }).catch((reason: Error) =>
      setFailures((prev) => ({ ...prev, [hit.projectId]: reason.message }))
    );
  };

  if (section === 'shaders') {
    return (
      <div className="silk-page">
        <div className="glass-card toolbar-bar">
          <div className="seg-pills">
            <button type="button" className="seg-pill" onClick={() => setSection('mods')}>
              <Box size={13} /> Mods
            </button>
            <button type="button" className="seg-pill active" onClick={() => setSection('shaders')}>
              <Sparkles size={13} /> Shaders
            </button>
          </div>
          <button type="button" className="btn small" onClick={() => void call('openFolder', { which: 'shaders' })}>
            <Folder size={14} /> Open Shaders Folder
          </button>
        </div>
        <ShadersPage state={state} />
      </div>
    );
  }

  const more = hits.length < total;

  return (
    <div className="silk-page">
      <div className="glass-card toolbar-bar">
        <div className="seg-pills">
          <button type="button" className="seg-pill active" onClick={() => setSection('mods')}>
            <Box size={13} /> Mods
          </button>
          <button type="button" className="seg-pill" onClick={() => setSection('shaders')}>
            <Sparkles size={13} /> Shaders
          </button>
        </div>

        <label className="search-box">
          <Search size={14} />
          <input
            type="search"
            placeholder={`Search Modrinth for MC ${state.mods.gameVersion}…`}
            value={text}
            onChange={(e) => setText(e.target.value)}
            spellCheck={false}
          />
        </label>

        <div className="loader-pills">
          {loaders.map((l) => (
            <button
              key={l.value || 'all'}
              type="button"
              className={`chip-btn ${loader === l.value ? 'active' : ''}`}
              onClick={() => setLoader(l.value)}
            >
              {l.label}
            </button>
          ))}
        </div>

        <button type="button" className="btn small" onClick={() => void call('openFolder', { which: 'mods' })}>
          <Folder size={14} /> Folder
        </button>
      </div>

      {/* Compact notice */}
      <div className="compact-notice">
        <ShieldAlert size={15} />
        <span>
          Optimization mods (Sodium, Lithium, Iris, FerriteCore) are incompatible with Silk&rsquo;s native C++ engine and are filtered automatically.
          {state.mods.blocked.length > 0 && ` (${state.mods.blocked.length} found in mods folder)`}
        </span>
      </div>

      {error && <ErrorCard error={error} onRetry={() => search(text.trim(), loader, 0)} />}

      {hits.length > 0 && (
        <ul className="mods-grid">
          {hits.map((hit) => (
            <ModCard key={hit.projectId} hit={hit} state={state} onInstall={install} failure={failures[hit.projectId]} />
          ))}
        </ul>
      )}

      {loading && (
        <div className="center-note">
          <Spinner size={16} /> Loading mods from Modrinth…
        </div>
      )}

      {!loading && !error && hits.length === 0 && (
        <div className="center-note muted">No mods matched &ldquo;{text}&rdquo; for Minecraft {state.mods.gameVersion}.</div>
      )}

      {!loading && more && (
        <div className="center-note">
          <button type="button" className="btn" onClick={() => search(text.trim(), loader, hits.length)}>
            Load more ({hits.length} of {total})
          </button>
        </div>
      )}
    </div>
  );
}
