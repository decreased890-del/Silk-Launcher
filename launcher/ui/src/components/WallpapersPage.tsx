import { useEffect, useState } from 'react';
import horizonBg from '../assets/silk-horizon.jpg';
import {
  subscribeWallpaperCatalog,
  subscribeWallpaperError,
  subscribeWallpaperProgress,
} from '../bridge';
import { Check, Download, Folder, Refresh, Spinner, Trash } from '../icons';
import type { RemoteWallpaper, WallpapersState } from '../types';

type SourceTab = 'all' | 'motionbgs' | 'moewalls' | 'library';

export function WallpapersPage({
  wallpapers,
  onUpdate,
}: {
  wallpapers: WallpapersState;
  onUpdate: (next: WallpapersState) => void;
}) {
  const [source, setSource] = useState<SourceTab>('all');
  const [page, setPage] = useState(1);
  const [catalog, setCatalog] = useState<RemoteWallpaper[]>([]);
  const [loading, setLoading] = useState(false);
  const [downloading, setDownloading] = useState<Record<string, number>>({});
  const [errorMsg, setErrorMsg] = useState<string | null>(null);

  useEffect(() => {
    const offCat = subscribeWallpaperCatalog((res) => {
      setCatalog(res.items || []);
      setLoading(false);
    });
    const offProg = subscribeWallpaperProgress(({ id, percent }) => {
      setDownloading((prev) => {
        if (percent >= 100) {
          const copy = { ...prev };
          delete copy[id];
          return copy;
        }
        return { ...prev, [id]: percent };
      });
    });
    const offErr = subscribeWallpaperError(({ error }) => {
      setErrorMsg(error);
      setDownloading({});
      setLoading(false);
    });
    return () => {
      offCat();
      offProg();
      offErr();
    };
  }, []);

  useEffect(() => {
    if (source === 'library') return;
    if (!window.falconAndroid?.fetchWallpaperCatalog) return;
    setLoading(true);
    setErrorMsg(null);
    window.falconAndroid.fetchWallpaperCatalog(source, page);
  }, [source, page]);

  const savedById = new Map(wallpapers.items.map((w) => [w.id, w]));

  const selectWallpaper = (id: string) => {
    const raw = window.falconAndroid?.selectWallpaper?.(id);
    if (raw) {
      try {
        onUpdate(JSON.parse(raw) as WallpapersState);
      } catch {
        // state event also updates
      }
    }
  };

  const deleteWallpaper = (id: string) => {
    const raw = window.falconAndroid?.deleteWallpaper?.(id);
    if (raw) {
      try {
        onUpdate(JSON.parse(raw) as WallpapersState);
      } catch {
        // ignore
      }
    }
  };

  const toggleAdaptive = () => {
    const raw = window.falconAndroid?.setAdaptiveTheme?.(!wallpapers.adaptiveThemeEnabled);
    if (raw) {
      try {
        onUpdate(JSON.parse(raw) as WallpapersState);
      } catch {
        // ignore
      }
    }
  };

  const startDownload = (item: RemoteWallpaper) => {
    setErrorMsg(null);
    setDownloading((prev) => ({ ...prev, [item.id]: 1 }));
    window.falconAndroid?.downloadWallpaper?.(JSON.stringify(item));
  };

  return (
    <div className="wp-shell">
      <div className="wp-header glass-panel">
        <div className="wp-header-left">
          <div className="wp-title-row">
            <h2 className="panel-heading" style={{ margin: 0 }}>LIVE WALLPAPERS</h2>
            <span className="pill-tag good">MOTIONBGS · MOEWALLS</span>
          </div>
          <p className="wp-sub">
            Stream & cache HD animated Minecraft wallpapers with adaptive Liquid Glass color theming.
          </p>
        </div>

        <div className="wp-header-actions">
          <button
            type="button"
            className={`pill-btn ${wallpapers.adaptiveThemeEnabled ? 'accent-active' : ''}`}
            onClick={toggleAdaptive}
            title="Dynamically adapt launcher accent glow and glass tint to your active wallpaper"
          >
            <span
              className="wp-color-dot"
              style={{ background: wallpapers.theme?.accent || '#7DD3FC' }}
            />
            <span>ADAPTIVE THEME: {wallpapers.adaptiveThemeEnabled ? 'ON' : 'OFF'}</span>
          </button>

          <button
            type="button"
            className="pill-btn"
            onClick={() => window.falconAndroid?.importWallpaperFromStorage?.()}
          >
            <Folder size={14} />
            <span>IMPORT VIDEO / IMAGE</span>
          </button>
        </div>
      </div>

      <div className="wp-toolbar">
        <div className="wp-source-pills">
          {(
            [
              ['all', 'ALL MINECRAFT'],
              ['motionbgs', 'MOTIONBGS'],
              ['moewalls', 'MOEWALLS'],
              ['library', `MY LIBRARY (${wallpapers.items.length + 1})`],
            ] as [SourceTab, string][]
          ).map(([id, label]) => (
            <button
              key={id}
              type="button"
              className={`pill-btn ${source === id ? 'accent-active' : ''}`}
              onClick={() => {
                setSource(id);
                setPage(1);
              }}
            >
              <span>{label}</span>
            </button>
          ))}
        </div>

        {source !== 'library' && (
          <div className="wp-pager">
            <button
              type="button"
              className="pill-btn tiny"
              disabled={page <= 1 || loading}
              onClick={() => setPage((p) => Math.max(1, p - 1))}
            >
              Prev
            </button>
            <span className="wp-page-num">Page {page}</span>
            <button
              type="button"
              className="pill-btn tiny"
              disabled={loading}
              onClick={() => setPage((p) => p + 1)}
            >
              Next
            </button>
            <button
              type="button"
              className="pill-btn tiny"
              disabled={loading}
              onClick={() => {
                setLoading(true);
                window.falconAndroid?.fetchWallpaperCatalog?.(source, page);
              }}
              title="Refresh catalog"
            >
              <Refresh size={13} />
            </button>
          </div>
        )}
      </div>

      {errorMsg && (
        <div className="glass-alert" style={{ marginBottom: 12 }}>
          <div className="glass-alert-body">
            <strong>{errorMsg}</strong>
          </div>
        </div>
      )}

      {source === 'library' ? (
        <div className="wp-grid">
          {/* Built-in Silk Horizon Default */}
          <article className={`wp-card glass-panel ${wallpapers.activeId === 'default' ? 'active' : ''}`}>
            <div className="wp-thumb-wrap">
              <img className="wp-thumb" src={horizonBg} alt="Silk Horizon" loading="lazy" />
              <span className="wp-badge">BUILT-IN</span>
              {wallpapers.activeId === 'default' && (
                <span className="wp-active-badge"><Check size={12} /> ACTIVE</span>
              )}
            </div>
            <div className="wp-card-body">
              <div className="wp-card-title">Silk Sunrise Horizon</div>
              <div className="wp-card-actions">
                <button
                  type="button"
                  className={`pill-btn tiny ${wallpapers.activeId === 'default' ? 'accent-active' : ''}`}
                  onClick={() => selectWallpaper('default')}
                >
                  {wallpapers.activeId === 'default' ? 'Applied' : 'Apply'}
                </button>
              </div>
            </div>
          </article>

          {wallpapers.items.map((item) => {
            const active = wallpapers.activeId === item.id;
            return (
              <article key={item.id} className={`wp-card glass-panel ${active ? 'active' : ''}`}>
                <div className="wp-thumb-wrap">
                  {item.kind === 'video' ? (
                    <video
                      className="wp-thumb"
                      src={item.mediaUrl}
                      poster={item.thumbUrl}
                      autoPlay
                      loop
                      muted
                      playsInline
                    />
                  ) : (
                    <img className="wp-thumb" src={item.mediaUrl} alt={item.title} loading="lazy" />
                  )}
                  <span className="wp-badge">{item.kind === 'video' ? 'LIVE MP4' : 'IMAGE'}</span>
                  {active && (
                    <span className="wp-active-badge"><Check size={12} /> ACTIVE</span>
                  )}
                  {item.theme?.accent && (
                    <span
                      className="wp-theme-swatch"
                      style={{ background: item.theme.accent }}
                      title={`Adaptive Accent ${item.theme.accent}`}
                    />
                  )}
                </div>
                <div className="wp-card-body">
                  <div className="wp-card-title" title={item.title}>{item.title}</div>
                  <div className="wp-card-actions">
                    <button
                      type="button"
                      className={`pill-btn tiny ${active ? 'accent-active' : ''}`}
                      onClick={() => selectWallpaper(item.id)}
                    >
                      {active ? 'Applied' : 'Apply'}
                    </button>
                    <button
                      type="button"
                      className="pill-btn tiny danger-text"
                      onClick={() => deleteWallpaper(item.id)}
                      title="Delete cached wallpaper"
                    >
                      <Trash size={12} />
                    </button>
                  </div>
                </div>
              </article>
            );
          })}
        </div>
      ) : (
        <>
          {loading && catalog.length === 0 ? (
            <div className="wp-loading glass-panel">
              <Spinner size={22} />
              <span>Fetching live Minecraft wallpapers from MotionBGs &amp; MoeWalls…</span>
            </div>
          ) : (
            <div className="wp-grid">
              {catalog.map((item) => {
                const saved = savedById.get(item.id);
                const active = wallpapers.activeId === item.id;
                const pct = downloading[item.id];
                const isDownloading = typeof pct === 'number';

                return (
                  <article key={item.id} className={`wp-card glass-panel ${active ? 'active' : ''}`}>
                    <div className="wp-thumb-wrap">
                      {saved?.kind === 'video' ? (
                        <video
                          className="wp-thumb"
                          src={saved.mediaUrl}
                          poster={item.thumbUrl}
                          autoPlay
                          loop
                          muted
                          playsInline
                        />
                      ) : (
                        <img
                          className="wp-thumb"
                          src={item.thumbUrl || horizonBg}
                          alt={item.title}
                          loading="lazy"
                          onError={(e) => {
                            (e.currentTarget as HTMLImageElement).src = horizonBg;
                          }}
                        />
                      )}
                      <span className="wp-badge">
                        {item.source === 'moewalls' ? 'MOEWALLS' : 'MOTIONBGS'}
                      </span>
                      {active && (
                        <span className="wp-active-badge"><Check size={12} /> ACTIVE</span>
                      )}
                      {isDownloading && (
                        <div className="wp-dl-overlay">
                          <Spinner size={18} />
                          <span>{pct}%</span>
                        </div>
                      )}
                    </div>
                    <div className="wp-card-body">
                      <div className="wp-card-title" title={item.title}>{item.title}</div>
                      <div className="wp-card-actions">
                        {saved ? (
                          <button
                            type="button"
                            className={`pill-btn tiny ${active ? 'accent-active' : ''}`}
                            onClick={() => selectWallpaper(saved.id)}
                          >
                            {active ? 'Applied' : 'Apply'}
                          </button>
                        ) : (
                          <button
                            type="button"
                            className="pill-btn tiny accent-active"
                            disabled={isDownloading}
                            onClick={() => startDownload(item)}
                          >
                            <Download size={12} />
                            <span>{isDownloading ? `${pct}%` : 'Download & Apply'}</span>
                          </button>
                        )}
                      </div>
                    </div>
                  </article>
                );
              })}
            </div>
          )}
        </>
      )}
    </div>
  );
}
