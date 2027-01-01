// Included in desktop_ax_mac.m only. Revoke the capture generation under the
// same lock used to publish AX samples. Keep source identity for paste safety.
#pragma once
static _Atomic bool selection_enabled = false;

uint64_t ks_set_selection(uint64_t host, uint64_t enabled) {
    SwitchbladeDesktop *d = desktop_for(host);
    if (!d || d->headless) return 0;
    pthread_mutex_lock(&d->ax_mu);
    atomic_store(&selection_enabled, enabled != 0);
    if (!enabled) {
        d->ax.seq++;
        d->ax.parent_seq = 0;
        if (d->ax.selection) CFRelease(d->ax.selection);
        d->ax.selection = NULL;
        if (d->ax.status != AxSecure) d->ax.status = AxNoFocus;
    }
    pthread_mutex_unlock(&d->ax_mu);
    return 1;
}
