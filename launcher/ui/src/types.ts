// The launcher's whole state, as the native side (launcher/src/app.cpp) sends it. The UI only draws this and sends messages back.

export type Phase = 'boot' | 'setup' | 'signin' | 'home';
export type AccountType = 'microsoft' | 'elyby' | 'offline';

export interface ErrorInfo {
  code: string;
  message: string;
}

export interface StepState {
  id: string;
  label: string;
  status: 'pending' | 'active' | 'done' | 'error' | 'skipped';
  detail: string;
}

export interface Account {
  id?: string;
  type?: AccountType;
  name: string;
  uuid: string;
  owns: boolean;
  hasProfile: boolean;
  /** True when using a local offline account rather than Microsoft/Ely.by sign-in. */
  offline?: boolean;
  /** The player's head as a data: address (a small PNG); empty when there is no skin to show. */
  avatar: string;
}

export interface AccountSummary {
  id: string;
  type: AccountType;
  name: string;
  uuid: string;
  avatar: string;
  active: boolean;
}

export interface BlockedMod {
  file: string;
  name: string;
  reason: string;
}

export interface InstalledMod {
  title: string;
  version: string;
  file: string;
  loader: string;
}

export interface ModHit {
  projectId: string;
  slug: string;
  title: string;
  description: string;
  author: string;
  icon: string;
  downloads: number;
  categories: string[];
  blocked?: boolean;
  blockedReason?: string;
}

export interface ModSearchResult {
  hits: ModHit[];
  offset: number;
  limit: number;
  total: number;
  query: string;
  superseded?: boolean;
}

export interface ShaderListing {
  projectId: string;
  slug: string;
  title: string;
  description: string;
  author: string;
  icon: string;
  downloads: number;
  categories: string[];
}

export interface ShaderSearchResult {
  hits: ShaderListing[];
  offset: number;
  limit: number;
  total: number;
  query: string;
  superseded?: boolean;
}

export interface ShaderPackInfo {
  id: string;
  name: string;
  description: string;
  author: string;
  version: string;
  icon: string;
  iris: boolean;
  native: boolean;
}

export interface AndroidSettings {
  renderer: 'opengl' | 'vulkan' | 'software';
  sensitivity: number;
  buttonOpacity: number;
  buttonScale: number;
  virtualMouseInMenus: boolean;
  hapticFeedback: boolean;
  showHotbarTouch: boolean;
  invertLookY: boolean;
}

export interface ControlLayoutSummary {
  fileName: string;
  name: string;
  sourceFormat: string;
  buttonCount: number;
  drawerCount: number;
  joystickCount: number;
  active: boolean;
}

export interface AdaptiveTheme {
  accent: string;
  accentRgb: string;
  accentSecondary: string;
  accentSecondaryRgb: string;
  surfaceTintRgb: string;
  glowRgb: string;
}

export interface SavedWallpaper {
  id: string;
  title: string;
  source: string;
  kind: 'video' | 'image';
  fileName: string;
  mediaUrl: string;
  thumbUrl?: string;
  pageUrl?: string;
  theme?: AdaptiveTheme;
}

export interface WallpapersState {
  activeId: string;
  active: SavedWallpaper | null;
  adaptiveThemeEnabled: boolean;
  theme: AdaptiveTheme;
  items: SavedWallpaper[];
}

export interface RemoteWallpaper {
  id: string;
  title: string;
  source: 'motionbgs' | 'moewalls';
  pageUrl: string;
  thumbUrl: string;
  previewVideoUrl?: string;
}

export interface SkinEntry {
  id: string;
  name: string;
  slim: boolean;
  builtin: boolean;
  fileName: string;
  textureUrl: string;
}

export interface CapeEntry {
  id: string;
  name: string;
  builtin: boolean;
  fileName: string;
  textureUrl: string;
}

export interface SkinsState {
  activeSkinId: string;
  activeSkinSlim: boolean;
  activeCapeId: string;
  skins: SkinEntry[];
  capes: CapeEntry[];
}

export interface MojoButtonPreview {
  id?: string;
  name?: string;
  xFrac?: number;
  yFrac?: number;
  width?: number;
  height?: number;
  bgColor?: number;
  cornerRadius?: number;
  opacity?: number;
  displayInGame?: boolean;
}

export interface MojoDrawerPreview {
  id?: string;
  properties?: MojoButtonPreview;
  orientation?: string;
  buttonProperties?: MojoButtonPreview[];
}

export interface MojoJoystickPreview {
  id?: string;
  name?: string;
  xFrac?: number;
  yFrac?: number;
  width?: number;
  height?: number;
}

export interface MojoLayoutPreview {
  name?: string;
  silkName?: string;
  silkSourceFormat?: string;
  mControlDataList?: MojoButtonPreview[];
  mDrawerDataList?: MojoDrawerPreview[];
  mJoystickDataList?: MojoJoystickPreview[];
}

export interface LauncherState {
  phase: Phase;
  app: {
    version: string;
    mock: boolean;
    gameVersion: string;
    clientBundled: boolean;
    gameDir: string;
    platform: 'windows' | 'linux' | 'macos' | 'android';
  };
  setup: { steps: StepState[]; error: ErrorInfo | null };
  auth: {
    configured: boolean;
    status: 'signedOut' | 'working' | 'waiting' | 'signedIn';
    message: string;
    error: ErrorInfo | null;
  };
  account: Account | null;
  accounts?: AccountSummary[];
  game: {
    status: 'unknown' | 'missing' | 'ready' | 'working' | 'running';
    phase: string;
    label: string;
    done: number;
    total: number;
    error: ErrorInfo | null;
    version: string;
    data: boolean;
  };
  settings: { keepOpen: boolean; autoUpdate: boolean };
  mods: {
    dir: string;
    gameVersion: string;
    installed: Record<string, InstalledMod>;
    busy: Record<string, string>;
    blocked: BlockedMod[];
  };
  shaders: {
    dir: string;
    gameVersion: string;
    installed: Record<string, ShaderPackInfo>;
    busy: Record<string, string>;
    enabled: string;
  };
}
