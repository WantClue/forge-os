/** One entry of GET /api/plugins. */
export interface IPlugin {
  id: string;
  /** Stored setting. The firmware does not run plugins yet, see `running`. */
  enabled: boolean;
  running: boolean;
  /** Size of the stored Lua source */
  bytes: number;
}

export type PluginRisk = 'low' | 'network' | 'high';

export interface IPluginPermission {
  label: string;
  short: string;
  risk: PluginRisk;
}

/** A plugin offered in the marketplace. */
export interface ICatalogPlugin {
  id: string;
  name: string;
  version: string;
  author: string;
  description: string;
  categories: string[];
  features: string[];
  permissions: IPluginPermission[];
  /** Lua source that gets uploaded to the miner */
  source: string;
}
