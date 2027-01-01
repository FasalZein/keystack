#include "../ks_image_stamp.h"

// Model a queued job whose resolution changed. Use original system binaries:
// macOS can kill a copied platform executable even when it is unchanged.
static void test_program_replacement(void) {
    NSString *exe = @"/bin/echo";
    int fd = open(exe.fileSystemRepresentation, O_RDONLY);
    KsImageStamp stamp;
    SEC_CHECK(fd >= 0 && ks_image_stamp(fd, true, &stamp));
    close(fd);
    g_test_live_host = 42;
    for (int replaced = 0; replaced <= 1; replaced++) {
        if (replaced) exe = @"/usr/bin/true";
        const char *argv = exe.UTF8String;
        SEC_CHECK(switchblade_mac_ext_run_argv(42, (const uint8_t *)"plugin:demo", 11,
            (const uint8_t *)argv, strlen(argv), 0, NULL, 0, NULL, 0, NULL, 0, (const uint8_t *)&stamp, sizeof stamp));
        uint8_t output[4096] = {0};
        double deadline = subtask_now_s() + 5;
        while (!switchblade_mac_script_read(42, output, sizeof output - 1) && subtask_now_s() < deadline) usleep(1000);
        SEC_CHECK(strstr((char *)output, "plugin:demo") != NULL);
        SEC_CHECK((output[0] == '0') == !replaced);
    }
    g_test_live_host = 0;
}
