// Included by os_linux.c only. Linux has no camera view: every call answers "nothing there".
#pragma once

uint64_t switchblade_mac_camera_start(uint64_t h) { (void)h; return 0; }
uint64_t switchblade_mac_camera_stop(uint64_t h) { (void)h; return 0; }
uint64_t switchblade_mac_camera_switch(uint64_t h) { (void)h; return 0; }
uint64_t switchblade_mac_camera_devices(uint64_t h, uint8_t *b, uint64_t c) { (void)h;(void)b;(void)c; return 0; }
uint64_t switchblade_mac_camera_select(uint64_t h, uint64_t idx) { (void)h;(void)idx; return 0; }
uint64_t switchblade_mac_camera_snap(uint64_t h, const uint8_t *d, uint64_t dl, uint8_t *o, uint64_t oc) { (void)h;(void)d;(void)dl;(void)o;(void)oc; return 0; }
uint64_t switchblade_mac_camera_status(uint64_t h, uint8_t *b, uint64_t c) { (void)h;(void)b;(void)c; return 0; }
uint64_t switchblade_mac_camera_size(uint64_t h) { (void)h; return 0; }
int64_t switchblade_mac_camera_scan_read(uint64_t h, uint8_t *b, uint64_t c) { (void)h;(void)b;(void)c; return 0; }
uint64_t switchblade_mac_camera_request_permission(uint64_t h) { (void)h; return 0; }
uint64_t switchblade_mac_open_camera_settings(void) { return 0; }
