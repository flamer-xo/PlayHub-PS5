import {hiddenGameIds} from "./visibility.ts";
import type {LanguagePreference} from "./i18n.ts";
import {normalizeThemeId, normalizeThemeMode, type ThemeId, type ThemeMode} from "./themes.ts";
import {
  normalizeUiLayout,
  normalizePlaytimeFormat,
  normalizeCardShape,
  normalizeCoverStatsMode,
  normalizeGalleryGridLayout,
  normalizeLibraryLayout,
  type UiLayoutId,
  type PlaytimeFormat,
  type CardShape,
  type CoverStatsMode,
  type GalleryGridLayout,
  type LibraryLayoutId,
} from "./ui-config.ts";
export const photoStyles = ["ceramic", "cinematic", "editorial"] as const;
export type PhotoStyle = typeof photoStyles[number];
export interface Preferences {
  motion:boolean;sound:number;soundEnabled:boolean;soundVolume:number;haptic:number;light:boolean;theme:ThemeId;themeMode:ThemeMode;
  uiLayout:UiLayoutId;playtimeFormat:PlaytimeFormat;cardShape:CardShape;coverStatsMode:CoverStatsMode;galleryGridLayout:GalleryGridLayout;
  libraryLayout:LibraryLayoutId;
  vibration:boolean;
  holidayTheme:boolean;
  holidayNoticeSeen:boolean;
  includeAllProfiles:boolean;
  momentLimit:number;hiddenGames:string[];photoStyle:PhotoStyle;
  language:LanguagePreference;
  updateAutoCheck:boolean;
  dismissedUpdateVersion?:string;
  web?: { enabled:true; automatic:true; pin:string; ticket?:string; expires?:number };
}
// The product defaults remain in effect unless the user disables a controller effect.
export function normalizePreferences(value:unknown):Preferences {
  const p=value&&typeof value==="object"?value as Partial<Preferences>:{};
  const web=p.web;
  const validWeb=web?.automatic===true&&typeof web.pin==="string"&&/^[0-9]{6}$/.test(web.pin);
  const dismissed=typeof p.dismissedUpdateVersion==="string"&&/^\d+\.\d+\.\d+$/.test(p.dismissedUpdateVersion)&&p.dismissedUpdateVersion.length<=24
    ?p.dismissedUpdateVersion:undefined;
  const savedPhotoStyle:unknown=p.photoStyle;
  const vibration=p.vibration!==false;
  const soundEnabled=p.soundEnabled!==false;
  const rawVol=typeof p.soundVolume==="number"&&Number.isFinite(p.soundVolume)?Math.round(p.soundVolume):8;
  const soundVolume=Math.max(1,Math.min(10,rawVol));
  const theme=normalizeThemeId(p.theme);
  const themeMode=normalizeThemeMode(p.themeMode,theme);
  const uiLayout=normalizeUiLayout(p.uiLayout);
  const playtimeFormat=normalizePlaytimeFormat(p.playtimeFormat);
  const cardShape=normalizeCardShape(p.cardShape);
  const coverStatsMode=normalizeCoverStatsMode(p.coverStatsMode);
  const galleryGridLayout=normalizeGalleryGridLayout(p.galleryGridLayout);
  const libraryLayout=normalizeLibraryLayout(p.libraryLayout);
  return {theme,themeMode,uiLayout,playtimeFormat,cardShape,coverStatsMode,galleryGridLayout,libraryLayout,motion:p.motion!==false,momentLimit:3,haptic:vibration?0:-1,light:p.light!==false,vibration,soundEnabled,soundVolume,sound:soundEnabled?3:-1,
    holidayTheme:p.holidayTheme!==false,holidayNoticeSeen:p.holidayNoticeSeen===true,
    includeAllProfiles:p.includeAllProfiles!==false,
    language:p.language==="pt-BR"||p.language==="en"||p.language==="es"||p.language==="fr"||p.language==="de"||p.language==="it"||p.language==="ru"||p.language==="ko"||p.language==="zh-CN"||p.language==="ja"?p.language:"auto",
    updateAutoCheck:p.updateAutoCheck===true,
    ...(dismissed?{dismissedUpdateVersion:dismissed}:{}),
    hiddenGames:hiddenGameIds(p.hiddenGames),photoStyle:savedPhotoStyle==="cinematic"?"cinematic":savedPhotoStyle==="editorial"||savedPhotoStyle==="diagonal"?"editorial":"ceramic",
    ...(validWeb ? {web:{enabled:true,automatic:true,pin:web.pin,
      ...(typeof web.ticket==="string"&&/^[0-9a-f]{32}$/.test(web.ticket)&&Number.isSafeInteger(web.expires)
        ? {ticket:web.ticket,expires:web.expires} : {})}} : {})};
}
