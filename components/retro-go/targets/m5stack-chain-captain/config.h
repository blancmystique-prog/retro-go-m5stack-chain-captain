// Target definition for M5Stack Chain Captain (SKU C160, ESP32-S3R8)
// Hardware verified against official M5Stack Chain Captain docs, M5IOE1, M5PM1, M5GFX, M5Chain.
#define RG_TARGET_NAME              "M5STACK-CHAIN-CAPTAIN"

// Storage: 16MB internal Flash, no microSD slot -> internal FATFS "vfs" partition (~12MB)
#define RG_STORAGE_ROOT             "/sd"
#define RG_STORAGE_FLASH_PARTITION  "vfs"

// Audio: ES8311 I2S codec (I2C 0x18) + AW8737A speaker amp (GPIO21)
#define RG_AUDIO_USE_INT_DAC        0
#define RG_AUDIO_USE_EXT_DAC        1
#define RG_GPIO_SND_I2S_MCLK        GPIO_NUM_40
#define RG_GPIO_SND_I2S_BCK         GPIO_NUM_38
#define RG_GPIO_SND_I2S_WS          GPIO_NUM_41
#define RG_GPIO_SND_I2S_DATA        GPIO_NUM_42

// Video: 1.54" 240x240 JD9853A SPI LCD (240x320 GRAM, 180-deg rotation -> visible rows 80..319)
#define RG_SCREEN_DRIVER            0   // 0 = ILI9341/ST7789/JD9853A SPI
#define RG_SCREEN_HOST              SPI3_HOST
#define RG_SCREEN_SPEED             SPI_MASTER_FREQ_40M
#define RG_SCREEN_BACKLIGHT         1
#define RG_SCREEN_WIDTH             240
#define RG_SCREEN_HEIGHT            320
#define RG_SCREEN_ROTATE            0
#define RG_SCREEN_VISIBLE_AREA      {0, 80, 0, 0} // Left, Top, Right, Bottom -> 240x240 full screen
#define RG_SCREEN_SAFE_AREA         {0, 0, 0, 0}
#define RG_SCREEN_INIT()                                                                                         \
    ILI9341_CMD(0xDF, 0x98, 0x53);                                                                               \
    ILI9341_CMD(0xDE, 0x00);                                                                                     \
    ILI9341_CMD(0xB2, 0x38);                                                                                     \
    ILI9341_CMD(0xB7, 0x00, 0x29, 0x00, 0x51);                                                                   \
    ILI9341_CMD(0xBB, 0x28, 0x2F, 0x55, 0x73, 0x63, 0xF0);                                                       \
    ILI9341_CMD(0xC0, 0x22, 0xA2);                                                                               \
    ILI9341_CMD(0xC1, 0x12);                                                                                     \
    ILI9341_CMD(0xC3, 0x7D, 0x08, 0x08, 0x0C, 0xC2, 0x72, 0x22, 0x88);                                           \
    ILI9341_CMD(0xC4, 0x00, 0x00, 0xA0, 0x79, 0x0A, 0x0B, 0x16, 0x79, 0x0A, 0x0B, 0x16, 0x82);                   \
    ILI9341_CMD(0xC8, 0x3F, 0x29, 0x23, 0x20, 0x27, 0x2D, 0x2A, 0x2B,                                            \
                      0x2A, 0x28, 0x25, 0x17, 0x12, 0x0D, 0x07, 0x02,                                            \
                      0x3F, 0x29, 0x23, 0x20, 0x27, 0x2D, 0x2A, 0x2B,                                            \
                      0x2A, 0x28, 0x25, 0x17, 0x12, 0x0D, 0x07, 0x02);                                           \
    ILI9341_CMD(0xD0, 0x04, 0x04, 0x6A, 0x1C, 0x03);                                                             \
    ILI9341_CMD(0xD7, 0x00, 0x20);                                                                               \
    ILI9341_CMD(0xE6, 0x10);                                                                                     \
    ILI9341_CMD(0xDE, 0x01);                                                                                     \
    ILI9341_CMD(0xBB, 0x04);                                                                                     \
    ILI9341_CMD(0xD7, 0x12);                                                                                     \
    ILI9341_CMD(0xB7, 0x03, 0x13, 0xE5, 0x38, 0x38);                                                             \
    ILI9341_CMD(0xC1, 0x14, 0x15, 0xC0);                                                                         \
    ILI9341_CMD(0xC2, 0x06, 0x3A);                                                                               \
    ILI9341_CMD(0xC4, 0x72, 0x12);                                                                               \
    ILI9341_CMD(0xBE, 0x00);                                                                                     \
    ILI9341_CMD(0xDE, 0x00);                                                                                     \
    ILI9341_CMD(0x35, 0x00);                                                                                     \
    ILI9341_CMD(0x36, 0xC0); /* MY | MX (180-deg rotation), RGB order */                                         \
    ILI9341_CMD(0x3A, 0x05); /* 16-bit RGB565 */                                                                 \
    ILI9341_CMD(0x20);       /* Display Inversion OFF */

// Input: 3 onboard user buttons (KEYA=G1, KEYB=G4, KEYC=G5) + Chain Joystick (U205) over UART1
#define RG_GAMEPAD_GPIO_MAP {                                                                                    \
    {RG_KEY_A,      .num = GPIO_NUM_1, .pullup = 1, .level = 0}, /* KEYA (OK)   */                               \
    {RG_KEY_B,      .num = GPIO_NUM_4, .pullup = 1, .level = 0}, /* KEYB (PREV) */                               \
    {RG_KEY_START,  .num = GPIO_NUM_5, .pullup = 1, .level = 0}, /* KEYC (NEXT) */                               \
}
// Virtual combos: KEYC (Start) + Joystick Z (Select) = Menu; KEYC + KEYA = Options
#define RG_GAMEPAD_VIRT_MAP {                                                                                    \
    {RG_KEY_MENU,   .src = RG_KEY_START | RG_KEY_SELECT},                                                        \
    {RG_KEY_OPTION, .src = RG_KEY_START | RG_KEY_A},                                                             \
}
#define RG_RECOVERY_BTN             RG_KEY_A

// Battery: read via M5PM1 (0x6E) in chain_captain_hw.c
#define RG_BATTERY_DRIVER           99
#define RG_BATTERY_CALC_PERCENT(raw) (((raw) - 3000.f) / (4200.f - 3000.f) * 100.f)
#define RG_BATTERY_CALC_VOLTAGE(raw) ((raw) * 0.001f)

// SPI Display pins (LCD reset & backlight are on M5IOE1, handled by chain_captain_hw.c)
#define RG_GPIO_LCD_MISO            GPIO_NUM_NC
#define RG_GPIO_LCD_MOSI            GPIO_NUM_16
#define RG_GPIO_LCD_CLK             GPIO_NUM_15
#define RG_GPIO_LCD_CS              GPIO_NUM_45
#define RG_GPIO_LCD_DC              GPIO_NUM_46

// Internal I2C bus (M5PM1=0x6E, M5IOE1=0x4F, ES8311=0x18)
#define RG_GPIO_I2C_SCL             GPIO_NUM_2
#define RG_GPIO_I2C_SDA             GPIO_NUM_3
#define RG_I2C_SPEED                100000 // M5PM1 & M5IOE1 boot in 100kHz I2C mode

// PORT.CHAIN UART1 (Chain Joystick U205 + optional Chain Angle U208)
#define M5_CHAIN_UART_NUM           UART_NUM_1
#define M5_CHAIN_UART_TX            GPIO_NUM_18
#define M5_CHAIN_UART_RX            GPIO_NUM_17
#define M5_CHAIN_UART_BAUD          115200

// AW8737A Speaker Amplifier SHDN pin
#define M5_AW8737A_PA_GPIO          GPIO_NUM_21
