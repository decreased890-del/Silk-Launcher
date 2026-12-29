import { useEffect, useRef, useState } from 'react';
import { Check, Folder, Trash } from '../icons';
import type { LauncherState, SkinsState } from '../types';

/** Renders a crisp pixel-art front or back Minecraft character preview (+ optional cape) from 64x64 skin PNG. */
function SkinPreviewCanvas({
  skinUrl,
  capeUrl,
  slim,
  view,
}: {
  skinUrl: string;
  capeUrl: string;
  slim: boolean;
  view: 'front' | 'back';
}) {
  const canvasRef = useRef<HTMLCanvasElement>(null);

  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    const ctx = canvas.getContext('2d');
    if (!ctx) return;

    const w = canvas.width;
    const h = canvas.height;
    ctx.clearRect(0, 0, w, h);
    ctx.imageSmoothingEnabled = false;

    const drawChar = (skinImg: HTMLImageElement | null, capeImg: HTMLImageElement | null) => {
      ctx.clearRect(0, 0, w, h);
      ctx.imageSmoothingEnabled = false;
      const scale = 6; // 1 MC pixel = 6px -> character is 16*6=96px wide, 32*6=192px tall
      const cx = Math.floor(w / 2);
      const topY = 14;
      const armW = slim ? 3 : 4;

      const blit = (
        img: HTMLImageElement,
        sx: number,
        sy: number,
        sw: number,
        sh: number,
        dx: number,
        dy: number,
        dw = sw,
        dh = sh
      ) => {
        ctx.drawImage(img, sx, sy, sw, sh, cx + dx * scale, topY + dy * scale, dw * scale, dh * scale);
      };

      // Subtle floor shadow
      ctx.fillStyle = 'rgba(0, 0, 0, 0.34)';
      ctx.beginPath();
      ctx.ellipse(cx, topY + 32 * scale + 2, 54, 10, 0, 0, Math.PI * 2);
      ctx.fill();

      // If front view and cape equipped, draw cape subtly behind legs
      if (view === 'front' && capeImg) {
        ctx.drawImage(capeImg, 1, 1, 10, 16, cx - 5 * scale, topY + 8 * scale, 10 * scale, 16 * scale);
      }

      if (skinImg) {
        const is64 = skinImg.height >= 64;
        if (view === 'front') {
          // Head + hat
          blit(skinImg, 8, 8, 8, 8, -4, 0);
          blit(skinImg, 40, 8, 8, 8, -4, 0);
          // Body + jacket
          blit(skinImg, 20, 20, 8, 12, -4, 8);
          if (is64) blit(skinImg, 20, 36, 8, 12, -4, 8);
          // Right arm (viewer left)
          blit(skinImg, 44, 20, armW, 12, -4 - armW, 8);
          if (is64) blit(skinImg, 44, 36, armW, 12, -4 - armW, 8);
          // Left arm (viewer right)
          if (is64) {
            blit(skinImg, 36, 52, armW, 12, 4, 8);
            blit(skinImg, 52, 52, armW, 12, 4, 8);
          } else {
            blit(skinImg, 44, 20, armW, 12, 4, 8);
          }
          // Right leg
          blit(skinImg, 4, 20, 4, 12, -4, 20);
          if (is64) blit(skinImg, 4, 36, 4, 12, -4, 20);
          // Left leg
          if (is64) {
            blit(skinImg, 20, 52, 4, 12, 0, 20);
            blit(skinImg, 4, 52, 4, 12, 0, 20);
          } else {
            blit(skinImg, 4, 20, 4, 12, 0, 20);
          }
        } else {
          // Back view: Head + hat
          blit(skinImg, 24, 8, 8, 8, -4, 0);
          blit(skinImg, 56, 8, 8, 8, -4, 0);
          // Body back
          blit(skinImg, 32, 20, 8, 12, -4, 8);
          if (is64) blit(skinImg, 32, 36, 8, 12, -4, 8);
          // Arms back
          blit(skinImg, 44 + armW + 4, 20, armW, 12, 4, 8);
          if (is64) blit(skinImg, 36 + armW + 4, 52, armW, 12, -4 - armW, 8);
          else blit(skinImg, 44 + armW + 4, 20, armW, 12, -4 - armW, 8);
          // Legs back
          blit(skinImg, 12, 20, 4, 12, 0, 20);
          if (is64) blit(skinImg, 28, 52, 4, 12, -4, 20);
          else blit(skinImg, 12, 20, 4, 12, -4, 20);
          // Cape rendered cleanly over back!
          if (capeImg) {
            ctx.drawImage(capeImg, 1, 1, 10, 16, cx - 5 * scale, topY + 8 * scale, 10 * scale, 16 * scale);
          }
        }
      } else {
        // Placeholder silhouette when using account default
        ctx.fillStyle = 'rgba(255,255,255,0.14)';
        ctx.fillRect(cx - 4 * scale, topY, 8 * scale, 8 * scale);
        ctx.fillRect(cx - 4 * scale, topY + 8 * scale, 8 * scale, 12 * scale);
        ctx.fillRect(cx - (4 + armW) * scale, topY + 8 * scale, armW * scale, 12 * scale);
        ctx.fillRect(cx + 4 * scale, topY + 8 * scale, armW * scale, 12 * scale);
        ctx.fillRect(cx - 4 * scale, topY + 20 * scale, 8 * scale, 12 * scale);
        if (view === 'back' && capeImg) {
          ctx.drawImage(capeImg, 1, 1, 10, 16, cx - 5 * scale, topY + 8 * scale, 10 * scale, 16 * scale);
        }
      }
    };

    let alive = true;
    let loadedSkin: HTMLImageElement | null = null;
    let loadedCape: HTMLImageElement | null = null;
    let remaining = (skinUrl ? 1 : 0) + (capeUrl ? 1 : 0);

    if (remaining === 0) {
      drawChar(null, null);
      return;
    }

    const done = () => {
      remaining -= 1;
      if (alive && remaining <= 0) drawChar(loadedSkin, loadedCape);
    };

    if (skinUrl) {
      const img = new Image();
      img.crossOrigin = 'anonymous';
      img.onload = () => {
        loadedSkin = img;
        done();
      };
      img.onerror = done;
      img.src = skinUrl;
    }
    if (capeUrl) {
      const img = new Image();
      img.crossOrigin = 'anonymous';
      img.onload = () => {
        loadedCape = img;
        done();
      };
      img.onerror = done;
      img.src = capeUrl;
    }

    return () => {
      alive = false;
    };
  }, [skinUrl, capeUrl, slim, view]);

  return <canvas ref={canvasRef} width={168} height={224} className="skin-preview-canvas" />;
}

function SkinHeadThumb({ url }: { url: string }) {
  const ref = useRef<HTMLCanvasElement>(null);
  useEffect(() => {
    const c = ref.current;
    if (!c) return;
    const ctx = c.getContext('2d');
    if (!ctx) return;
    const img = new Image();
    img.crossOrigin = 'anonymous';
    img.onload = () => {
      ctx.clearRect(0, 0, c.width, c.height);
      ctx.imageSmoothingEnabled = false;
      ctx.drawImage(img, 8, 8, 8, 8, 0, 0, c.width, c.height);
      ctx.drawImage(img, 40, 8, 8, 8, 0, 0, c.width, c.height);
    };
    img.src = url;
  }, [url]);
  return <canvas ref={ref} width={44} height={44} className="skin-head-thumb" />;
}

function CapeThumb({ url }: { url: string }) {
  const ref = useRef<HTMLCanvasElement>(null);
  useEffect(() => {
    const c = ref.current;
    if (!c) return;
    const ctx = c.getContext('2d');
    if (!ctx) return;
    const img = new Image();
    img.crossOrigin = 'anonymous';
    img.onload = () => {
      ctx.clearRect(0, 0, c.width, c.height);
      ctx.imageSmoothingEnabled = false;
      ctx.drawImage(img, 1, 1, 10, 16, 4, 0, 32, 52);
    };
    img.src = url;
  }, [url]);
  return <canvas ref={ref} width={40} height={52} className="cape-thumb-canvas" />;
}

export function SkinsPage({
  state,
  skins,
  onUpdate,
}: {
  state: LauncherState;
  skins: SkinsState;
  onUpdate: (next: SkinsState) => void;
}) {
  const [subTab, setSubTab] = useState<'skins' | 'capes'>('skins');
  const [view, setView] = useState<'front' | 'back'>('front');

  const activeSkin = skins.skins.find((s) => s.id === skins.activeSkinId) || null;
  const activeCape = skins.capes.find((c) => c.id === skins.activeCapeId) || null;

  const applyUpdate = (raw?: string) => {
    if (!raw) return;
    try {
      onUpdate(JSON.parse(raw) as SkinsState);
    } catch {
      // event will also update
    }
  };

  return (
    <div className="skins-shell">
      {/* Left live 3D-style Character & Cape Preview stage */}
      <aside className="skin-stage glass-panel">
        <div className="skin-stage-top">
          <span className="pill-tag good">ALL ACCOUNTS</span>
          <div className="skin-view-toggle">
            <button
              type="button"
              className={`pill-btn tiny ${view === 'front' ? 'accent-active' : ''}`}
              onClick={() => setView('front')}
            >
              Front
            </button>
            <button
              type="button"
              className={`pill-btn tiny ${view === 'back' ? 'accent-active' : ''}`}
              onClick={() => setView('back')}
            >
              Back / Cape
            </button>
          </div>
        </div>

        <div className="skin-stage-canvas-wrap">
          <SkinPreviewCanvas
            skinUrl={activeSkin?.textureUrl || ''}
            capeUrl={activeCape?.textureUrl || ''}
            slim={skins.activeSkinSlim}
            view={view}
          />
        </div>

        <div className="skin-stage-meta">
          <div className="skin-stage-player">{state.account?.name || 'Player'}</div>
          <div className="skin-stage-detail">
            Skin: <strong>{activeSkin ? activeSkin.name : 'Account Default'}</strong>
          </div>
          <div className="skin-stage-detail">
            Cape: <strong>{activeCape ? activeCape.name : 'None'}</strong>
          </div>
        </div>

        <div className="skin-model-row">
          <span className="skin-model-label">ARM MODEL</span>
          <div className="seg-group">
            <button
              type="button"
              className={`seg-btn ${!skins.activeSkinSlim ? 'active' : ''}`}
              onClick={() => applyUpdate(window.falconAndroid?.setSkinSlim?.(false))}
            >
              Classic (4px)
            </button>
            <button
              type="button"
              className={`seg-btn ${skins.activeSkinSlim ? 'active' : ''}`}
              onClick={() => applyUpdate(window.falconAndroid?.setSkinSlim?.(true))}
            >
              Slim (3px)
            </button>
          </div>
        </div>
      </aside>

      {/* Right Skin & Cape Library */}
      <section className="skin-library glass-panel">
        <div className="skin-lib-head">
          <div className="wp-source-pills">
            <button
              type="button"
              className={`pill-btn ${subTab === 'skins' ? 'accent-active' : ''}`}
              onClick={() => setSubTab('skins')}
            >
              <span>SKINS ({skins.skins.length})</span>
            </button>
            <button
              type="button"
              className={`pill-btn ${subTab === 'capes' ? 'accent-active' : ''}`}
              onClick={() => {
                setSubTab('capes');
                setView('back');
              }}
            >
              <span>CAPES ({skins.capes.length})</span>
            </button>
          </div>

          <div className="wp-header-actions">
            {subTab === 'skins' ? (
              <button
                type="button"
                className="pill-btn accent-active"
                onClick={() => window.falconAndroid?.importSkinPng?.()}
              >
                <Folder size={14} />
                <span>IMPORT SKIN PNG</span>
              </button>
            ) : (
              <button
                type="button"
                className="pill-btn accent-active"
                onClick={() => window.falconAndroid?.importCapePng?.()}
              >
                <Folder size={14} />
                <span>IMPORT CAPE PNG</span>
              </button>
            )}
          </div>
        </div>

        <p className="wp-sub" style={{ marginBottom: 14 }}>
          Custom skins &amp; capes render in 1st-person hand, 3rd-person, inventory preview, and work identically on Offline, Ely.by, and Microsoft accounts.
        </p>

        {subTab === 'skins' ? (
          <div className="skin-grid">
            {/* Account default option */}
            <div className={`skin-card ${skins.activeSkinId === '' ? 'active' : ''}`}>
              <div className="skin-card-head">
                <div className="skin-default-icon">DEF</div>
                <div className="skin-card-info">
                  <div className="skin-card-name">Account Default</div>
                  <div className="skin-card-meta">Use Mojang / Ely.by / Steve</div>
                </div>
              </div>
              <div className="skin-card-actions">
                <button
                  type="button"
                  className={`pill-btn tiny ${skins.activeSkinId === '' ? 'accent-active' : ''}`}
                  onClick={() => applyUpdate(window.falconAndroid?.equipSkin?.(''))}
                >
                  {skins.activeSkinId === '' ? (
                    <>
                      <Check size={12} /> Equipped
                    </>
                  ) : (
                    'Use Default'
                  )}
                </button>
              </div>
            </div>

            {skins.skins.map((s) => {
              const active = skins.activeSkinId === s.id;
              return (
                <div key={s.id} className={`skin-card ${active ? 'active' : ''}`}>
                  <div className="skin-card-head">
                    <SkinHeadThumb url={s.textureUrl} />
                    <div className="skin-card-info">
                      <div className="skin-card-name" title={s.name}>{s.name}</div>
                      <div className="skin-card-meta">
                        {s.slim ? 'Slim (3px)' : 'Classic (4px)'} · {s.builtin ? 'Preset' : 'Custom PNG'}
                      </div>
                    </div>
                  </div>
                  <div className="skin-card-actions">
                    <button
                      type="button"
                      className={`pill-btn tiny ${active ? 'accent-active' : ''}`}
                      onClick={() => applyUpdate(window.falconAndroid?.equipSkin?.(s.id))}
                    >
                      {active ? (
                        <>
                          <Check size={12} /> Equipped
                        </>
                      ) : (
                        'Equip'
                      )}
                    </button>
                    {!s.builtin && (
                      <button
                        type="button"
                        className="pill-btn tiny danger-text"
                        onClick={() => applyUpdate(window.falconAndroid?.deleteSkin?.(s.id))}
                        title="Delete skin"
                      >
                        <Trash size={12} />
                      </button>
                    )}
                  </div>
                </div>
              );
            })}
          </div>
        ) : (
          <div className="skin-grid">
            {/* No cape option */}
            <div className={`skin-card ${skins.activeCapeId === '' ? 'active' : ''}`}>
              <div className="skin-card-head">
                <div className="skin-default-icon">OFF</div>
                <div className="skin-card-info">
                  <div className="skin-card-name">No Cape</div>
                  <div className="skin-card-meta">Hide custom cape</div>
                </div>
              </div>
              <div className="skin-card-actions">
                <button
                  type="button"
                  className={`pill-btn tiny ${skins.activeCapeId === '' ? 'accent-active' : ''}`}
                  onClick={() => applyUpdate(window.falconAndroid?.equipCape?.(''))}
                >
                  {skins.activeCapeId === '' ? (
                    <>
                      <Check size={12} /> Equipped
                    </>
                  ) : (
                    'None'
                  )}
                </button>
              </div>
            </div>

            {skins.capes.map((c) => {
              const active = skins.activeCapeId === c.id;
              return (
                <div key={c.id} className={`skin-card ${active ? 'active' : ''}`}>
                  <div className="skin-card-head">
                    <CapeThumb url={c.textureUrl} />
                    <div className="skin-card-info">
                      <div className="skin-card-name" title={c.name}>{c.name}</div>
                      <div className="skin-card-meta">
                        64×32 Cape · {c.builtin ? 'Silk Preset' : 'Custom PNG'}
                      </div>
                    </div>
                  </div>
                  <div className="skin-card-actions">
                    <button
                      type="button"
                      className={`pill-btn tiny ${active ? 'accent-active' : ''}`}
                      onClick={() => {
                        setView('back');
                        applyUpdate(window.falconAndroid?.equipCape?.(c.id));
                      }}
                    >
                      {active ? (
                        <>
                          <Check size={12} /> Equipped
                        </>
                      ) : (
                        'Equip'
                      )}
                    </button>
                    {!c.builtin && (
                      <button
                        type="button"
                        className="pill-btn tiny danger-text"
                        onClick={() => applyUpdate(window.falconAndroid?.deleteCape?.(c.id))}
                        title="Delete cape"
                      >
                        <Trash size={12} />
                      </button>
                    )}
                  </div>
                </div>
              );
            })}
          </div>
        )}
      </section>
    </div>
  );
}
