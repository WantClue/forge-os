import { HttpClient, HttpHeaders } from '@angular/common/http';
import { Injectable } from '@angular/core';
import { defer, delay, map, Observable, of } from 'rxjs';
import { describePermission } from 'src/app/utils/plugin-permissions';
import { ICatalogPlugin, IPlugin, IPluginPackage } from 'src/models/IPlugin';

import { environment } from '../../environments/environment';

const TOKEN_KEY = 'PLUGIN_TOKEN';
const ROOT = '/api/plugins';
/** Built from https://github.com/WantClue/bitplug */
const CATALOG_URL = 'https://wantclue.github.io/bitplug/index.json';

/** Client for the plugin management API, see main/http_server/plugin_api.c. */
@Injectable({
  providedIn: 'root'
})
export class PluginService {

  // Stand-in for the device in development builds
  private mock: IPlugin[] = [
    {
      id: 'block-party', enabled: true, running: true, state: 'running', memory: 21504, error: '', log: ['Block found! Number 1 on this miner'],
      bytes: 320, name: 'Block Party', version: '1.0.0', author: 'WantClue',
      description: 'Blinks the status LED for an hour when this miner finds a block.', permissions: ['blocks', 'led']
    },
    {
      id: 'share-log', enabled: true, running: false, state: 'failed', memory: 0, error: "main.lua:4: attempt to index a nil value (local 's')", log: ['Starting'],
      bytes: 1240, name: 'Share log', version: '0.0.3', author: '', description: '', permissions: ['stats', 'storage']
    }
  ];

  constructor(private httpClient: HttpClient) { }

  /** Kept for this browser tab only. */
  public setToken(token: string): void {
    sessionStorage.setItem(TOKEN_KEY, token);
  }

  public clearToken(): void {
    sessionStorage.removeItem(TOKEN_KEY);
  }

  public hasToken(): boolean {
    return !!sessionStorage.getItem(TOKEN_KEY);
  }

  /**
   * Loaded by the browser, not by the miner. Leaves out plugins that need a
   * permission this version does not know: the miner would refuse them.
   */
  public getCatalog(): Observable<ICatalogPlugin[]> {
    return this.httpClient.get<{ version: number, plugins: ICatalogPlugin[] }>(CATALOG_URL).pipe(
      map(index => {
        if (index.version !== 1) throw new Error('Unknown plugin index version');
        return index.plugins.filter(plugin => plugin.permissions.every(id => describePermission(id)));
      })
    );
  }

  public list(): Observable<IPlugin[]> {
    if (!environment.production) return this.mocked(() => this.mock.map(p => ({ ...p })));
    return this.httpClient.get<IPlugin[]>(ROOT, { headers: this.headers() });
  }

  /**
   * The device checks the package and stores the plugin disabled. Only call
   * this after the user agreed to the plugin's permissions: the request says so.
   */
  public install(plugin: IPluginPackage): Observable<unknown> {
    const { id, name, version, author, description, permissions, source } = plugin;
    const manifest = { name, version, author, description, permissions };
    if (!environment.production) {
      return this.mocked(() => this.mock.push({
        id, enabled: false, running: false, state: 'stopped', memory: 0, error: '', log: [], bytes: new Blob([source]).size, ...manifest
      }));
    }
    return this.httpClient.put(`${ROOT}/${id}`, { manifest, approved: permissions, source }, { headers: this.headers() });
  }

  public setEnabled(id: string, enabled: boolean): Observable<unknown> {
    if (!environment.production) {
      return this.mocked(() => this.mock.filter(p => p.id === id).forEach(p =>
        Object.assign(p, { enabled, running: enabled, state: enabled ? 'running' : 'stopped', memory: enabled ? 20480 : 0, error: '', log: [] })));
    }
    return this.httpClient.post(`${ROOT}/${id}/${enabled ? 'enable' : 'disable'}`, null, { headers: this.headers() });
  }

  public remove(id: string): Observable<unknown> {
    if (!environment.production) return this.mocked(() => this.mock = this.mock.filter(p => p.id !== id));
    return this.httpClient.delete(`${ROOT}/${id}`, { headers: this.headers() });
  }

  private headers(): HttpHeaders {
    const token = sessionStorage.getItem(TOKEN_KEY);
    return token ? new HttpHeaders({ 'X-Forge-Token': token }) : new HttpHeaders();
  }

  private mocked<T>(action: () => T): Observable<T> {
    return defer(() => of(action())).pipe(delay(200));
  }
}
