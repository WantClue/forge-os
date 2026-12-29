export interface IPluginPermission {
  /** Full sentence for the approval list */
  label: string;
  /** Short text for tags */
  short: string;
  risk: 'low' | 'network' | 'high';
}

// Keep in sync with plugin_caps in main/plugin_manifest.h
const PERMISSIONS: Record<string, IPluginPermission> = {
  stats:   { label: 'Read mining statistics', short: 'Stats', risk: 'low' },
  blocks:  { label: 'Get notified when a block is found', short: 'Block event', risk: 'low' },
  led:     { label: 'Control the status LED', short: 'LED', risk: 'low' },
  card:    { label: 'Show a card on the dashboard', short: 'Dashboard card', risk: 'low' },
  storage: { label: 'Remember data between restarts', short: 'Storage', risk: 'low' },
  fan:     { label: 'Change fan speed', short: 'Fan', risk: 'high' },
  tuning:  { label: 'Change frequency and voltage', short: 'Tuning', risk: 'high' },
  mining:  { label: 'Pause and resume mining', short: 'Mining control', risk: 'high' }
};

/** Null for a permission this version does not know. */
export function describePermission(id: string): IPluginPermission | null {
  if (id.startsWith('net:') && id.length > 4) {
    const host = id.slice(4);
    return { label: `Exchange data with ${host}`, short: host, risk: 'network' };
  }
  return Object.hasOwn(PERMISSIONS, id) ? PERMISSIONS[id] : null;
}
