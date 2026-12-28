# M5Stack Chain Captain (SKU C160) target environment
IDF_TARGET = "esp32s3"
FW_FORMAT = "none"
# Launcher + retro-core (NES, GB/GBC, SMS/GG/COL, PCE, G&W, Lynx, SNES) + prboom-go (DOOM)
# Total apps ~2.8MB -> leaves 12MB internal Flash for ROMs in the 'vfs' FAT partition!
DEFAULT_APPS = "launcher retro-core prboom-go"
