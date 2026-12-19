// IANA zone -> POSIX TZ string. The firmware's libc only understands POSIX
// rules, so the UI picks by IANA name and sends the rule. DST dates follow
// the current rules of each zone.
export const TIMEZONES: { [iana: string]: string } = {
  'UTC': 'UTC0',

  // Europe
  'Europe/London': 'GMT0BST,M3.5.0/1,M10.5.0',
  'Europe/Dublin': 'IST-1GMT0,M10.5.0,M3.5.0/1',
  'Europe/Lisbon': 'WET0WEST,M3.5.0/1,M10.5.0',
  'Atlantic/Reykjavik': 'GMT0',
  'Europe/Amsterdam': 'CET-1CEST,M3.5.0,M10.5.0/3',
  'Europe/Berlin': 'CET-1CEST,M3.5.0,M10.5.0/3',
  'Europe/Brussels': 'CET-1CEST,M3.5.0,M10.5.0/3',
  'Europe/Copenhagen': 'CET-1CEST,M3.5.0,M10.5.0/3',
  'Europe/Madrid': 'CET-1CEST,M3.5.0,M10.5.0/3',
  'Europe/Oslo': 'CET-1CEST,M3.5.0,M10.5.0/3',
  'Europe/Paris': 'CET-1CEST,M3.5.0,M10.5.0/3',
  'Europe/Prague': 'CET-1CEST,M3.5.0,M10.5.0/3',
  'Europe/Rome': 'CET-1CEST,M3.5.0,M10.5.0/3',
  'Europe/Stockholm': 'CET-1CEST,M3.5.0,M10.5.0/3',
  'Europe/Vienna': 'CET-1CEST,M3.5.0,M10.5.0/3',
  'Europe/Warsaw': 'CET-1CEST,M3.5.0,M10.5.0/3',
  'Europe/Zurich': 'CET-1CEST,M3.5.0,M10.5.0/3',
  'Europe/Athens': 'EET-2EEST,M3.5.0/3,M10.5.0/4',
  'Europe/Bucharest': 'EET-2EEST,M3.5.0/3,M10.5.0/4',
  'Europe/Helsinki': 'EET-2EEST,M3.5.0/3,M10.5.0/4',
  'Europe/Kyiv': 'EET-2EEST,M3.5.0/3,M10.5.0/4',
  'Europe/Istanbul': '<+03>-3',
  'Europe/Moscow': 'MSK-3',

  // Africa & Middle East
  'Africa/Lagos': 'WAT-1',
  'Africa/Johannesburg': 'SAST-2',
  'Africa/Cairo': 'EET-2EEST,M4.5.5/0,M10.5.4/24',
  'Africa/Nairobi': 'EAT-3',
  'Asia/Jerusalem': 'IST-2IDT,M3.4.4/26,M10.5.0',
  'Asia/Riyadh': '<+03>-3',
  'Asia/Tehran': '<+0330>-3:30',
  'Asia/Dubai': '<+04>-4',

  // Asia
  'Asia/Karachi': 'PKT-5',
  'Asia/Kolkata': 'IST-5:30',
  'Asia/Kathmandu': '<+0545>-5:45',
  'Asia/Dhaka': '<+06>-6',
  'Asia/Bangkok': '<+07>-7',
  'Asia/Ho_Chi_Minh': '<+07>-7',
  'Asia/Jakarta': 'WIB-7',
  'Asia/Singapore': '<+08>-8',
  'Asia/Shanghai': 'CST-8',
  'Asia/Hong_Kong': 'HKT-8',
  'Asia/Taipei': 'CST-8',
  'Asia/Manila': 'PST-8',
  'Asia/Seoul': 'KST-9',
  'Asia/Tokyo': 'JST-9',

  // Oceania
  'Australia/Perth': 'AWST-8',
  'Australia/Darwin': 'ACST-9:30',
  'Australia/Adelaide': 'ACST-9:30ACDT,M10.1.0,M4.1.0/3',
  'Australia/Brisbane': 'AEST-10',
  'Australia/Sydney': 'AEST-10AEDT,M10.1.0,M4.1.0/3',
  'Australia/Melbourne': 'AEST-10AEDT,M10.1.0,M4.1.0/3',
  'Pacific/Auckland': 'NZST-12NZDT,M9.5.0,M4.1.0/3',
  'Pacific/Honolulu': 'HST10',

  // Americas
  'America/Anchorage': 'AKST9AKDT,M3.2.0,M11.1.0',
  'America/Los_Angeles': 'PST8PDT,M3.2.0,M11.1.0',
  'America/Vancouver': 'MST7',
  'America/Phoenix': 'MST7',
  'America/Denver': 'MST7MDT,M3.2.0,M11.1.0',
  'America/Chicago': 'CST6CDT,M3.2.0,M11.1.0',
  'America/Mexico_City': 'CST6',
  'America/New_York': 'EST5EDT,M3.2.0,M11.1.0',
  'America/Toronto': 'EST5EDT,M3.2.0,M11.1.0',
  'America/Bogota': '<-05>5',
  'America/Lima': '<-05>5',
  'America/Halifax': 'AST4ADT,M3.2.0,M11.1.0',
  'America/Santiago': '<-04>4<-03>,M9.1.6/24,M4.1.6/24',
  'America/St_Johns': 'NST3:30NDT,M3.2.0,M11.1.0',
  'America/Sao_Paulo': '<-03>3',
  'America/Argentina/Buenos_Aires': '<-03>3',
};

// Older names some browsers still report
const ALIASES: { [old: string]: string } = {
  'Etc/UTC': 'UTC',
  'Etc/GMT': 'UTC',
  'Europe/Kiev': 'Europe/Kyiv',
  'Asia/Calcutta': 'Asia/Kolkata',
  'Asia/Saigon': 'Asia/Ho_Chi_Minh',
  'America/Buenos_Aires': 'America/Argentina/Buenos_Aires',
};

export const CUSTOM_TIMEZONE = 'custom';

export function browserTimezone(): string {
  try {
    const zone = Intl.DateTimeFormat().resolvedOptions().timeZone;
    return ALIASES[zone] ?? zone;
  } catch {
    return 'UTC';
  }
}

// Fixed-offset rule for a zone not in the table. No DST.
export function fixedOffsetPosix(date = new Date()): string {
  const minutesEast = -date.getTimezoneOffset();
  if (minutesEast === 0) {
    return 'UTC0';
  }
  const sign = minutesEast > 0 ? '+' : '-';
  const abs = Math.abs(minutesEast);
  const h = Math.floor(abs / 60);
  const m = abs % 60;
  const name = `<${sign}${String(h).padStart(2, '0')}${m ? String(m).padStart(2, '0') : ''}>`;
  // POSIX offsets are west-positive, the opposite of ISO
  const posixSign = minutesEast > 0 ? '-' : '';
  return `${name}${posixSign}${h}${m ? ':' + String(m).padStart(2, '0') : ''}`;
}

function utcOffsetLabel(zone: string): string {
  try {
    const parts = new Intl.DateTimeFormat('en-US', { timeZone: zone, timeZoneName: 'longOffset' })
      .formatToParts(new Date());
    const offset = parts.find(p => p.type === 'timeZoneName')?.value ?? '';
    return offset === 'GMT' ? 'UTC' : offset.replace('GMT', 'UTC');
  } catch {
    return '';
  }
}

export function timezoneOptions(): { label: string, value: string }[] {
  const zones = Object.keys(TIMEZONES).map(zone => ({
    label: `${zone.replace(/_/g, ' ')} (${utcOffsetLabel(zone)})`,
    value: zone,
  }));
  zones.push({ label: 'Custom POSIX rule…', value: CUSTOM_TIMEZONE });
  return zones;
}

// Which dropdown entry a stored POSIX rule belongs to. Several zones share
// a rule, so prefer the browser's own zone when it matches.
export function zoneForPosix(posix: string): string {
  const own = browserTimezone();
  if (TIMEZONES[own] === posix) {
    return own;
  }
  return Object.keys(TIMEZONES).find(zone => TIMEZONES[zone] === posix) ?? CUSTOM_TIMEZONE;
}
