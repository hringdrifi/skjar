/* RP2040（Pico と SKJÁR はどちらもフラッシュ 2 MB）。
   最後の 11 セクタ（44 KB）はプログラムに使わない：前から、8 つが RMK の Storage（Vial で変えたキーマップ。
   src/vial.rs）、1 つが VialRGB の設定（src/vialrgb.rs）、最後の 2 つは空き（2026-12-25 まで Storage だった）。
   プログラムがそこまで大きくなったら、リンクで止まる */
MEMORY {
    BOOT2 : ORIGIN = 0x10000000, LENGTH = 0x100
    FLASH : ORIGIN = 0x10000100, LENGTH = 2048K - 0x100 - 44K
    RAM   : ORIGIN = 0x20000000, LENGTH = 256K
}

EXTERN(BOOT2_FIRMWARE)

SECTIONS {
    .boot2 ORIGIN(BOOT2) :
    {
        KEEP(*(.boot2));
    } > BOOT2
} INSERT BEFORE .text;
