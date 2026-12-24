export function PlayHubMark({ size = 38 }: { size?: number }) {
  return (
    <svg
      className="playhub-mark"
      width={size}
      height={size}
      viewBox="0 0 64 64"
      aria-hidden="true"
      style={{ width: size, height: size, borderRadius: Math.round(size * 0.24), flex: "none", display: "block" }}
    >
      <defs>
        <radialGradient id="phBg" cx="50%" cy="42%" r="68%">
          <stop offset="0%" stopColor="#0A4FE0" />
          <stop offset="100%" stopColor="#002472" />
        </radialGradient>
        <radialGradient id="phOrb" cx="38%" cy="32%" r="66%">
          <stop offset="0%" stopColor="#B8F3FF" />
          <stop offset="35%" stopColor="#26A6FF" />
          <stop offset="100%" stopColor="#0948C8" />
        </radialGradient>
        <linearGradient id="phMetal" x1="0%" y1="0%" x2="100%" y2="100%">
          <stop offset="0%" stopColor="#F8FAFC" />
          <stop offset="50%" stopColor="#CBD5E1" />
          <stop offset="100%" stopColor="#64748B" />
        </linearGradient>
      </defs>
      <rect width="64" height="64" rx="14" fill="url(#phBg)" />
      <circle cx="32" cy="22" r="13.5" fill="url(#phOrb)" />
      <circle cx="32" cy="22" r="13.5" fill="none" stroke="#9BE7FF" strokeOpacity="0.55" strokeWidth="1" />
      <rect x="24" y="16" width="5.8" height="5.8" fill="none" stroke="#FFFFFF" strokeWidth="1.6" strokeLinejoin="round" />
      <polygon points="37,15.5 40.5,21.8 33.5,21.8" fill="none" stroke="#FFFFFF" strokeWidth="1.6" strokeLinejoin="round" />
      <path d="M24.2 25L29.6 30.4M29.6 25L24.2 30.4" fill="none" stroke="#FFFFFF" strokeWidth="1.6" strokeLinecap="round" />
      <circle cx="37" cy="27.7" r="2.8" fill="none" stroke="#FFFFFF" strokeWidth="1.6" />
      <path d="M13 18C12 31 19 37 26.5 44.5V52H22C19.5 45 14 39 11 26Z" fill="url(#phMetal)" />
      <path d="M51 18C52 31 45 37 37.5 44.5V52H42C44.5 45 50 39 53 26Z" fill="url(#phMetal)" />
      <path d="M16.5 26C17 34 22.5 39 28.5 46V52H25.2C22.2 45.5 17.5 40 14.5 29Z" fill="#F1F5F9" />
      <path d="M47.5 26C47 34 41.5 39 35.5 46V52H38.8C41.8 45.5 46.5 40 49.5 29Z" fill="#CBD5E1" />
      <path d="M28.8 37C31 38.8 33 38.8 35.2 37L34 52H30Z" fill="#9BE7FF" opacity="0.88" />
      <path d="M21 52H43L45.5 57.2H18.5Z" fill="url(#phMetal)" />
      <rect x="18" y="56.2" width="28" height="2.4" rx="1.2" fill="#475569" />
    </svg>
  );
}
