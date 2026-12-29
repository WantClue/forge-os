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

  const choose = (file: File) => component.chooseFile({ target: { files: [file], value: '' } } as unknown as Event);

  beforeEach(() => {
    service = jasmine.createSpyObj<PluginService>('PluginService',
      ['getCatalog', 'list', 'install', 'setEnabled', 'remove', 'setToken', 'clearToken', 'hasToken']);
    service.getCatalog.and.returnValue(of([]));
    service.list.and.returnValue(of([{ id: 'demo', enabled: true, running: false, bytes: 100 }]));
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

  it('opens the installed tab when there is no catalog', () => {
    fixture.detectChanges();
    expect(component.state).toBe('ready');
    expect(component.activeTab).toBe(1);
    expect(fixture.nativeElement.textContent).toContain('demo');
  });

  it('asks for a token on 401 and forgets a rejected one', () => {
    service.list.and.returnValue(throwError(() => ({ status: 401 })));
    service.hasToken.and.returnValue(true);
    fixture.detectChanges();
    expect(component.state).toBe('locked');
    expect(component.tokenRejected).toBeTrue();
    expect(service.clearToken).toHaveBeenCalled();
  });

  it('derives a valid ID from the file name and uploads the file', () => {
    fixture.detectChanges();
    const file = new File(['return {}'], 'my fan curve.lua');
    choose(file);
    expect(component.fileId).toBe('my-fan-curve');
    component.sideload();
    expect(service.install).toHaveBeenCalledOnceWith('my-fan-curve', file);
  });

  it('refuses oversized files and duplicate IDs', () => {
    fixture.detectChanges();
    choose(new File(['x'.repeat(8193)], 'big.lua'));
    expect(component.file).toBeNull();
    expect(component.fileError).toContain('8193');

    choose(new File(['return {}'], 'demo.lua'));
    component.sideload();
    expect(service.install).not.toHaveBeenCalled();
  });
});
