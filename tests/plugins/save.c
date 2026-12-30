#include <assert.h>
#include "plugin_save.h"

int main(void)
{
    pending_save_t s = {0};
    plugin_vm_t vm = {.store = "a", .store_len = 1, .store_dirty = true};
    save_stage(&s, &vm);
    assert(save_due(&s, 123));
    save_complete(&s, 123, true);
    assert(!save_due(&s, 400000));

    // Repeated updates, then a different VM for the same storage key.
    vm.store[0] = 'b';
    vm.store_dirty = true;
    save_stage(&s, &vm);
    memset(vm.store, 'c', sizeof(vm.store));
    vm.store[1] = 0;
    vm.store_len = sizeof(vm.store);
    vm.store_dirty = true;
    save_stage(&s, &vm);
    plugin_vm_t restarted = {0};
    assert(save_restore(&s, &restarted));
    assert(restarted.has_store && !restarted.store_dirty);
    assert(restarted.store_len == sizeof(vm.store));
    assert(!memcmp(restarted.store, vm.store, sizeof(vm.store)));
    assert(!save_due(&s, 300122));
    assert(save_due(&s, 300123));
    save_complete(&s, 300123, false);
    assert(!save_due(&s, 600122));
    assert(save_due(&s, 600123));
    save_complete(&s, 600123, true);
    assert(!save_restore(&s, &restarted));

    vm.store_dirty = true;
    save_stage(&s, &vm);
    save_forget(&s);
    assert(!save_restore(&s, &restarted));
    assert(!save_due(&s, 900123));
    plugin_vm_t empty = {.store_dirty = true};
    save_stage(&s, &empty);
    assert(!save_due(&s, 900122));
    assert(save_due(&s, 900123));
    assert(save_restore(&s, &restarted) && restarted.store_len == 0);
    pending_save_t other = {.dirty = true};
    assert(save_due(&other, 600124));
}
