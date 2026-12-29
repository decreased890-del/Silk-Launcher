import { useCallback, useEffect, useState } from 'react';
import {
  getActiveControlLayoutPreview,
  getAndroidSettings,
  listControlLayouts,
  saveAndroidSettings,
  subscribeControlsChanged,
} from '../bridge';
import { Check, Download, Gamepad, Refresh, Sliders, Trash, Upload } from '../icons';
import type { AndroidSettings, ControlLayoutSummary, LauncherState, MojoLayoutPreview } from '../types';

function argbToCss(color?: number): string | undefined {
  if (typeof color !== 'number') return undefined;
  const u = color >>> 0;
  const a = ((u >>> 24) & 0xff) / 255;
  const r = (u >>> 16) & 0xff;
  const g = (u >>> 8) & 0xff;
  const b = u & 0xff;
  return `rgba(${r}, ${g}, ${b}, ${Math.max(0.28, a).toFixed(2)})`;
}

export function ControlsPage({ state }: { state: LauncherState }) {
  const isAndroid = state.app.platform === 'android';
  const [layouts, setLayouts] = useState<ControlLayoutSummary[]>(() => listControlLayouts());
  const [preview, setPreview] = useState<MojoLayoutPreview>(() => getActiveControlLayoutPreview());
  const [androidCfg, setAndroidCfg] = useState<AndroidSettings>(() => getAndroidSettings());
  const [pasteOpen, setPasteOpen] = useState(false);
  const [pasteName, setPasteName] = useState('');
  const [pasteText, setPasteText] = useState('');
  const [statusMsg, setStatusMsg] = useState<string>('');

  const reload = useCallback(() => {
    setLayouts(listControlLayouts());
    setPreview(getActiveControlLayoutPreview());
  }, []);

  useEffect(() => {
    reload();
    return subscribeControlsChanged(reload);
  }, [reload]);

  const updateCfg = <K extends keyof AndroidSettings>(key: K, value: AndroidSettings[K]) => {
    const next = { ...androidCfg, [key]: value };
    setAndroidCfg(next);
    saveAndroidSettings(next);
  };

  const handleSelect = (fileName: string) => {
    window.falconAndroid?.selectControlLayout?.(fileName);
    reload();
  };

  const handleDelete = (fileName: string) => {
    window.falconAndroid?.deleteControlLayout?.(fileName);
    reload();
  };

  const handlePasteImport = () => {
    if (!pasteText.trim()) return;
    const rawRes = window.falconAndroid?.importControlsJson?.(pasteText, pasteName.trim() || 'Imported');
    if (rawRes) {
      try {
        const res = JSON.parse(rawRes) as { ok: boolean; detectedFormat?: string; name?: string; error?: string };
        if (res.ok) {
          setStatusMsg(`Imported ${res.detectedFormat}: ${res.name}`);
          setPasteOpen(false);
          setPasteText('');
          setPasteName('');
          reload();
        } else {
          setStatusMsg(res.error || 'Import failed');
        }
      } catch {
        setStatusMsg('Could not parse import response');
      }
    } else {
      setStatusMsg('Android controls bridge is available on Android devices.');
    }
  };

  const activeLayout = layouts.find((l) => l.active) ?? layouts[0];

  return (
    <div className="silk-page controls-page">
      <div className="controls-grid">
        {/* Left: Live 16:9 MJLauncher Preview Stage */}
        <section className="glass-card controls-stage-card">
          <div className="card-head-row">
            <div>
              <span className="eyebrow">LIVE TOUCH PREVIEW</span>
              <h2>{activeLayout?.name ?? preview.silkName ?? 'Default (MJLauncher)'}</h2>
            </div>
            <span className="format-pill">{activeLayout?.sourceFormat ?? 'MJLauncher v8'}</span>
          </div>

          <div
            className="controls-preview-frame"
            onClick={() => window.falconAndroid?.openControlsEditor()}
            title="Tap to open Visual Layout Studio"
          >
            <div className="preview-horizon" />
            <div className="preview-crosshair">+</div>

            {/* Joysticks */}
            {(preview.mJoystickDataList ?? []).map((joy, i) => {
              const x = ((joy.xFrac ?? 0.145) * 100).toFixed(1);
              const y = ((joy.yFrac ?? 0.72) * 100).toFixed(1);
              const szPct = Math.min(26, Math.max(12, ((joy.width ?? 150) / 860) * 100));
              return (
                <div
                  key={joy.id ?? `j_${i}`}
                  className="pv-joystick"
                  style={{
                    left: `${x}%`,
                    top: `${y}%`,
                    width: `${szPct}%`,
                    opacity: androidCfg.buttonOpacity,
                  }}
                >
                  <div className="pv-joystick-puck" />
                </div>
              );
            })}

            {/* Buttons */}
            {(preview.mControlDataList ?? [])
              .filter((b) => b.displayInGame !== false)
              .map((btn, i) => {
                const x = ((btn.xFrac ?? 0.5) * 100).toFixed(1);
                const y = ((btn.yFrac ?? 0.5) * 100).toFixed(1);
                const wPct = Math.min(18, Math.max(5.5, ((btn.width ?? 56) / 860) * 100 * androidCfg.buttonScale));
                const hPct = Math.min(26, Math.max(7.2, ((btn.height ?? 56) / 420) * 100 * androidCfg.buttonScale));
                const isCircle = (btn.cornerRadius ?? 12) >= Math.min(btn.width ?? 56, btn.height ?? 56) * 0.45;
                return (
                  <div
                    key={btn.id ?? `b_${i}`}
                    className={`pv-btn ${isCircle ? 'circle' : ''}`}
                    style={{
                      left: `${x}%`,
                      top: `${y}%`,
                      width: `${wPct}%`,
                      height: `${hPct}%`,
                      background: argbToCss(btn.bgColor),
                      opacity: Math.min(1, androidCfg.buttonOpacity * (btn.opacity ?? 1)),
                    }}
                  >
                    <span>{btn.name || 'KEY'}</span>
                  </div>
                );
              })}

            {/* Drawers */}
            {(preview.mDrawerDataList ?? []).map((drw, i) => {
              const p = drw.properties;
              if (!p) return null;
              return (
                <div
                  key={drw.id ?? `d_${i}`}
                  className="pv-btn drawer"
                  style={{
                    left: `${((p.xFrac ?? 0.92) * 100).toFixed(1)}%`,
                    top: `${((p.yFrac ?? 0.22) * 100).toFixed(1)}%`,
                    opacity: androidCfg.buttonOpacity,
                  }}
                >
                  <span>{p.name || 'TOOLS'} ▸</span>
                </div>
              );
            })}

            {/* Bottom Hotbar strip */}
            {androidCfg.showHotbarTouch && (
              <div className="pv-hotbar" aria-hidden="true">
                {Array.from({ length: 9 }).map((_, idx) => (
                  <span key={idx} className={idx === 0 ? 'slot active' : 'slot'} />
                ))}
              </div>
            )}
          </div>

          <div className="controls-stage-actions">
            <button
              type="button"
              className="btn brand"
              disabled={!isAndroid}
              onClick={() => window.falconAndroid?.openControlsEditor()}
            >
              <Gamepad size={16} /> Open Layout Studio
            </button>
            <button
              type="button"
              className="btn"
              disabled={!isAndroid}
              onClick={() => window.falconAndroid?.openImportControlsPicker?.()}
            >
              <Upload size={15} /> Import JSON File
            </button>
            <button type="button" className="btn ghost" onClick={() => setPasteOpen((o) => !o)}>
              Paste JSON
            </button>
            <button
              type="button"
              className="btn ghost"
              disabled={!isAndroid}
              onClick={() => window.falconAndroid?.exportActiveControlLayout?.()}
            >
              <Download size={15} /> Export v8
            </button>
          </div>

          {statusMsg && <div className="inline-toast">{statusMsg}</div>}

          {pasteOpen && (
            <div className="paste-import-box">
              <div className="paste-row">
                <input
                  className="silk-input"
                  placeholder="Layout name (optional)"
                  value={pasteName}
                  onChange={(e) => setPasteName(e.target.value)}
                />
                <button type="button" className="btn small brand" onClick={handlePasteImport}>
                  Import Now
                </button>
              </div>
              <textarea
                className="silk-textarea"
                rows={4}
                placeholder="Paste any Horizon/Goy, MJLauncher, MojoLauncher, PojavLauncher, Zalith (v1/ZL2), Fold Craft Launcher (FCL), or HMCL-PE JSON here…"
                value={pasteText}
                onChange={(e) => setPasteText(e.target.value)}
              />
            </div>
          )}
        </section>

        {/* Right: Layout Library + Quick Sliders */}
        <div className="controls-side-stack">
          <section className="glass-card">
            <div className="card-head-row">
              <div>
                <span className="eyebrow">MULTI-LAUNCHER LIBRARY</span>
                <h3>Saved Layouts</h3>
              </div>
              <button
                type="button"
                className="btn tiny ghost"
                disabled={!isAndroid}
                onClick={() => {
                  window.falconAndroid?.resetControlsLayout();
                  reload();
                }}
                title="Reset active layout to default"
              >
                <Refresh size={13} /> Reset
              </button>
            </div>
            <p className="muted tiny-note">
              100% compatible with Horizon / Goy, MJLauncher, MojoLauncher, PojavLauncher, Amethyst, Zalith (v1 &amp; ZL2), Fold Craft Launcher (FCL), and HMCL-PE JSON files.
            </p>
            <ul className="layout-list">
              {layouts.map((item) => (
                <li key={item.fileName} className={`layout-row ${item.active ? 'active' : ''}`}>
                  <button type="button" className="layout-pick" onClick={() => handleSelect(item.fileName)}>
                    <span className="layout-radio">{item.active && <Check size={12} />}</span>
                    <div className="layout-meta">
                      <span className="layout-name">{item.name}</span>
                      <span className="layout-sub">
                        {item.buttonCount}B · {item.drawerCount}D · {item.joystickCount}J · {item.sourceFormat}
                      </span>
                    </div>
                  </button>
                  <div className="layout-row-btns">
                    <button
                      type="button"
                      className="btn tiny"
                      disabled={!isAndroid}
                      onClick={() =>
                        window.falconAndroid?.openControlsEditorFor
                          ? window.falconAndroid.openControlsEditorFor(item.fileName)
                          : window.falconAndroid?.openControlsEditor()
                      }
                    >
                      Edit
                    </button>
                    {item.fileName !== 'default.json' && (
                      <button
                        type="button"
                        className="btn tiny ghost danger-text"
                        disabled={!isAndroid}
                        onClick={() => handleDelete(item.fileName)}
                        aria-label={`Delete ${item.name}`}
                      >
                        <Trash size={12} />
                      </button>
                    )}
                  </div>
                </li>
              ))}
            </ul>
          </section>

          <section className="glass-card">
            <div className="card-head-row">
              <h3>
                <Sliders size={15} /> Touch Tuning
              </h3>
            </div>
            <div className="slider-group">
              <div className="slider-row">
                <div className="slider-head">
                  <span>Camera Sensitivity</span>
                  <strong>{Math.round(androidCfg.sensitivity * 100)}%</strong>
                </div>
                <input
                  className="silk-range"
                  type="range"
                  min={0.25}
                  max={3.0}
                  step={0.05}
                  value={androidCfg.sensitivity}
                  onChange={(e) => updateCfg('sensitivity', parseFloat(e.target.value))}
                />
              </div>
              <div className="slider-row">
                <div className="slider-head">
                  <span>Control Opacity</span>
                  <strong>{Math.round(androidCfg.buttonOpacity * 100)}%</strong>
                </div>
                <input
                  className="silk-range"
                  type="range"
                  min={0.2}
                  max={1.0}
                  step={0.05}
                  value={androidCfg.buttonOpacity}
                  onChange={(e) => updateCfg('buttonOpacity', parseFloat(e.target.value))}
                />
              </div>
              <div className="slider-row">
                <div className="slider-head">
                  <span>Button Scale</span>
                  <strong>{Math.round(androidCfg.buttonScale * 100)}%</strong>
                </div>
                <input
                  className="silk-range"
                  type="range"
                  min={0.6}
                  max={1.6}
                  step={0.05}
                  value={androidCfg.buttonScale}
                  onChange={(e) => updateCfg('buttonScale', parseFloat(e.target.value))}
                />
              </div>
            </div>
          </section>
        </div>
      </div>
    </div>
  );
}
