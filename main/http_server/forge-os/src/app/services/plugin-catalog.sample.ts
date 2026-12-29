import { ICatalogPlugin, IPluginPermission } from 'src/models/IPlugin';

const STATS: IPluginPermission = { label: 'Read mining statistics', short: 'Stats', risk: 'low' };
const BLOCK: IPluginPermission = { label: 'Get notified when a block is found', short: 'Block event', risk: 'low' };
const TUNING: IPluginPermission = { label: 'Change frequency and voltage', short: 'Tuning', risk: 'high' };
const send = (host: string, short: string): IPluginPermission => ({ label: `Send data to ${host}`, short: `Send: ${short}`, risk: 'network' });

const SOURCE = '-- sample plugin\nreturn {}\n';

/** Development data only. Production builds have no plugin index yet. */
export const SAMPLE_CATALOG: ICatalogPlugin[] = [
  {
    id: 'price-tuner', name: 'Power Price Tuner', version: '0.4.2', author: 'WantClue', categories: ['tuning'], source: SOURCE,
    description: 'Lowers frequency when the hourly electricity price is high and restores it when power gets cheap again.',
    features: ['Hourly day-ahead prices', 'Three price thresholds you set', 'Optional pause above a maximum price'],
    permissions: [
      { label: 'Fetch data from api.awattar.de', short: 'Fetch: awattar', risk: 'network' },
      TUNING,
      { label: 'Pause and resume mining', short: 'Mining control', risk: 'high' }
    ]
  },
  {
    id: 'ntfy', name: 'ntfy Alerts', version: '1.2.0', author: 'WantClue', categories: ['alerts'], source: SOURCE,
    description: 'Push notification to your phone when hashrate drops or the ASIC runs hot.',
    features: ['Hashrate drop alert', 'Over-temperature alert', 'Daily summary'],
    permissions: [STATS, send('ntfy.sh', 'ntfy.sh')]
  },
  {
    id: 'telegram', name: 'Telegram Notifier', version: '0.9.1', author: 'WantClue', categories: ['alerts'], source: SOURCE,
    description: 'Shares, found blocks and warnings sent straight to a Telegram chat.',
    features: ['Block found message', 'Warnings on rejected shares', 'Mute hours'],
    permissions: [STATS, BLOCK, send('api.telegram.org', 'telegram')]
  },
  {
    id: 'share-card', name: 'Share Report Card', version: '1.0.0', author: 'WantClue', categories: ['dashboard'], source: SOURCE,
    description: 'Dashboard card with accepted and rejected shares per hour and the best difficulty of the day.',
    features: ['Hourly share chart data', 'Best difficulty today', 'No network access'],
    permissions: [
      STATS,
      { label: 'Show a card on the dashboard', short: 'Dashboard card', risk: 'low' },
      { label: 'Remember data between restarts', short: 'Storage', risk: 'low' }
    ]
  },
  {
    id: 'night', name: 'Night Quiet Mode', version: '1.1.0', author: 'WantClue', categories: ['tuning'], source: SOURCE,
    description: 'Lowers fan speed and frequency during the hours you choose so the miner stays quiet at night.',
    features: ['Schedule by time of day', 'Separate weekend schedule', 'Fan floor follows thermal limits'],
    permissions: [STATS, { label: 'Change fan speed', short: 'Fan', risk: 'high' }, TUNING]
  },
  {
    id: 'block-party', name: 'Block Party', version: '1.0.3', author: 'WantClue', categories: ['alerts'], source: SOURCE,
    description: 'Blinks the status LED for an hour when this miner finds a block.',
    features: ['LED blink on block found', 'No network access'],
    permissions: [BLOCK, { label: 'Control the status LED', short: 'LED', risk: 'low' }]
  }
];
