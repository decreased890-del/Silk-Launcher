import type { AndroidSettings, ControlLayoutSummary, LauncherState, MojoLayoutPreview } from './types';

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

type Listener = () => void;
const listeners = new Set<Listener>();
const controlListeners = new Set<Listener>();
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

function receive(raw: unknown): void {
  let message: { event?: string; state?: LauncherState; id?: number; ok?: boolean; result?: unknown; error?: { message?: string } };
  try {
    message = typeof raw === 'string' ? JSON.parse(raw) : (raw as typeof message);
  } catch {
    return;
  }
  if (message.event === 'state' && message.state) {
    setState(message.state);
  } else if (message.event === 'controlsChanged') {
    controlListeners.forEach((fn) => fn());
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
