/* RP2040（Pico と SKJÁR はどちらもフラッシュ 2 MB）。
   最後の 3 セクタ（12 KB）はプログラムに使わない：最後の 2 つは RMK の Storage（Vial で変えたキーマップ）、
   その手前の 1 つは VialRGB の設定（src/vialrgb.rs）。プログラムがそこまで大きくなったら、リンクで止まる */
MEMORY {
    BOOT2 : ORIGIN = 0x10000000, LENGTH = 0x100
    FLASH : ORIGIN = 0x10000100, LENGTH = 2048K - 0x100 - 12K
    RAM   : ORIGIN = 0x20000000, LENGTH = 256K
}

EXTERN(BOOT2_FIRMWARE)

SECTIONS {
    .boot2 ORIGIN(BOOT2) :
    {
        KEEP(*(.boot2));
    } > BOOT2
} INSERT BEFORE .text;
