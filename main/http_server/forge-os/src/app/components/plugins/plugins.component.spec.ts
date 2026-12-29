import { CommonModule } from '@angular/common';
import { ComponentFixture, TestBed } from '@angular/core/testing';
import { FormsModule } from '@angular/forms';
import { NoopAnimationsModule } from '@angular/platform-browser/animations';
import { ToastrService } from 'ngx-toastr';
import { of, throwError } from 'rxjs';
import { PrimeNGModule } from 'src/app/prime-ng.module';
import { PluginService } from 'src/app/services/plugin.service';
import { ModalComponent } from '../modal/modal.component';
import { PluginsComponent } from './plugins.component';

describe('PluginsComponent', () => {
  let component: PluginsComponent;
  let fixture: ComponentFixture<PluginsComponent>;
  let service: jasmine.SpyObj<PluginService>;

  const choose = (...files: File[]) => component.chooseFiles({ target: { files, value: '' } } as unknown as Event);
  const manifest = (changes: object) => new File([JSON.stringify({ id: 'fan', name: 'Fan', version: '1.0.0', permissions: [], ...changes })], 'plugin.json');
  const source = new File(['return {}'], 'main.lua');

  beforeEach(() => {
    service = jasmine.createSpyObj<PluginService>('PluginService',
      ['getCatalog', 'list', 'install', 'setEnabled', 'remove']);
    service.getCatalog.and.returnValue(of([]));
    service.list.and.returnValue(of([{
      id: 'demo', enabled: true, verified: false, running: false, state: 'failed', memory: 0, error: 'main.lua:1: boom', log: ['hello'], bytes: 100, name: 'Demo', version: '1.0.0', author: '', description: '', permissions: []
    }]));
    service.install.and.returnValue(of({}));

    TestBed.configureTestingModule({
      declarations: [PluginsComponent, ModalComponent],
      imports: [CommonModule, FormsModule, NoopAnimationsModule, PrimeNGModule],
      providers: [
        { provide: PluginService, useValue: service },
        { provide: ToastrService, useValue: jasmine.createSpyObj('ToastrService', ['success', 'error']) }
      ]
    });
    fixture = TestBed.createComponent(PluginsComponent);
    component = fixture.componentInstance;
  });

  it('keeps installed plugins usable when the marketplace is unreachable', () => {
    service.getCatalog.and.returnValue(throwError(() => new Error('offline')));
    fixture.detectChanges();
    expect(component.state).toBe('ready');
    expect(component.catalogState).toBe('error');
    expect(fixture.nativeElement.textContent).toContain('marketplace could not be loaded');
    expect(fixture.nativeElement.textContent).toContain('Demo');
    expect(fixture.nativeElement.textContent).toContain('Sideloaded');
    expect(fixture.nativeElement.textContent).toContain('main.lua:1: boom');
    expect(fixture.nativeElement.textContent).toContain('hello');
  });

  it('shows why the miner refused a request', () => {
    service.list.and.returnValue(throwError(() => ({ error: { error: 'plugin storage unavailable' } })));
    fixture.detectChanges();
    expect(component.state).toBe('error');
    expect(component.errorMessage).toContain('plugin storage unavailable');
  });

  it('installs a sideloaded plugin only after the permissions were confirmed', async () => {
    fixture.detectChanges();
    await choose(manifest({ permissions: ['stats', 'net:ntfy.sh'] }), source);
    expect(component.fileError).toBe('');
    expect(component.installModal.isVisible).toBeTrue();
    expect(service.install).not.toHaveBeenCalled();

    component.confirmInstall(component.pending!);
    expect(service.install).toHaveBeenCalledOnceWith({
      id: 'fan', name: 'Fan', version: '1.0.0', author: '', description: '', permissions: ['stats', 'net:ntfy.sh'], source: 'return {}'
    });
  });

  it('refuses incomplete or unsupported packages', async () => {
    fixture.detectChanges();
    const refused: File[][] = [
      [source],
      [new File(['{'], 'plugin.json'), source],
      [manifest({ permissions: undefined }), source],
      [manifest({ permissions: ['root'] }), source],
      [manifest({ id: 'demo' }), source],
      [manifest({}), new File(['x'.repeat(8193)], 'main.lua')]
    ];
    for (const files of refused) {
      await choose(...files);
      expect(component.fileError).not.toBe('');
      expect(component.installModal.isVisible).toBeFalse();
    }
  });
});
