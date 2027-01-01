// clang -fobjc-arc -Wall -Wextra -Werror -Wl,-dead_strip -framework Cocoa -framework Carbon -framework ApplicationServices tests/ai_pin_mac.m -o "$PI_SCRATCH/pin" && "$PI_SCRATCH/pin"
#include "../libs/switchblade_host/mac/ai_commands_mac.m"
#include "../libs/switchblade_host/mac/ax_selection.h"
#include <assert.h>

_Atomic(SwitchbladeDesktop *) g_desktop;
bool ax_is_password_manager_bundle(NSString *bid) { (void)bid; return false; }

int main(void) {
    @autoreleasepool {
        SwitchbladeDesktop desktop = { .ax_mu = PTHREAD_MUTEX_INITIALIZER };
        atomic_store(&g_desktop, &desktop);
        desktop.ax.pid = getpid() + 1;
        desktop.ax.seq = 1;
        // A PID alone never identifies a field, even if AX says Empty.
        for (unsigned status = AxPending; status <= AxTooLarge; status++) {
            desktop.ax.status = status;
            assert(!switchblade_mac_ai_pin_target(0));
        }
        atomic_store(&g_desktop, NULL);
    }
}
