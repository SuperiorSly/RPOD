// RPOD / ESP32-2432S028 (CYD) setup for the bundled TFT_eSPI.
// Everything is driven by the macros in ../../config.h (PANEL_ST7789, PANEL_INVERT, PANEL_BGR, PIN_TFT_*).
#ifndef USER_SETUP_LOADED
#define USER_SETUP_LOADED
#include "../../config.h"

#if PANEL_ST7789
  #define ST7789_DRIVER
#else
  #define ILI9341_DRIVER
#endif

#define TFT_WIDTH  240
#define TFT_HEIGHT 320

#ifndef TFT_BGR
#define TFT_BGR 0
#define TFT_RGB 1
#endif
#if PANEL_BGR
  #define TFT_RGB_ORDER TFT_BGR
#else
  #define TFT_RGB_ORDER TFT_RGB
#endif

#if PANEL_INVERT
  #define TFT_INVERSION_ON
#else
  #define TFT_INVERSION_OFF
#endif

#define USE_HSPI_PORT               // the CYD panel is on the HSPI pins
#define TFT_MISO  -1                // panel is write-only (keeps GPIO12 free)
#define TFT_MOSI  PIN_TFT_MOSI
#define TFT_SCLK  PIN_TFT_SCLK
#define TFT_CS    PIN_TFT_CS
#define TFT_DC    PIN_TFT_DC
#define TFT_RST   -1
// backlight (GPIO21) is driven by display.cpp with LEDC, not by TFT_eSPI

#define LOAD_GLCD                   // only the built-in 6x8 font and Font 2 (self-test screen); the UI uses its own fonts
#define LOAD_FONT2
#define SPI_FREQUENCY  40000000
#endif

// pull in the register definitions of the selected panel (this is what the stock selector file does)
#if defined (ILI9341_DRIVER)
  #include "TFT_Drivers/ILI9341_Defines.h"
  #define TFT_DRIVER 0x9341
#elif defined (ST7789_DRIVER)
  #include "TFT_Drivers/ST7789_Defines.h"
  #define TFT_DRIVER 0x7789
#endif
