<p align="center">
  <img src="assets/playhub-icon.png" alt="Play Hub logo" width="128" />
</p>

<h1 align="center">Play Hub</h1>

<p align="center">
  A polished PS5 game library, trophy tracker, capture gallery, and Wrapped poster studio — created by <strong>flamer</strong>.
</p>

<p align="center">
  <a href="https://github.com/flamer-xo/PlayHub-PS5/releases/latest"><strong>Download PlayHub.exfat</strong></a> ·
  <span>Version: <code>v0.1</code></span> ·
  <span>Title ID: <code>PLHB00001</code></span> ·
  <span>PS5 FW 13.60 (other firmware unverified but should work ) </span> ·
  <span>Storage: <code>/data/playhub/</code></span>
</p>

---
![Play Hub Screenshot 3](assets/757531103-102d793f-c832-48b9-bced-6cf6797a7625.jpg)
## Key Features

- **10 Gaming UI Layouts & Live Wireframes** — Switch instantly between Play Hub Classic, PS5 Horizon, Switch Minimal, Steam Deck Big Picture, XMB Split-View, Bento Esports HUD, Cinema Showcase, Trophy Hunter Pro, Collector's Wall (6×3), and Compact List Pro. Includes Card Shape (`Rounded` / `Sharp`), Library Tile Stats (`Always Show` / `Focus Only`), and Playtime Format (`Days & Months` vs `Exact`).
![Play Hub ](assets/757529632-25816cc7-d669-42f2-8c29-2eaaca005826.jpg)
- **10 Dark & Light Color Themes** — TV-calibrated palettes (PS5 Midnight, OLED Pitch Black, Crimson Fury, Platinum Gold, Cyber Neon, Nordic Ice, Emerald Tactical, Sakura Dusk, PS2 Cosmos, Play Hub Frost) synced live across TV and Web.
- **Native + Custom Game Slots** — Cleanly blends installed PS5/PS4 titles with custom entries (covers, backgrounds, custom galleries, playtime overrides, and linked `NPWR` trophy sets) without cluttering cards with `CUSTOM` tags.
![Play Hub](assets/757531224-e36e1941-ad10-43c0-b1a8-c000c31d7845.jpg)
- **PS5 `trophy2` & PS4 Trophy Sync** — Native read-only PS5 `trophy2` reader plus PS4 `TROPHY.TRP`, `trophy_local.db`, and Web PS4 Trophy Sync. Never modifies Sony system databases (`sl2_log.db`, `app.db`, `TRPTITLE.DAT`, `trophy_local.db`, `av_content.db`, or `/user/av_contents/`).
- **Cross-Profile & `_QkVidEdt` Captures** — Browse screenshots and clips across local profiles, including edited `_QkVidEdt` media, with a Home Platinum / Closest-to-100% strip and Smart Library Filters/Sort.
- **Wrapped Studio** — Generate shareable PNG summaries in any theme (Dark/Light), including the **9:16 All-Games Story (Single Page)** supporting 100+ games in either Cover Mosaic Grid or Compact Stats Sheet layout, honoring your active `Days & Months` / `Exact` playtime format.
- **Play Hub Web Companion** — Pair instantly over your local Wi-Fi using the QR code or 6-digit Access PIN to manage custom slots, PS4 trophy sync, Wrapped Studio, themes, layouts, and backups from your phone or PC.
- **Universal Format-Proof Portable Backup (`.phbak` v2)** — SHA-256 verified export/restore (max 64 MiB, `Merge` or `Full Replace` with rolling pre-overwrite safety snapshot) that captures both native PS5/PS4 games (playtime, compact covers, lazy-loaded trophy snapshots) and custom slots, settings, and Wrapped profile — excluding heavy raw `/user/av_contents/` videos and screenshots. Includes a **Client-Side Pre-Restore Backup Inspector** and seamlessly imports legacy `.tbak` v1 backups.
- **Side-by-Side Install & Auto-Migration** — Ships with Title ID `PLHB00001` so it installs cleanly alongside other homebrew. On startup, if `/data/playhub/` is empty while `/data/trofy/` exists, data is automatically copied read-only without modifying or deleting `/data/trofy/`.

---

## 3-Step PS5 Install Guide

1. Download **`PlayHub.exfat`** from the [latest GitHub Release](https://github.com/flamer-xo/PlayHub-PS5/releases/latest) (optionally verify its checksum with `SHA256SUMS`).
2. Copy `PlayHub.exfat` to `/data/homebrew/` on your PS5 (via FTP or USB).
3. Launch or refresh **ShadowMountPlus + kstuff Lite** and open **Play Hub** from your PS5 home screen.

---

## Screenshots

| TV Home & Layouts | Library & Filters | Wrapped Studio (9:16) | Web Companion & Backup |
| :---: | :---: | :---: | :---: |
| ![Play Hub Screenshot 3](assets/757531184-28214cce-3c86-467e-b945-13e96d779d53.jpg) | ![Play Hub Screenshot 3](assets/Screenshot_20261224-222154.png)  | ![Play Hub Screenshot 1](assets/Screenshot_20261224-225013.png) | ![Play Hub Screenshot 2](assets/Screenshot_20261224-225020.png) |

---

## Safety & Read-Only Guarantees

- Read-only against all Sony system databases and media directories (`sl2_log.db`, `app.db`, `TRPTITLE.DAT`, `trophy_local.db`, `av_content.db`, `/user/av_contents/`).
- All Play Hub persistent data lives exclusively under `/data/playhub/`.
- Native TV bundle stays within the 24 MiB QuickJS heap cap; Web assets stay strictly under 1 MiB.

---

## License & Acknowledgments

Licensed under the [GNU General Public License v3.0 or later](LICENSE). Created by **flamer** ([flamer-xo/PlayHub-PS5](https://github.com/flamer-xo/PlayHub-PS5)).

<sub>Originally forked from open-source Trofy.</sub>
