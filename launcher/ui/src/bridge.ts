import type {
  AndroidSettings,
  ControlLayoutSummary,
  LauncherState,
  MojoLayoutPreview,
  RemoteWallpaper,
  SkinsState,
  WallpapersState,
} from './types';

interface WebViewHost {
  postMessage(message: string): void;
  addEventListener(type: 'message', listener: (event: MessageEvent) => void): void;
}

export interface FalconAndroidBridge {
  getSettings(): string;
  saveSettings(json: string): void;
  openControlsEditor(): void;
  openControlsEditorFor?(fileName: string): void;
  resetControlsLayout(): void;
  listControlLayouts?(): string;
  getActiveControlLayoutJson?(): string;
  selectControlLayout?(fileName: string): boolean;
  deleteControlLayout?(fileName: string): boolean;
  openImportControlsPicker?(): void;
  importControlsJson?(rawJson: string, name: string): string;
  exportActiveControlLayout?(): void;
  // Wallpapers
  getWallpapersState?(): string;
  fetchWallpaperCatalog?(source: string, page: number): void;
  downloadWallpaper?(payloadJson: string): void;
  selectWallpaper?(id: string): string;
  deleteWallpaper?(id: string): string;
  setAdaptiveTheme?(enabled: boolean): string;
  importWallpaperFromStorage?(): void;
  // Skins & Capes
  getSkinsState?(): string;
  equipSkin?(id: string): string;
  setSkinSlim?(slim: boolean): string;
  deleteSkin?(id: string): string;
  importSkinPng?(): void;
  equipCape?(id: string): string;
  deleteCape?(id: string): string;
  importCapePng?(): void;
}

declare global {
  interface Window {
    chrome?: { webview?: WebViewHost };
    falconAndroid?: FalconAndroidBridge;
  }
}

export function getAndroidSettings(): AndroidSettings {
  const defaults: AndroidSettings = {
    renderer: 'opengl',
    sensitivity: 1.0,
    buttonOpacity: 0.72,
    buttonScale: 1.0,
    virtualMouseInMenus: false,
    hapticFeedback: true,
    showHotbarTouch: true,
    invertLookY: false,
  };
  try {
    const raw = window.falconAndroid?.getSettings();
    if (!raw) return defaults;
    return { ...defaults, ...(JSON.parse(raw) as Partial<AndroidSettings>) };
  } catch {
    return defaults;
  }
}

export function saveAndroidSettings(settings: AndroidSettings): void {
  try {
    window.falconAndroid?.saveSettings(JSON.stringify(settings));
  } catch {
    // ignore outside Android
  }
}

const FALLBACK_LAYOUTS: ControlLayoutSummary[] = [
  { fileName: 'default.json', name: 'Default (MJLauncher)', sourceFormat: 'MJLauncher / MojoLauncher v8', buttonCount: 18, drawerCount: 1, joystickCount: 0, active: true },
  { fileName: 'pvp_claw.json', name: 'PvP Claw (4-Finger)', sourceFormat: 'MJLauncher / MojoLauncher v8', buttonCount: 10, drawerCount: 0, joystickCount: 1, active: false },
  { fileName: 'joystick_compact.json', name: 'Joystick Compact', sourceFormat: 'MJLauncher / MojoLauncher v8', buttonCount: 14, drawerCount: 1, joystickCount: 1, active: false },
];

const FALLBACK_PREVIEW: MojoLayoutPreview = {
  silkName: 'Default (MJLauncher)',
  silkSourceFormat: 'MJLauncher / MojoLauncher v8',
  mControlDataList: [
    { id: 'esc', name: 'ESC', xFrac: 0.06, yFrac: 0.09, width: 50, height: 28, cornerRadius: 14 },
    { id: 'chat', name: 'CHAT', xFrac: 0.14, yFrac: 0.09, width: 54, height: 28, cornerRadius: 14 },
    { id: 'f3', name: 'F3', xFrac: 0.22, yFrac: 0.09, width: 44, height: 28, cornerRadius: 14 },
    { id: 'kb', name: 'KB', xFrac: 0.84, yFrac: 0.09, width: 44, height: 28, cornerRadius: 14 },
    { id: 'menu', name: 'MENU', xFrac: 0.93, yFrac: 0.09, width: 56, height: 28, cornerRadius: 14 },
    { id: 'w', name: '▲', xFrac: 0.145, yFrac: 0.56, width: 52, height: 52, cornerRadius: 12 },
    { id: 's', name: '▼', xFrac: 0.145, yFrac: 0.83, width: 52, height: 52, cornerRadius: 12 },
    { id: 'a', name: '◀', xFrac: 0.075, yFrac: 0.695, width: 52, height: 52, cornerRadius: 12 },
    { id: 'd', name: '▶', xFrac: 0.215, yFrac: 0.695, width: 52, height: 52, cornerRadius: 12 },
    { id: 'sneak', name: 'SNEAK', xFrac: 0.145, yFrac: 0.695, width: 46, height: 46, cornerRadius: 10 },
    { id: 'pri', name: 'PRI', xFrac: 0.805, yFrac: 0.55, width: 62, height: 62, cornerRadius: 31 },
    { id: 'sec', name: 'SEC', xFrac: 0.915, yFrac: 0.47, width: 62, height: 62, cornerRadius: 31 },
    { id: 'jump', name: 'JUMP', xFrac: 0.905, yFrac: 0.74, width: 70, height: 70, cornerRadius: 35 },
    { id: 'inv', name: 'INV', xFrac: 0.79, yFrac: 0.80, width: 56, height: 40, cornerRadius: 12 },
  ],
  mDrawerDataList: [
    { id: 'drw_quick', properties: { name: 'TOOLS', xFrac: 0.93, yFrac: 0.23, width: 56, height: 32, cornerRadius: 12 }, orientation: 'LEFT', buttonProperties: [] },
  ],
  mJoystickDataList: [],
};

export function listControlLayouts(): ControlLayoutSummary[] {
  try {
    const raw = window.falconAndroid?.listControlLayouts?.();
    if (!raw) return FALLBACK_LAYOUTS;
    const parsed = JSON.parse(raw) as ControlLayoutSummary[];
    return Array.isArray(parsed) && parsed.length > 0 ? parsed : FALLBACK_LAYOUTS;
  } catch {
    return FALLBACK_LAYOUTS;
  }
}

export function getActiveControlLayoutPreview(): MojoLayoutPreview {
  try {
    const raw = window.falconAndroid?.getActiveControlLayoutJson?.();
    if (!raw) return FALLBACK_PREVIEW;
    return JSON.parse(raw) as MojoLayoutPreview;
  } catch {
    return FALLBACK_PREVIEW;
  }
}

export const DEFAULT_WALLPAPERS_STATE: WallpapersState = {
  activeId: 'default',
  active: null,
  adaptiveThemeEnabled: true,
  theme: {
    accent: '#7DD3FC',
    accentRgb: '125, 211, 252',
    accentSecondary: '#C4B5FD',
    accentSecondaryRgb: '196, 181, 253',
    surfaceTintRgb: '12, 18, 28',
    glowRgb: '125, 211, 252',
  },
  items: [],
};

export const DEFAULT_SKINS_STATE: SkinsState = {
  activeSkinId: '',
  activeSkinSlim: false,
  activeCapeId: '',
  skins: [],
  capes: [],
};

export function getWallpapersState(): WallpapersState {
  try {
    const raw = window.falconAndroid?.getWallpapersState?.();
    if (!raw) return DEFAULT_WALLPAPERS_STATE;
    return { ...DEFAULT_WALLPAPERS_STATE, ...(JSON.parse(raw) as Partial<WallpapersState>) };
  } catch {
    return DEFAULT_WALLPAPERS_STATE;
  }
}

export function getSkinsState(): SkinsState {
  try {
    const raw = window.falconAndroid?.getSkinsState?.();
    if (!raw) return DEFAULT_SKINS_STATE;
    return { ...DEFAULT_SKINS_STATE, ...(JSON.parse(raw) as Partial<SkinsState>) };
  } catch {
    return DEFAULT_SKINS_STATE;
  }
}

type Listener = () => void;
type DataListener<T> = (data: T) => void;
const listeners = new Set<Listener>();
const controlListeners = new Set<Listener>();
const wallpaperListeners = new Set<DataListener<WallpapersState>>();
const wallpaperCatalogListeners = new Set<DataListener<{ source: string; page: number; items: RemoteWallpaper[] }>>();
const wallpaperProgressListeners = new Set<DataListener<{ id: string; percent: number }>>();
const wallpaperErrorListeners = new Set<DataListener<{ error: string }>>();
const skinsListeners = new Set<DataListener<SkinsState>>();
let current: LauncherState | null = null;
const pending = new Map<number, { resolve: (value: unknown) => void; reject: (error: Error) => void }>();
let nextId = 1;
let send: (message: string) => void = () => undefined;

export function setState(state: LauncherState): void {
  current = state;
  listeners.forEach((listener) => listener());
}

export function subscribeControlsChanged(listener: Listener): () => void {
  controlListeners.add(listener);
  return () => controlListeners.delete(listener);
}

export function subscribeWallpapersChanged(listener: DataListener<WallpapersState>): () => void {
  wallpaperListeners.add(listener);
  return () => wallpaperListeners.delete(listener);
}

export function subscribeWallpaperCatalog(listener: DataListener<{ source: string; page: number; items: RemoteWallpaper[] }>): () => void {
  wallpaperCatalogListeners.add(listener);
  return () => wallpaperCatalogListeners.delete(listener);
}

export function subscribeWallpaperProgress(listener: DataListener<{ id: string; percent: number }>): () => void {
  wallpaperProgressListeners.add(listener);
  return () => wallpaperProgressListeners.delete(listener);
}

export function subscribeWallpaperError(listener: DataListener<{ error: string }>): () => void {
  wallpaperErrorListeners.add(listener);
  return () => wallpaperErrorListeners.delete(listener);
}

export function subscribeSkinsChanged(listener: DataListener<SkinsState>): () => void {
  skinsListeners.add(listener);
  return () => skinsListeners.delete(listener);
}

function receive(raw: unknown): void {
  let message: { event?: string; state?: LauncherState; data?: unknown; id?: number; ok?: boolean; result?: unknown; error?: { message?: string } };
  try {
    message = typeof raw === 'string' ? JSON.parse(raw) : (raw as typeof message);
  } catch {
    return;
  }
  if (message.event === 'state' && message.state) {
    setState(message.state);
  } else if (message.event === 'controlsChanged') {
    controlListeners.forEach((fn) => fn());
  } else if (message.event === 'wallpapersChanged' && message.data) {
    wallpaperListeners.forEach((fn) => fn(message.data as WallpapersState));
  } else if (message.event === 'wallpaperCatalog' && message.data) {
    wallpaperCatalogListeners.forEach((fn) => fn(message.data as { source: string; page: number; items: RemoteWallpaper[] }));
  } else if (message.event === 'wallpaperProgress' && message.data) {
    wallpaperProgressListeners.forEach((fn) => fn(message.data as { id: string; percent: number }));
  } else if (message.event === 'wallpaperError' && message.data) {
    wallpaperErrorListeners.forEach((fn) => fn(message.data as { error: string }));
  } else if (message.event === 'skinsChanged' && message.data) {
    skinsListeners.forEach((fn) => fn(message.data as SkinsState));
  } else if (typeof message.id === 'number') {
    const waiting = pending.get(message.id);
    if (!waiting) return;
    pending.delete(message.id);
    if (message.ok) waiting.resolve(message.result);
    else waiting.reject(new Error(message.error?.message ?? 'The launcher could not do that.'));
  }
}

export function call<T = unknown>(method: string, params: Record<string, unknown> = {}): Promise<T> {
  return new Promise<T>((resolve, reject) => {
    const id = nextId++;
    pending.set(id, { resolve: resolve as (value: unknown) => void, reject });
    send(JSON.stringify({ id, method, params }));
  });
}

export const store = {
  subscribe(listener: Listener): () => void {
    listeners.add(listener);
    return () => listeners.delete(listener);
  },
  getSnapshot(): LauncherState | null {
    return current;
  },
};

export async function connect(): Promise<void> {
  const host = window.chrome?.webview;
  if (host) {
    send = (message) => host.postMessage(message);
    host.addEventListener('message', (event) => receive(event.data));
  } else {
    if (!import.meta.env.DEV) return;
    const { createDevHost } = await import('./devHost');
    const dev = createDevHost(receive);
    send = dev.send;
  }
  void call('uiReady');
}
