import { HttpErrorResponse } from '@angular/common/http';
import { Component, OnDestroy, OnInit, ViewChild } from '@angular/core';
import { ToastrService } from 'ngx-toastr';
import { finalize, interval, Observable, Subscription } from 'rxjs';
import { PluginService } from 'src/app/services/plugin.service';
import { describePermission, IPluginPermission } from 'src/app/utils/plugin-permissions';
import { ICatalogPlugin, IPlugin, IPluginManifest, IPluginPackage } from 'src/models/IPlugin';
import { ModalComponent } from '../modal/modal.component';

// Limits of main/http_server/plugin_api.c, plugin_runtime.h and plugin_validate.h
const MAX_SLOTS = 8;
const MAX_ENABLED = 2;
const MAX_MEMORY_BYTES = 64 * 1024;
const MAX_SOURCE_BYTES = 8192;
const MAX_MANIFEST_BYTES = 4096;
const REFRESH_MS = 5000;

type PageState = 'loading' | 'ready' | 'locked' | 'error';

@Component({
    selector: 'app-plugins',
    templateUrl: './plugins.component.html',
    styleUrls: ['./plugins.component.scss'],
    standalone: false
})
export class PluginsComponent implements OnInit, OnDestroy {

  @ViewChild('installModal') installModal!: ModalComponent;
  @ViewChild('removeModal') removeModal!: ModalComponent;

  public readonly maxSlots = MAX_SLOTS;
  public readonly maxEnabled = MAX_ENABLED;
  public readonly maxMemoryBytes = MAX_MEMORY_BYTES;
  public readonly maxSourceBytes = MAX_SOURCE_BYTES;

  public readonly filters = [
    { id: 'all', label: 'All' },
    { id: 'no-network', label: 'No network' },
    { id: 'alerts', label: 'Alerts' },
    { id: 'dashboard', label: 'Dashboard' },
    { id: 'tuning', label: 'Tuning' }
  ];

  public readonly risks: Record<IPluginPermission['risk'], { label: string, class: string }> = {
    low: { label: 'Low', class: '' },
    network: { label: 'Network', class: 'is-warn' },
    high: { label: 'High', class: 'is-bad' }
  };

  public state: PageState = 'loading';
  public errorMessage = '';
  public token = '';
  public tokenRejected = false;

  public activeTab = 0;
  public plugins: IPlugin[] = [];
  public catalog: ICatalogPlugin[] = [];
  public catalogState: 'loading' | 'ready' | 'error' = 'loading';
  public selected: ICatalogPlugin | null = null;
  public filter = 'all';
  public search = '';

  /** Plugin shown in the install dialog */
  public pending: IPluginPackage | null = null;
  public pendingReviewed = false;
  public riskAccepted = false;
  public removing: IPlugin | null = null;
  public busy = false;

  public fileError = '';

  private refresh?: Subscription;

  constructor(
    private pluginService: PluginService,
    private toastr: ToastrService
  ) { }

  ngOnInit(): void {
    this.loadCatalog();
    this.load();
    this.refresh = interval(REFRESH_MS).subscribe(() => {
      if (this.state === 'ready' && !this.busy && document.visibilityState === 'visible') this.load(true);
    });
  }

  ngOnDestroy(): void {
    this.refresh?.unsubscribe();
  }

  /** `quiet` keeps showing the last known state if the miner does not answer. */
  public load(quiet = false): void {
    this.pluginService.list().subscribe({
      next: plugins => {
        this.plugins = plugins;
        this.state = 'ready';
        this.tokenRejected = false;
      },
      error: (error: HttpErrorResponse) => {
        if (error.status === 401) {
          this.lock();
        } else if (!quiet) {
          this.errorMessage = this.describe(error);
          this.state = 'error';
        }
      }
    });
  }

  public unlock(): void {
    this.pluginService.setToken(this.token.trim());
    this.token = '';
    this.state = 'loading';
    this.load();
  }

  // ---------- Marketplace ----------

  public loadCatalog(): void {
    this.catalogState = 'loading';
    this.pluginService.getCatalog().subscribe({
      next: catalog => {
        this.catalog = catalog;
        this.selected = catalog[0] ?? null;
        this.catalogState = 'ready';
      },
      error: () => this.catalogState = 'error'
    });
  }

  get shownCatalog(): ICatalogPlugin[] {
    const query = this.search.trim().toLowerCase();
    return this.catalog.filter(plugin => {
      if (query && !`${plugin.name} ${plugin.description}`.toLowerCase().includes(query)) return false;
      if (this.filter === 'all') return true;
      if (this.filter === 'no-network') return !plugin.permissions.some(p => p.startsWith('net:'));
      return plugin.categories.includes(this.filter);
    });
  }

  public installed(id: string): IPlugin | undefined {
    return this.plugins.find(plugin => plugin.id === id);
  }

  /** A permission this page does not know counts as high risk. */
  public permission(id: string): IPluginPermission {
    return describePermission(id) ?? { label: id, short: id, risk: 'high' };
  }

  public isHighRisk(plugin: IPluginManifest): boolean {
    return plugin.permissions.some(id => this.permission(id).risk === 'high');
  }

  public askInstall(plugin: IPluginPackage, reviewed: boolean): void {
    this.pending = plugin;
    this.pendingReviewed = reviewed;
    this.riskAccepted = false;
    this.installModal.isVisible = true;
  }

  public confirmInstall(plugin: IPluginPackage): void {
    this.run(this.pluginService.install(plugin), `${plugin.name} is installed and disabled.`,
      () => this.installModal.isVisible = false);
  }

  // ---------- Installed ----------

  get enabledCount(): number {
    return this.plugins.filter(plugin => plugin.enabled).length;
  }

  get usedMemory(): number {
    return this.plugins.reduce((sum, plugin) => sum + plugin.memory, 0);
  }

  public trackById(_: number, plugin: IPlugin): string {
    return plugin.id;
  }

  public stateText(plugin: IPlugin): string {
    switch (plugin.state) {
      case 'running': return 'Running';
      case 'finished': return 'Finished, it has nothing left to do';
      case 'failed': return `Stopped: ${plugin.error}`;
      case 'held': return 'Paused because the miner crashed or overheated';
      default: return plugin.enabled ? 'Enabled, not running' : 'Disabled';
    }
  }

  public setEnabled(plugin: IPlugin, enabled: boolean): void {
    this.run(this.pluginService.setEnabled(plugin.id, enabled),
      `${plugin.name} is ${enabled ? 'enabled' : 'disabled'}.`);
  }

  /** Enabled, but needs a push to run again. */
  public canRestart(plugin: IPlugin): boolean {
    return plugin.enabled && !plugin.running;
  }

  public askRemove(plugin: IPlugin): void {
    this.removing = plugin;
    this.removeModal.isVisible = true;
  }

  public confirmRemove(plugin: IPlugin): void {
    this.run(this.pluginService.remove(plugin.id), `${plugin.name} is uninstalled.`,
      () => this.removeModal.isVisible = false);
  }

  // ---------- Sideload ----------

  public async chooseFiles(event: Event): Promise<void> {
    const input = event.target as HTMLInputElement;
    const files = Array.from(input.files ?? []);
    input.value = ''; // so choosing the same files again fires a change event
    if (!files.length) return;

    this.fileError = '';
    try {
      this.askInstall(await this.readPackage(files), false);
    } catch (error) {
      this.fileError = (error as Error).message;
    }
  }

  /** Throws an error with a message for the user. The device checks everything again. */
  private async readPackage(files: File[]): Promise<IPluginPackage> {
    const manifestFile = files.find(file => /\.json$/i.test(file.name));
    const sourceFile = files.find(file => /\.lua$/i.test(file.name));
    if (files.length !== 2 || !manifestFile || !sourceFile) {
      throw new Error('Choose two files together: plugin.json and main.lua.');
    }
    if (manifestFile.size > MAX_MANIFEST_BYTES) throw new Error(`${manifestFile.name} is too large.`);
    if (!sourceFile.size) throw new Error(`${sourceFile.name} is empty.`);
    if (sourceFile.size > MAX_SOURCE_BYTES) {
      throw new Error(`${sourceFile.name} is ${sourceFile.size} bytes. The limit is ${MAX_SOURCE_BYTES} bytes.`);
    }

    let manifest: any;
    try {
      manifest = JSON.parse(await manifestFile.text());
    } catch {
      throw new Error(`${manifestFile.name} is not valid JSON.`);
    }
    const { id, name, version, author = '', description = '', permissions } = manifest ?? {};
    if (typeof id !== 'string' || !/^[a-zA-Z0-9_-]{1,24}$/.test(id)) {
      throw new Error('"id" in plugin.json must be 1 to 24 letters, digits, - or _.');
    }
    if (![name, version, author, description].every(value => typeof value === 'string') || !name || !version) {
      throw new Error('plugin.json needs a "name" and a "version".');
    }
    if (!Array.isArray(permissions) || !permissions.every(value => typeof value === 'string')) {
      throw new Error('plugin.json needs a "permissions" list. Use [] if the plugin needs none.');
    }
    const unknown = permissions.find(value => !describePermission(value));
    if (unknown !== undefined) throw new Error(`This ForgeOS version does not know the permission "${unknown}".`);
    if (this.installed(id)) throw new Error(`"${id}" is already installed. Uninstall it first to replace it.`);

    return { id, name, version, author, description, permissions, source: await sourceFile.text() };
  }

  private run(request: Observable<unknown>, message: string, done?: () => void): void {
    this.busy = true;
    request.pipe(finalize(() => this.busy = false)).subscribe({
      next: () => {
        done?.();
        this.toastr.success(message, 'Plugins');
        this.load();
      },
      error: (error: HttpErrorResponse) => {
        if (error.status === 401) {
          this.installModal.isVisible = false;
          this.removeModal.isVisible = false;
          this.lock();
        } else {
          this.toastr.error(this.describe(error), 'Plugins');
        }
      }
    });
  }

  private lock(): void {
    this.tokenRejected = this.pluginService.hasToken();
    this.pluginService.clearToken();
    this.state = 'locked';
  }

  private describe(error: HttpErrorResponse): string {
    const reason = error.error?.error;
    if (reason === 'plugin API not configured') {
      return 'This firmware was built without a plugin management token, so plugins are turned off.';
    }
    return reason ? `The miner answered: ${reason}.` : 'Could not reach the plugin API on this miner.';
  }
}
