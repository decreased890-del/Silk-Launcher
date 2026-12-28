import { useEffect, useRef, useState } from 'react';
import { call } from '../bridge';
import { Box, Check, ChevronDown, Cross, Gamepad, Gear, HomeIcon, Minus, Plus, SignOut, Terminal, Trash, WindowIcon } from '../icons';
import { falconLogo } from '../logo';
import type { Account, AccountSummary, AccountType } from '../types';
import { Avatar } from './Avatar';

export type Page = 'home' | 'mods' | 'controls' | 'logs' | 'settings';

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

export function TopNav({ page, onPage, account, accounts, running, platform, minimal }: TopNavProps) {
  const [menuOpen, setMenuOpen] = useState(false);
  const popRef = useRef<HTMLDivElement>(null);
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

  const navItems: { id: Page; label: string; icon: JSX.Element }[] = [
    { id: 'home', label: 'HOME', icon: <HomeIcon size={14} /> },
    { id: 'mods', label: 'MODS', icon: <Box size={14} /> },
    { id: 'controls', label: 'CONTROLS', icon: <Gamepad size={14} /> },
    { id: 'logs', label: 'LOGS', icon: <Terminal size={14} /> },
    { id: 'settings', label: 'SETTINGS', icon: <Gear size={14} /> },
  ];

  return (
    <header className="silk-topbar">
      <div className="silk-brand" onClick={() => !minimal && onPage('home')} role="button" tabIndex={0}>
        <img className="silk-logo" src={falconLogo} alt="" width={24} height={24} draggable={false} />
        <span className="silk-wordmark">SILK</span>
        {running && <span className="live-dot" title="Game running" />}
      </div>

      {!minimal && (
        <nav className="silk-nav" aria-label="Main navigation">
          {navItems.map((item) => (
            <button
              key={item.id}
              type="button"
              className={`silk-nav-item ${page === item.id ? 'active' : ''}`}
              aria-current={page === item.id ? 'page' : undefined}
              onClick={() => onPage(item.id)}
            >
              {item.icon}
              <span>{item.label}</span>
            </button>
          ))}
        </nav>
      )}

      <div className="silk-topbar-right">
        {!minimal && account && (
          <div className="account-switcher" ref={popRef}>
            <button
              type="button"
              className={`account-pill ${menuOpen ? 'open' : ''}`}
              onClick={() => setMenuOpen((o) => !o)}
              aria-expanded={menuOpen}
            >
              <Avatar name={account.name} avatar={account.avatar} size={26} />
              <div className="account-pill-meta">
                <span className="account-pill-name">{account.name}</span>
                <span className={accountBadgeClass(account.type, account.offline)}>{accountTypeLabel(account.type, account.offline)}</span>
              </div>
              <ChevronDown size={14} className="account-pill-caret" />
            </button>

            {menuOpen && (
              <div className="account-popover" role="menu">
                <div className="popover-head">
                  <span>ACCOUNTS ({accounts.length || 1})</span>
                </div>
                <ul className="popover-list">
                  {(accounts.length > 0
                    ? accounts
                    : [{ id: account.id ?? 'active', type: (account.type ?? (account.offline ? 'offline' : 'microsoft')) as AccountType, name: account.name, uuid: account.uuid, avatar: account.avatar, active: true }]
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
                        <Avatar name={acc.name} avatar={acc.avatar} size={28} />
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
                    <SignOut size={14} /> Sign out active
                  </button>
                </div>
              </div>
            )}
          </div>
        )}

        {!isAndroid && platform && (
          <div className="win-controls">
            <button type="button" className="win-btn" aria-label="Minimize" onClick={() => void call('minimize')}>
              <Minus size={13} />
            </button>
            <button type="button" className="win-btn" aria-label="Maximize" onClick={() => void call('maximize')}>
              <WindowIcon size={12} />
            </button>
            <button type="button" className="win-btn close" aria-label="Close" onClick={() => void call('quit')}>
              <Cross size={13} />
            </button>
          </div>
        )}
      </div>
    </header>
  );
}
