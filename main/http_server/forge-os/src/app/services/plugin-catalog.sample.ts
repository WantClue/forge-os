import { ICatalogPlugin } from 'src/models/IPlugin';

const SOURCE = '-- sample plugin\nreturn {}\n';

/** Development data only. Production builds have no plugin index yet. */
export const SAMPLE_CATALOG: ICatalogPlugin[] = [
  {
    id: 'price-tuner', name: 'Power Price Tuner', version: '0.4.2', author: 'WantClue', categories: ['tuning'], source: SOURCE,
    description: 'Lowers frequency when the hourly electricity price is high and restores it when power gets cheap again.',
    features: ['Hourly day-ahead prices', 'Three price thresholds you set', 'Optional pause above a maximum price'],
    permissions: ['tuning', 'mining', 'net:api.awattar.de']
  },
  {
    id: 'ntfy', name: 'ntfy Alerts', version: '1.2.0', author: 'WantClue', categories: ['alerts'], source: SOURCE,
    description: 'Push notification to your phone when hashrate drops or the ASIC runs hot.',
    features: ['Hashrate drop alert', 'Over-temperature alert', 'Daily summary'],
    permissions: ['stats', 'net:ntfy.sh']
  },
  {
    id: 'telegram', name: 'Telegram Notifier', version: '0.9.1', author: 'WantClue', categories: ['alerts'], source: SOURCE,
    description: 'Shares, found blocks and warnings sent straight to a Telegram chat.',
    features: ['Block found message', 'Warnings on rejected shares', 'Mute hours'],
    permissions: ['stats', 'blocks', 'net:api.telegram.org']
  },
  {
    id: 'share-card', name: 'Share Report Card', version: '1.0.0', author: 'WantClue', categories: ['dashboard'], source: SOURCE,
    description: 'Dashboard card with accepted and rejected shares per hour and the best difficulty of the day.',
    features: ['Hourly share chart data', 'Best difficulty today', 'No network access'],
    permissions: ['stats', 'card', 'storage']
  },
  {
    id: 'night', name: 'Night Quiet Mode', version: '1.1.0', author: 'WantClue', categories: ['tuning'], source: SOURCE,
    description: 'Lowers fan speed and frequency during the hours you choose so the miner stays quiet at night.',
    features: ['Schedule by time of day', 'Separate weekend schedule', 'Fan floor follows thermal limits'],
    permissions: ['stats', 'fan', 'tuning']
  },
  {
    id: 'block-party', name: 'Block Party', version: '1.0.3', author: 'WantClue', categories: ['alerts'], source: SOURCE,
    description: 'Blinks the status LED for an hour when this miner finds a block.',
    features: ['LED blink on block found', 'No network access'],
    permissions: ['blocks', 'led']
  }
];
