import { HttpErrorResponse } from '@angular/common/http';
import { Component, OnInit, ViewChild } from '@angular/core';
import { ToastrService } from 'ngx-toastr';
import { finalize, Observable } from 'rxjs';
import { PluginService } from 'src/app/services/plugin.service';
import { ICatalogPlugin, IPlugin, PluginRisk } from 'src/models/IPlugin';
import { ModalComponent } from '../modal/modal.component';

// Limits of main/http_server/plugin_api.c
const MAX_SLOTS = 8;
const MAX_SOURCE_BYTES = 8192;
const MAX_ID_LENGTH = 24;

type PageState = 'loading' | 'ready' | 'locked' | 'error';

@Component({
    selector: 'app-plugins',
    templateUrl: './plugins.component.html',
    styleUrls: ['./plugins.component.scss'],
    standalone: false
})
export class PluginsComponent implements OnInit {

  @ViewChild('installModal') installModal!: ModalComponent;
  @ViewChild('removeModal') removeModal!: ModalComponent;

  public readonly maxSlots = MAX_SLOTS;
  public readonly maxSourceBytes = MAX_SOURCE_BYTES;
  public readonly maxIdLength = MAX_ID_LENGTH;

  public readonly filters = [
    { id: 'all', label: 'All' },
    { id: 'no-network', label: 'No network' },
    { id: 'alerts', label: 'Alerts' },
    { id: 'dashboard', label: 'Dashboard' },
    { id: 'tuning', label: 'Tuning' }
  ];

  public readonly risks: Record<PluginRisk, { label: string, class: string }> = {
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
  public selected: ICatalogPlugin | null = null;
  public filter = 'all';
  public search = '';

  public riskAccepted = false;
  public removeId = '';
  public busy = false;

  public file: File | null = null;
  public fileId = '';
  public fileError = '';

  constructor(
    private pluginService: PluginService,
    private toastr: ToastrService
  ) { }

  ngOnInit(): void {
    this.pluginService.getCatalog().subscribe(catalog => {
      this.catalog = catalog;
      this.selected = catalog[0] ?? null;
      this.activeTab = catalog.length ? 0 : 1;
    });
    this.load();
  }

  public load(): void {
    this.pluginService.list().subscribe({
      next: plugins => {
        this.plugins = plugins;
        this.state = 'ready';
        this.tokenRejected = false;
      },
      error: (error: HttpErrorResponse) => {
        if (error.status === 401) {
          this.lock();
        } else {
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

  get shownCatalog(): ICatalogPlugin[] {
    const query = this.search.trim().toLowerCase();
    return this.catalog.filter(plugin => {
      if (query && !`${plugin.name} ${plugin.description}`.toLowerCase().includes(query)) return false;
      if (this.filter === 'all') return true;
      if (this.filter === 'no-network') return !plugin.permissions.some(p => p.risk === 'network');
      return plugin.categories.includes(this.filter);
    });
  }

  public installed(id: string): IPlugin | undefined {
    return this.plugins.find(plugin => plugin.id === id);
  }

  public displayName(id: string): string {
    return this.catalog.find(plugin => plugin.id === id)?.name ?? id;
  }

  public isHighRisk(plugin: ICatalogPlugin): boolean {
    return plugin.permissions.some(p => p.risk === 'high');
  }

  public askInstall(): void {
    this.riskAccepted = false;
    this.installModal.isVisible = true;
  }

  public confirmInstall(plugin: ICatalogPlugin): void {
    this.run(this.pluginService.install(plugin.id, new Blob([plugin.source])), `${plugin.name} is installed and disabled.`,
      () => this.installModal.isVisible = false);
  }

  // ---------- Installed ----------

  get enabledCount(): number {
    return this.plugins.filter(plugin => plugin.enabled).length;
  }

  get storedBytes(): number {
    return this.plugins.reduce((sum, plugin) => sum + plugin.bytes, 0);
  }

  public stateText(plugin: IPlugin): string {
    if (plugin.running) return 'Running';
    return plugin.enabled ? 'Enabled, not running' : 'Disabled';
  }

  public setEnabled(plugin: IPlugin, enabled: boolean): void {
    this.run(this.pluginService.setEnabled(plugin.id, enabled),
      `${this.displayName(plugin.id)} is ${enabled ? 'enabled' : 'disabled'}.`);
  }

  public askRemove(id: string): void {
    this.removeId = id;
    this.removeModal.isVisible = true;
  }

  public confirmRemove(): void {
    this.run(this.pluginService.remove(this.removeId), `${this.displayName(this.removeId)} is uninstalled.`,
      () => this.removeModal.isVisible = false);
  }

  // ---------- Sideload ----------

  public chooseFile(event: Event): void {
    const input = event.target as HTMLInputElement;
    const file = input.files?.[0];
    input.value = ''; // so choosing the same file again fires a change event
    if (!file) return;

    this.file = null;
    this.fileError = '';
    if (!file.size) {
      this.fileError = `${file.name} is empty.`;
    } else if (file.size > MAX_SOURCE_BYTES) {
      this.fileError = `${file.name} is ${file.size} bytes. The limit is ${MAX_SOURCE_BYTES} bytes.`;
    } else {
      this.file = file;
      this.fileId = file.name.replace(/\.lua$/i, '').replace(/[^a-zA-Z0-9_-]+/g, '-').slice(0, MAX_ID_LENGTH);
    }
  }

  get fileIdError(): string {
    if (!/^[a-zA-Z0-9_-]{1,24}$/.test(this.fileId)) return 'Use 1 to 24 letters, digits, - or _.';
    if (this.installed(this.fileId)) return 'A plugin with this ID is installed. Uninstall it first to replace it.';
    return '';
  }

  public sideload(): void {
    if (!this.file || this.fileIdError) return;
    this.run(this.pluginService.install(this.fileId, this.file), `${this.fileId} is installed and disabled.`,
      () => this.file = null);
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
