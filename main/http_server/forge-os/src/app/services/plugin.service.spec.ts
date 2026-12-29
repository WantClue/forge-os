import { provideHttpClient } from '@angular/common/http';
import { HttpTestingController, provideHttpClientTesting } from '@angular/common/http/testing';
import { TestBed } from '@angular/core/testing';
import { PluginService } from './plugin.service';

describe('PluginService', () => {
  let service: PluginService;
  let http: HttpTestingController;
  const plugin = (id: string, permissions: string[]) => ({ id, permissions, signature: 'ab' });
  const answer = (index: object) => http.expectOne('https://wantclue.github.io/bitplug/index.json').flush(index);

  beforeEach(() => {
    TestBed.configureTestingModule({ providers: [provideHttpClient(), provideHttpClientTesting()] });
    service = TestBed.inject(PluginService);
    http = TestBed.inject(HttpTestingController);
  });

  it('offers only plugins whose permissions it knows', () => {
    let ids: string[] = [];
    service.getCatalog().subscribe(catalog => ids = catalog.map(p => p.id));
    answer({ version: 1, plugins: [plugin('a', ['stats', 'net:ntfy.sh']), plugin('b', ['root'])] });
    expect(ids).toEqual(['a']);
  });

  it('leaves out plugins without a signature', () => {
    let ids: string[] = [];
    service.getCatalog().subscribe(catalog => ids = catalog.map(p => p.id));
    answer({ version: 1, plugins: [plugin('a', []), { id: 'b', permissions: [] }] });
    expect(ids).toEqual(['a']);
  });

  it('refuses an index format it does not know', () => {
    let failed = false;
    service.getCatalog().subscribe({ error: () => failed = true });
    answer({ version: 2, plugins: [] });
    expect(failed).toBeTrue();
  });
});
