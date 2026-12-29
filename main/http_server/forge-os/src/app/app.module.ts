import 'chartjs-adapter-moment';

import { CommonModule, HashLocationStrategy, LocationStrategy } from '@angular/common';
import { HttpClientModule } from '@angular/common/http';
import { NgModule } from '@angular/core';
import { FormsModule, ReactiveFormsModule } from '@angular/forms';
import { BrowserModule } from '@angular/platform-browser';
import { BrowserAnimationsModule } from '@angular/platform-browser/animations';
import { ToastrModule } from 'ngx-toastr';
import { providePrimeNG } from 'primeng/config';

import { AppRoutingModule } from './app-routing.module';
import { AppComponent } from './app.component';
import { EditComponent } from './components/edit/edit.component';
import { PoolComponent } from './components/pool/pool.component';
import { PluginsComponent } from './components/plugins/plugins.component';
import { NetworkEditComponent } from './components/network-edit/network.edit.component';
import { HomeComponent } from './components/home/home.component';
import { LoadingComponent } from './components/loading/loading.component';
import { LogsComponent } from './components/logs/logs.component';
import { NetworkComponent } from './components/network/network.component';
import { SettingsComponent } from './components/settings/settings.component';
import { SwarmComponent } from './components/swarm/swarm.component';
import { AppLayoutModule } from './layout/app.layout.module';
import { ANSIPipe } from './pipes/ansi.pipe';
import { DateAgoPipe } from './pipes/date-ago.pipe';
import { HashSuffixPipe } from './pipes/hash-suffix.pipe';
import { TruncateMiddlePipe } from './pipes/truncate-middle.pipe';
import { DiffSuffixPipe } from './pipes/diff-suffix.pipe';
import { SatsPipe } from './pipes/sats.pipe';
import { ModalComponent } from './components/modal/modal.component';
import { PrimeNGModule } from './prime-ng.module';
import { ForgePreset } from './theme/forge-preset';

const components = [
  AppComponent,
  EditComponent,
  NetworkEditComponent,
  HomeComponent,
  LoadingComponent,
  NetworkComponent,
  SettingsComponent,
  LogsComponent,
  PoolComponent,
  PluginsComponent
];

@NgModule({
  declarations: [
    ...components,

    SwarmComponent,
    ModalComponent,
    ANSIPipe,
    DateAgoPipe,
    HashSuffixPipe,
    DiffSuffixPipe,
    SatsPipe,
    TruncateMiddlePipe
  ],
  imports: [
    BrowserModule,
    AppRoutingModule,
    HttpClientModule,
    ReactiveFormsModule,
    FormsModule,
    ToastrModule.forRoot({
      positionClass: 'toast-bottom-right'
    }),
    BrowserAnimationsModule,
    CommonModule,
    PrimeNGModule,
    AppLayoutModule
  ],
  providers: [
    providePrimeNG({
      ripple: false,
      inputStyle: 'outlined',
      theme: {
        preset: ForgePreset,
        options: {
          darkModeSelector: '.layout-theme-dark',
          cssLayer: {
            name: 'primeng',
            order: 'primeng, forge-os'
          }
        }
      }
    }),
    { provide: LocationStrategy, useClass: HashLocationStrategy }
  ],
  bootstrap: [AppComponent]
})
export class AppModule { }
