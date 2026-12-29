import { HttpClient, HttpHeaders } from '@angular/common/http';
import { Injectable } from '@angular/core';
import { defer, delay, Observable, of } from 'rxjs';
import { ICatalogPlugin, IPlugin, IPluginPackage } from 'src/models/IPlugin';

import { environment } from '../../environments/environment';
import { SAMPLE_CATALOG } from './plugin-catalog.sample';

const TOKEN_KEY = 'PLUGIN_TOKEN';
const ROOT = '/api/plugins';

/** Client for the plugin management API, see main/http_server/plugin_api.c. */
@Injectable({
  providedIn: 'root'
})
export class PluginService {

  // Stand-in for the device in development builds
  private mock: IPlugin[] = [
    {
      id: 'ntfy', enabled: true, running: false, bytes: 3174, name: 'ntfy Alerts', version: '1.2.0', author: 'WantClue',
      description: 'Push notification to your phone when hashrate drops or the ASIC runs hot.', permissions: ['stats', 'net:ntfy.sh']
    },
    {
      id: 'my-fan-curve', enabled: false, running: false, bytes: 1240, name: 'My fan curve', version: '0.0.3', author: '',
      description: '', permissions: ['stats', 'fan']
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

  /** Empty in production until there is a real plugin index to read. */
  public getCatalog(): Observable<ICatalogPlugin[]> {
    return of(environment.production ? [] : SAMPLE_CATALOG);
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
      return this.mocked(() => this.mock.push({ id, enabled: false, running: false, bytes: new Blob([source]).size, ...manifest }));
    }
    return this.httpClient.put(`${ROOT}/${id}`, { manifest, approved: permissions, source }, { headers: this.headers() });
  }

  public setEnabled(id: string, enabled: boolean): Observable<unknown> {
    if (!environment.production) {
      return this.mocked(() => this.mock.filter(p => p.id === id).forEach(p => p.enabled = enabled));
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
