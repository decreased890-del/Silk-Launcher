import { useEffect, useLayoutEffect, useRef, useState } from 'react';
import { call } from '../bridge';
import { Check, ChevronDown, Cross, Minus, Plus, SignOut, Trash, WindowIcon } from '../icons';
import type { Account, AccountSummary, AccountType } from '../types';
import { Avatar } from './Avatar';
import { SilkWordmark } from './SilkBrand';

export type Page = 'home' | 'mods' | 'skins' | 'wallpapers' | 'controls' | 'logs' | 'settings';

export function accountTypeLabel(type?: AccountType, offline?: boolean): string {
  if (type === 'elyby') return 'Ely.by';
  if (type === 'offline' || offline) return 'Offline';
  return 'Microsoft';
}

export function accountBadgeClass(type?: AccountType, offline?: boolean): string {
  if (type === 'elyby') return 'badge elyby';
  if (type === 'offline' || offline) return 'badge offline';
  return 'badge ms';
}

interface TopNavProps {
  page: Page;
  onPage: (page: Page) => void;
  account: Account | null;
  accounts: AccountSummary[];
  running: boolean;
  platform?: 'windows' | 'linux' | 'macos' | 'android';
  minimal?: boolean;
}

const NAV_ITEMS: { id: Page; label: string }[] = [
  { id: 'home', label: 'HOME' },
  { id: 'mods', label: 'MODS' },
  { id: 'skins', label: 'SKINS' },
  { id: 'wallpapers', label: 'WALLPAPERS' },
  { id: 'controls', label: 'CONTROLS' },
  { id: 'logs', label: 'LOGS' },
  { id: 'settings', label: 'SETTINGS' },
];

export function TopNav({ page, onPage, account, accounts, running, platform, minimal }: TopNavProps) {
  const [menuOpen, setMenuOpen] = useState(false);
  const popRef = useRef<HTMLDivElement>(null);
  const navRef = useRef<HTMLElement>(null);
  const btnRefs = useRef<Record<string, HTMLButtonElement | null>>({});
  const [indicator, setIndicator] = useState({ x: 0, w: 0, ready: false });
  const isAndroid = platform === 'android';

  useEffect(() => {
    if (!menuOpen) return;
    const onDocClick = (e: MouseEvent) => {
      if (popRef.current && !popRef.current.contains(e.target as Node)) {
        setMenuOpen(false);
      }
    };
    window.addEventListener('mousedown', onDocClick);
    return () => window.removeEventListener('mousedown', onDocClick);
  }, [menuOpen]);

  const measureIndicator = () => {
    const nav = navRef.current;
    const activeBtn = btnRefs.current[page];
    if (!nav || !activeBtn) return;
    const navRect = nav.getBoundingClientRect();
    const btnRect = activeBtn.getBoundingClientRect();
    setIndicator({ x: btnRect.left - navRect.left, w: btnRect.width, ready: true });
  };

  useLayoutEffect(() => {
    if (minimal) return;
    measureIndicator();
    window.addEventListener('resize', measureIndicator);
    return () => window.removeEventListener('resize', measureIndicator);
  }, [page, minimal]);

  return (
    <header className="silk-header-stack">
      <div className="silk-topbar">
        <button
          type="button"
          className="silk-brand-btn"
          onClick={() => !minimal && onPage('home')}
          aria-label="Silk Home"
        >
          <SilkWordmark size="md" />
          {running && <span className="live-dot" title="Game running" />}
        </button>

        {!minimal && (
          <nav className="silk-glass-pill-nav" ref={navRef} aria-label="Main navigation">
            <span
              className={`nav-sliding-pill ${indicator.ready ? 'ready' : ''}`}
              style={{
                width: `${indicator.w}px`,
                transform: `translate3d(${indicator.x}px, 0, 0)`,
              }}
              aria-hidden="true"
            />
            {NAV_ITEMS.map((item) => (
              <button
                key={item.id}
                ref={(el) => {
                  btnRefs.current[item.id] = el;
                }}
                type="button"
                className={`silk-nav-item ${page === item.id ? 'active' : ''}`}
                aria-current={page === item.id ? 'page' : undefined}
                onClick={() => onPage(item.id)}
              >
                {item.label}
              </button>
            ))}
          </nav>
        )}

        {!isAndroid && (
          <div className="silk-topbar-right">
            <div className="win-controls">
              <button type="button" className="win-btn" aria-label="Minimize" onClick={() => void call('windowAction', { action: 'minimize' })}>
                <Minus size={14} />
              </button>
              <button type="button" className="win-btn" aria-label="Maximize" onClick={() => void call('windowAction', { action: 'maximize' })}>
                <WindowIcon size={13} />
              </button>
              <button type="button" className="win-btn close" aria-label="Close" onClick={() => void call('windowAction', { action: 'close' })}>
                <Cross size={14} />
              </button>
            </div>
          </div>
        )}
      </div>

      {!minimal && account && (
        <div className="silk-account-subbar">
          <div className="account-switcher" ref={popRef}>
            <button
              type="button"
              className={`account-pill ${menuOpen ? 'open' : ''}`}
              onClick={() => setMenuOpen((o) => !o)}
              aria-expanded={menuOpen}
            >
              <Avatar name={account.name} avatar={account.avatar} size={24} />
              <span className="account-pill-name">{account.name}</span>
              <span className={accountBadgeClass(account.type, account.offline)}>
                {accountTypeLabel(account.type, account.offline)}
              </span>
              <ChevronDown size={13} className="account-pill-caret" />
            </button>

            {menuOpen && (
              <div className="account-popover" role="menu">
                <div className="popover-head">
                  <span>ACCOUNTS ({accounts.length || 1})</span>
                  <span className={accountBadgeClass(account.type, account.offline)}>
                    {accountTypeLabel(account.type, account.offline)}
                  </span>
                </div>
                <ul className="popover-list">
                  {(accounts.length > 0
                    ? accounts
                    : [
                        {
                          id: account.id ?? 'active',
                          type: (account.type ?? (account.offline ? 'offline' : 'microsoft')) as AccountType,
                          name: account.name,
                          uuid: account.uuid,
                          avatar: account.avatar,
                          active: true,
                        },
                      ]
                  ).map((acc) => (
                    <li key={acc.id} className={`popover-item ${acc.active ? 'active' : ''}`}>
                      <button
                        type="button"
                        className="popover-select"
                        onClick={() => {
                          setMenuOpen(false);
                          if (!acc.active) void call('switchAccount', { id: acc.id });
                        }}
                      >
                        <Avatar name={acc.name} avatar={acc.avatar} size={26} />
                        <div className="popover-who">
                          <span className="popover-name">{acc.name}</span>
                          <span className={accountBadgeClass(acc.type)}>{accountTypeLabel(acc.type)}</span>
                        </div>
                        {acc.active && <Check size={14} className="popover-check" />}
                      </button>
                      {accounts.length > 1 && (
                        <button
                          type="button"
                          className="popover-del"
                          title={`Remove ${acc.name}`}
                          onClick={(e) => {
                            e.stopPropagation();
                            void call('removeAccount', { id: acc.id });
                          }}
                        >
                          <Trash size={13} />
                        </button>
                      )}
                    </li>
                  ))}
                </ul>
                <div className="popover-foot">
                  <button
                    type="button"
                    className="btn small brand full"
                    onClick={() => {
                      setMenuOpen(false);
                      void call('openAddAccount');
                    }}
                  >
                    <Plus size={14} /> Add Account
                  </button>
                  <button
                    type="button"
                    className="btn small ghost danger-text full"
                    onClick={() => {
                      setMenuOpen(false);
                      void call('signOut');
                    }}
                  >
                    <SignOut size={14} /> Sign out
                  </button>
                </div>
              </div>
            )}
          </div>
        </div>
      )}
    </header>
  );
}
