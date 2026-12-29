import silkLogoUrl from '../assets/silk-logo.png';

export function SilkLogo({ size = 'md' }: { size?: 'sm' | 'md' | 'lg' }) {
  const px = size === 'lg' ? 50 : size === 'sm' ? 20 : 26;
  return (
    <img
      src={silkLogoUrl}
      width={px}
      height={px}
      alt="Silk Launcher"
      className={`silk-logo-img silk-logo-${size}`}
      draggable={false}
    />
  );
}

export function SilkWordmark({ size = 'md' }: { size?: 'sm' | 'md' | 'lg' }) {
  const height = size === 'lg' ? 38 : size === 'sm' ? 13 : 18;
  return (
    <span className={`silk-brand-lockup silk-brand-${size}`}>
      <SilkLogo size={size} />
      <svg
        className={`silk-wordmark-svg silk-wordmark-${size}`}
        viewBox="0 0 176 36"
        height={height}
        fill="none"
        aria-label="SILK"
      >
        {/* S */}
        <path
          d="M36 7H12C7.6 7 4 10 4 13.8C4 17.6 7.6 19.6 12 19.6H28C32.4 19.6 36 21.8 36 25.4C36 29.2 32.4 31 28 31H4"
          stroke="currentColor"
          strokeWidth="3.4"
          strokeLinecap="round"
          strokeLinejoin="round"
        />
        {/* I */}
        <path d="M58 7V31" stroke="currentColor" strokeWidth="3.4" strokeLinecap="round" />
        {/* L */}
        <path d="M80 7V26.5C80 29 82 31 84.5 31H112" stroke="currentColor" strokeWidth="3.4" strokeLinecap="round" strokeLinejoin="round" />
        {/* K */}
        <path d="M132 7V31M168 7L136 19L168 31" stroke="currentColor" strokeWidth="3.4" strokeLinecap="round" strokeLinejoin="round" />
      </svg>
    </span>
  );
}
