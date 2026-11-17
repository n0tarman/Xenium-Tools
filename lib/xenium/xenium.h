#ifndef _XENIUM_H_
#define _XENIUM_H_

#include <stdint.h>
#include <stdbool.h>

#ifdef NXDK
#define LPC_MEMORY_BASE 0xFF000000u
#endif

#define XENIUM_REGISTER_BANKING 0x00EF
#define XENIUM_REGISTER_LED 0x00EE

#define XENIUM_LED_OFF    0
#define XENIUM_LED_RED    1
#define XENIUM_LED_GREEN  2
#define XENIUM_LED_AMBER  3
#define XENIUM_LED_BLUE   4
#define XENIUM_LED_PURPLE 5
#define XENIUM_LED_TEAL   6
#define XENIUM_LED_WHITE  7

#define XENIUM_MANUF_ID  0x01
#define XENIUM_MANUF_ID1  0xC2
#define XENIUM_DEVICE_ID 0xC4     // 29LV160 top boot (AM29LV160xT, S29AL016xT, MX29LV160xT). 2MB
#define XENIUM_DEVICE_ID_4MB 0xA7 // MX29LV320ET top boot. 4MB
#define XENIUM_FLASH_NUM_SECTORS 35
#define XENIUM_FLASH_SECTOR_SIZE (0x10000)
#define XENIUM_FLASH_SIZE (1024 * 1024 * 2)     // Standard Xenium layout
#define XENIUM_FLASH_SIZE_MAX (1024 * 1024 * 4) // 4MB chip: standard layout + 2MB extension at 0x200000
#define XENIUM_FLASH_UPDATE_FILE_SIZE (1050964)

#define XENIUM_BANK_TSOP        0
#define XENIUM_BANK_BOOTLOADER  1
#define XENIUM_BANK_XENIUMOS    2
#define XENIUM_BANK_1           3
#define XENIUM_BANK_2           4
#define XENIUM_BANK_3           5
#define XENIUM_BANK_4           6
#define XENIUM_BANK_1_512       7
#define XENIUM_BANK_2_512       8
#define XENIUM_BANK_1_1024      9
#define XENIUM_BANK_RECOVERY    10
#define XENIUM_BANK_EXT_1_1024  11 // 0x200000 to 0x2FFFFF. 4MB flash only
#define XENIUM_BANK_EXT_2_1024  12 // 0x300000 to 0x3FFFFF. 4MB flash only

void xenium_set_led(uint8_t led);
void xenium_flash_read_stream(uint32_t address, uint8_t *data, uint32_t len);
bool xenium_flash_program_stream(uint32_t address, uint8_t *data, uint32_t *len, uint32_t *error_count);
void xenium_chip_ids(uint8_t *manufacturer_id, uint8_t *device_id);
// Reads the chip IDs and selects the matching flash geometry. Returns the usable flash size in bytes.
// Call this before reading or programming beyond XENIUM_FLASH_SIZE.
uint32_t xenium_flash_detect(void);

#endif
