#!/usr/bin/env python3
"""iPhone 17 (iPhone18,3, codename v57) device-tree identity tables.

Copied byte-for-byte from annibale's xnuloader/identity_v57.h, which its
mkidentity.py generated from the device tree of the iPhone18,3 iOS 26 firmware.
The fairlady ADT uses the same identity as annibale's working iOS 26 run:
iOS user space looks its device up by these root/product properties, and
MobileGestalt picks the screen class / artwork scale (1206x2622 @3x, 460 dpi)
from them, matching the fbwidth/fbheight/fbpitch boot-args the ADT also sets.

Two values are normalised exactly as annibale's loader does by default:
artwork-display-gamut -> "sRGB" (a P3 panel claim makes WebKit ask for 10-bit
surfaces the port renders black) and front-cam-rotation-isp -> 0.
"""

TABLES = {
    'root': (
        [
            ('target-type', 0, 4),
            ('manufacturer', 4, 11),
            ('target-sub-type', 15, 6),
            ('compatible', 21, 26),
            ('model', 47, 11),
            ('device-tree-tag', 58, 33),
            ('device_type', 91, 8),
        ],
        bytes.fromhex(
            "563537004170706c6520496e632e005635374150005635374150006950686f6e6531382c33004170706c6541524d006950686f6e6531382c3300456d"
            "62656464656444657669636554726565732d31313135362e3136302e323300626f6f74726f6d00"
        ),
    ),
    'product': (
        [
            ('ptp-large-files', 0, 4),
            ('artwork-scale-factor', 4, 4),
            ('low-power-wallet-mode', 8, 4),
            ('rear-cam-offset-from-center', 12, 20),
            ('allow-32bit-apps', 32, 4),
            ('device-perf-memory-class', 36, 4),
            ('compatible-device-fallback', 40, 11),
            ('chrome-identifier', 51, 38),
            ('thin-bezel', 89, 4),
            ('supports-camera-button', 93, 4),
            ('unique-model', 97, 6),
            ('product-id', 103, 20),
            ('graphics-featureset-class', 123, 8),
            ('activation-protocol-version', 131, 4),
            ('supports-gray-dimming', 135, 0),
            ('artwork-dynamic-displaymode', 135, 2),
            ('nfc-express', 137, 4),
            ('hearingaid-audio-equalization', 141, 4),
            ('graphics-featureset-fallbacks', 145, 80),
            ('itunes-min-ver', 225, 4),
            ('front-cam-rotation-isp', 229, 4),
            ('supports-avatars', 233, 0),
            ('volume-up-button-location', 233, 20),
            ('builtin-mics', 253, 4),
            ('bluetooth-le', 257, 4),
            ('car-integration', 261, 4),
            ('has-applelpm', 265, 4),
            ('gps-capable', 269, 4),
            ('hme-in-arkit', 273, 4),
            ('mobiledevice-min-ver', 277, 12),
            ('carplay-2', 289, 4),
            ('single-stage-boot', 293, 4),
            ('oled-display', 297, 4),
            ('find-my', 301, 4),
            ('device-color-policy', 305, 4),
            ('framebuffer-identifier', 309, 37),
            ('product-description', 346, 10),
            ('display-mirroring', 356, 4),
            ('alisha', 360, 4),
            ('supports-maps-optical-heading', 364, 0),
            ('compatible-app-variant', 364, 2),
            ('artwork-device-idiom', 366, 6),
            ('public-key-accelerator', 372, 4),
            ('supports-personal-translator', 376, 4),
            ('volume-down-button-location', 380, 20),
            ('watch-companion', 400, 4),
            ('front-cam-offset-from-center', 404, 20),
            ('ui-background-quality', 424, 4),
            ('ephemeral-data-mode', 428, 4),
            ('app-macho-architecture', 432, 7),
            ('partition-style', 439, 4),
            ('bmu2-chip-id', 443, 4),
            ('personal-hotspot', 447, 4),
            ('exclaves-enabled', 451, 4),
            ('ringer-button-location', 455, 20),
            ('supports-lotx', 475, 4),
            ('supports-recoveryos', 479, 4),
            ('artwork-display-gamut', 483, 3),
            ('hearingaid-low-energy-audio', 486, 4),
            ('lockdown-certtype', 490, 4),
            ('island-notch-location', 494, 4),
            ('sandman-support', 498, 4),
            ('supports-burnin-mitigation', 502, 4),
            ('bmu-num-enabled', 506, 4),
            ('low-power-express', 510, 4),
            ('supports-pearl-motion-detection', 514, 0),
            ('hme-refresh-rate', 514, 4),
            ('sub-product-type', 518, 11),
            ('product-name', 529, 10),
            ('RF-exposure-separation-distance', 539, 4),
            ('collision-sos', 543, 0),
            ('bmu-chip-id', 543, 4),
            ('iap2-protocol-supported', 547, 4),
            ('offline-dictation', 551, 4),
            ('udid-version', 555, 4),
            ('wifi-chipset', 559, 8),
            ('fdr-product-type', 567, 11),
            ('high-bandwidth-radio', 578, 4),
            ('ui-pip', 582, 4),
            ('bluetooth-lea2', 586, 4),
            ('hid-workgroup-interval', 590, 4),
            ('has-exclaves', 594, 4),
            ('bmu-num-supported', 598, 4),
            ('camera-button-location', 602, 20),
            ('ucrt-enforced', 622, 4),
            ('ui-reachability', 626, 4),
            ('location-reminders', 630, 4),
            ('has-boot-chime', 634, 4),
            ('bmu2-board-id', 638, 4),
            ('artwork-device-subtype', 642, 4),
            ('large-format-phone', 646, 4),
            ('has-virtualization', 650, 4),
            ('dictation', 654, 4),
            ('usb-c-smc-pwr', 658, 0),
            ('external-hdr', 658, 0),
            ('baseband-chipset', 658, 6),
            ('bmu-board-id', 664, 4),
            ('assistant', 668, 4),
            ('display-corner-radius', 672, 8),
            ('siri-gesture', 680, 4),
            ('side-button-location', 684, 20),
            ('ui-weather-quality', 704, 4),
        ],
        bytes.fromhex(
            "010000000300000001000000c7a90000595600008f090000e80300000000000001000000080000006950686f6e6531372c3100636f6d2e6170706c65"
            "2e64742e6465766963656b69742e6368726f6d652e70686f6e65313100010000000100000056353741500017af4e7fd5db10aeff272d7e6f43e9e8cb"
            "96c1ad4150504c4531300002000000300001000000010000004150504c45393a4150504c45383a4150504c45373a4150504c45363a4150504c45353a"
            "4150504c45343a4150504c45333a4150504c453376313a4150504c45323a4150504c45313a474c4553322c300000020b000e01000064280a00841516"
            "0006260600b0ad010010270000040000000100000001000000010000000100000001000000313832372e3130302e3134000100000001000000010000"
            "00010000000000000034453535333245442d313437302d343744312d424446342d374141393043323639353741006950686f6e652031370001000000"
            "01000000300070686f6e6500010000000100000064280a0084151600b6500800b0ad01001027000001000000c5050100ad1c00007c150000e8030000"
            "00000000640000000000000061726d36346500694f530000000000010000000100000064280a0084151600d6520400880d0100102700000100000001"
            "00000050330001000000010000009000000001000000010000000000000001000000550000006950686f6e6531382c33006950686f6e652031370005"
            "00000005e5000001000000010000000200000070726f78696d61006950686f6e6531382c330001000000010000000100000001000000010000000000"
            "00006e280a00ac151600ea4e0d00d09b02001027000001000000010000000100000001000000000000003e0a00000000000001000000010000006d61"
            "7632350057330000010000003e00000001000000010000006e280a00ac15160087b8060036b302001027000064000000"
        ),
    ),
    'haptics': (
        [
            ('closed-loop', 0, 4),
            ('supports-3rd-party-haptics', 4, 4),
            ('power-control-features', 8, 4),
        ],
        bytes.fromhex(
            "010000000100000002000000"
        ),
    ),
    'camera': (
        [
            ('photos-live-video-rendering', 0, 0),
            ('rear-auto-hdr', 0, 4),
            ('live-photo-capture', 4, 4),
            ('front-cam-superwide-capability', 8, 4),
            ('live-photo-auto', 12, 4),
            ('rear-burst', 16, 4),
            ('rear-max-burst-length', 20, 4),
            ('rear-max-video-frame_rate', 24, 4),
            ('pearl-camera', 28, 4),
            ('front-max-slomo-video-fps-720p', 32, 4),
            ('rear-max-video-zoom', 36, 4),
            ('front-max-video-fps-4k', 40, 4),
            ('rear-max-slomo-video-fps-1080p', 44, 4),
            ('portrait-lighting-strength', 48, 4),
            ('pipelined-stillimage-capability', 52, 4),
            ('front-max-burst-length', 56, 4),
            ('rear-hdr-on', 60, 4),
            ('camera-hdr-version', 64, 4),
            ('live-effects', 68, 4),
            ('p3-color-space-video-recording', 72, 4),
            ('front-hdr-on', 76, 4),
            ('front-flash-capability', 80, 4),
            ('rear-max-video-fps-720p', 84, 4),
            ('flash', 88, 4),
            ('front-max-video-zoom', 92, 4),
            ('front-auto-hdr', 96, 4),
            ('spatial-over-capture', 100, 4),
            ('stage-light-portrait-preview', 104, 4),
            ('front-auto-focus', 108, 4),
            ('panorama', 112, 4),
            ('rear-slowmo', 116, 4),
            ('rear-max-slomo-video-fps-720p', 120, 4),
            ('front-slowmo', 124, 4),
            ('rear-variable-frame-rate', 128, 4),
            ('moment-capture', 132, 4),
            ('rear-max-video-fps-4k', 136, 4),
            ('video-stills', 140, 4),
            ('rear-cam-sup-wide-af-capability', 144, 4),
            ('rear-hdr', 148, 4),
            ('front-burst-image-duration', 152, 4),
            ('rear-max-video-fps-1080p', 156, 4),
            ('aggregate-cam-video-zoom', 160, 4),
            ('photo-capture-on-touch-down', 164, 4),
            ('front-max-video-fps-720p', 168, 4),
            ('rear-burst-image-duration', 172, 4),
            ('rear-stage-light-portrait', 176, 4),
            ('aggregate-cam-photo-zoom', 180, 4),
            ('front-max-slomo-video-fps-1080p', 184, 4),
            ('rear-cam-superwide-capability', 188, 4),
            ('auto-low-light-video', 192, 4),
            ('front-burst', 196, 4),
            ('camera-ui-version', 200, 4),
            ('auto-focus', 204, 4),
            ('aggregate-camera', 208, 4),
            ('post-effects', 212, 4),
            ('front-low-light-photo', 216, 4),
            ('front-variable-frame-rate', 220, 4),
            ('front-max-video-fps-1080p', 224, 4),
            ('front-hdr', 228, 4),
            ('video-cap', 232, 4),
            ('deferred-processing', 236, 4),
            ('front-stage-light-portrait', 240, 0),
            ('rear-low-light-photo', 240, 4),
        ],
        bytes.fromhex(
            "0100000001000000010000000100000001000000580200003c0000000100000078000000030000003c000000f0000000010000000100000058020000"
            "0100000003000000010000000100000001000000010000003c0000000100000001000000010000000100000001000000010000000100000001000000"
            "f00000000100000001000000010000003c000000010000000100000001000000640000003c000000b0040000010000003c0000006400000001000000"
            "d0070000780000000100000001000000010000000200000001000000010000000100000001000000010000003c000000010000000200000001000000"
            "01000000"
        ),
    ),
    'buttons': (
        [
            ('home-button-type', 0, 4),
        ],
        bytes.fromhex(
            "02000000"
        ),
    ),
    'audio': (
        [
            ('acoustic-id', 0, 4),
        ],
        bytes.fromhex(
            "571f0000"
        ),
    ),
}


def table(kind):
    """Return [(property name, property bytes), ...] for one identity table."""
    props, data = TABLES[kind]
    return [(name, data[offset:offset + length]) for name, offset, length in props]
