// The page's language. The sources hold the English texts; tr() looks them up
// in the dictionary of the language the page was built for (VITE_UI_LANG,
// web/.env.production; without one, or for a missing text, English).
// Plain TypeScript: the node tests load it.
import { PL } from './pl.ts';

const env = (import.meta as { env?: Record<string, string | undefined> }).env;
export const LANG: 'en' | 'pl' = env?.VITE_UI_LANG === 'pl' ? 'pl' : 'en';
// for dates and times; undefined = the browser's
export const LOCALE: string | undefined = LANG === 'pl' ? 'pl-PL' : undefined;

export function translate(lang: 'en' | 'pl', s: string, args: (string | number)[]): string {
  // 'Scan|noun': the same English word with two translations
  const text = (lang === 'pl' && Object.prototype.hasOwnProperty.call(PL, s) && PL[s]) || s.replace(/\|[a-z]+$/, '');
  return text.replace(/\{(\d)\}/g, (_, i) => String(args[+i] ?? ''));
}

// {0}, {1}... in the text are the arguments
export function tr(s: string, ...args: (string | number)[]): string {
  return translate(LANG, s, args);
}

const NOUNS: Record<string, [string, string, string]> = {
  page: ['strona', 'strony', 'stron'],
  file: ['plik', 'pliki', 'plików'],
};

export function countIn(lang: 'en' | 'pl', n: number, noun: 'page' | 'file'): string {
  if (lang === 'en') return `${n} ${noun}${n === 1 ? '' : 's'}`;
  const [one, few, many] = NOUNS[noun];
  const d = n % 10;
  const teen = n % 100 >= 12 && n % 100 <= 14;
  return `${n} ${n === 1 ? one : d >= 2 && d <= 4 && !teen ? few : many}`;
}

// "1 page", "3 pages"
export function count(n: number, noun: 'page' | 'file'): string {
  return countIn(LANG, n, noun);
}

// a text from the server (printer status, IPP errors): some end in a number
export function server(s: string): string {
  const m = s.match(/^(Printer (?:fault|code)) (\d+)$/);
  return m ? tr(`${m[1]} {0}`, m[2]) : tr(s);
}
