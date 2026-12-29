import { Component, OnInit } from '@angular/core';
import { Router } from '@angular/router';

import { LayoutService } from './service/app.layout.service';

@Component({
    selector: 'app-menu',
    templateUrl: './app.menu.component.html',
    standalone: false
})
export class AppMenuComponent implements OnInit {

    model: any[] = [];

    constructor(public layoutService: LayoutService,
        private router: Router
    ) { }

    ngOnInit() {
        this.model = [
            {
                label: 'Menu',
                items: [
                    { label: 'Dashboard', icon: 'pi pi-fw pi-home', routerLink: ['/'] },
                    { label: 'Swarm', icon: 'pi pi-fw pi-share-alt', routerLink: ['swarm'] },
                    { label: 'Network', icon: 'pi pi-fw pi-wifi', routerLink: ['network'] },
                    { label: 'Pools', icon: 'pi pi-fw pi-server', routerLink: ['pool'] },
                    { label: 'Plugins', icon: 'pi pi-fw pi-box', routerLink: ['plugins'] },
                    { label: 'Settings', icon: 'pi pi-fw pi-cog', routerLink: ['settings'] },
                    { label: 'Logs', icon: 'pi pi-fw pi-list', routerLink: ['logs'] },
                    { label: 'Whitepaper', icon: 'pi pi-fw pi-bitcoin', command: () => window.open('/bitcoin.pdf', '_blank') },
                ]
            }
        ];
    }

    public isActive(routerLink: string[]): boolean {
        if (!routerLink) return false;
        return this.router.isActive(this.router.createUrlTree(routerLink), {
            paths: 'exact',
            queryParams: 'exact',
            fragment: 'ignored',
            matrixParams: 'ignored'
        });
    }

    public navigateOrExecute(item: any) {
        if (item.routerLink) {
            this.router.navigate(item.routerLink);
        } else if (item.command) {
            item.command();
        }
    }
}
