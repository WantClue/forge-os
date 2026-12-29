/** What a plugin says about itself, see main/plugin_manifest.h. */
export interface IPluginManifest {
  name: string;
  version: string;
  author: string;
  description: string;
  /** Capability IDs such as `stats` or `net:ntfy.sh` */
  permissions: string[];
}

/** One entry of GET /api/plugins. `permissions` are the ones approved at install. */
export interface IPlugin extends IPluginManifest {
  id: string;
  /** Stored setting, see `state` for what the plugin is doing */
  enabled: boolean;
  /** The miner checked the signature of the official repository. False if sideloaded. */
  verified: boolean;
  running: boolean;
  /**
   * `finished`: ran, but registered nothing to do later.
   * `held`: not started because the miner crashed or overheated.
   */
  state: 'stopped' | 'running' | 'finished' | 'failed' | 'held';
  /** Lua memory in use, in bytes */
  memory: number;
  /** Why the plugin failed */
  error: string;
  /** Latest log lines, oldest first */
  log: string[];
  /** Size of the stored Lua source */
  bytes: number;
}

/** Everything needed to install a plugin. */
export interface IPluginPackage extends IPluginManifest {
  id: string;
  /** Lua source */
  source: string;
  /** Only official plugins have one. The miner refuses the plugin if it is wrong. */
  signature?: string;
}

/** A plugin offered in the marketplace. */
export interface ICatalogPlugin extends IPluginPackage {
  categories: string[];
  features: string[];
  signature: string;
}
