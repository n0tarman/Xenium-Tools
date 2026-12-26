#include <string.h>
#include <xboxkrnl/xboxkrnl.h>
#include "xenium.h"

// See https://github.com/Ryzee119/OpenXenium/blob/master/Firmware/openxenium.vhd
// for Xenium CPLD details


static void _io_output(uint16_t address, uint8_t value) {
    __asm__ __volatile__("outb %b0,%w1" : : "a"(value), "Nd"(address));
}

static uint8_t _io_input(uint16_t address) {
    unsigned char v;
    __asm__ __volatile__("inb %w1,%0" : "=a"(v) : "Nd"(address));
    return v;
}

// IO CONTROL INTERFACE
// 0xEF on the 4MB OpenXenium CPLD (variant k-header-cs):
//   write: bit 7 half select (1 = extra 2MB), bits 6-4 header SCK / CS / MOSI outputs, bits 3-0 bank code
//   read:  bit 7 half as written, bit 6 '1' (4MB CPLD), bits 5-4 header INPUTS (IN4 / IN1), bits 3-0 bank code
// Bits 6-4 read back the header inputs and a feature flag, never the values written, so a read-modify-write would
// copy the input pins onto the outputs. Every 0xEF write therefore puts the header in its idle state instead:
// CS high (deselected), SCK and MOSI low, the same idle state PrometheOS uses. Older CPLDs ignore these bits or use
// them for the same SPI pins, so this is safe on them too.
#define XENIUM_HEADER_IDLE 0x20

// Set by xenium_cpld_has_4mb(). The CPLD decodes 0xEF bit 7 as the 4MB half select and reads it back as written.
// Older CPLDs read bit 7 as '1' whatever was written, so it is only compared once support is detected.
static bool cpld_has_4mb = false;

// The CPLD can miss an LPC cycle: the first 0xEF read after an XBE starts may get no answer and return 0xFF.
// No valid state the tool leaves the register in reads 0xFF, so read again in that case.
static uint8_t xenium_read_reg(void) {
    uint8_t reg = 0xFF;
    for (int tries = 0; tries < 4 && reg == 0xFF; tries++) {
        reg = _io_input(XENIUM_REGISTER_BANKING);
    }
    return reg;
}

static inline void xenium_write_reg(uint8_t bank) {
    _io_output(XENIUM_REGISTER_BANKING, XENIUM_HEADER_IDLE | (bank & (XENIUM_BANK_LOWER_HALF | 0x0F)));
}

static inline uint8_t xenium_bank_mask(void) {
    return cpld_has_4mb ? (XENIUM_BANK_LOWER_HALF | 0x0F) : 0x0F;
}

// bank is a bank code, with XENIUM_BANK_LOWER_HALF set for the 4MB extension. Bit 7 is always written explicitly,
// so a bank left in the lower half (e.g. by a bios booted from the extension) can't redirect standard accesses.
// The header bits are written idle (see XENIUM_HEADER_IDLE). The CPLD sometimes drops a 0xEF write, so read it
// back and retry until it sticks.
static inline bool xenium_set_bank(uint8_t bank) {
    uint8_t mask = xenium_bank_mask();
    for (int tries = 0; tries < 16; tries++) {
        xenium_write_reg(bank);
        if ((xenium_read_reg() & mask) == (bank & mask)) {
            return true;
        }
    }
    return false;
}

static inline uint8_t xenium_get_bank() {
    return xenium_read_reg() & xenium_bank_mask();
}

// FLASH MEMORY INTERFACE
// Set by xenium_flash_detect(). Selects the 32Mbit top boot geometry instead of the 29LV160 one.
static bool flash_is_4mb = false;

static inline void lpc_send_byte(uint32_t address, uint8_t data) {
    volatile uint8_t *lpc_mem_map = (volatile uint8_t *)LPC_MEMORY_BASE;
    lpc_mem_map[address] = data;
}

static inline uint8_t xenium_flash_read_byte(uint32_t address) {
    volatile uint8_t *lpc_mem_map = (volatile uint8_t *)LPC_MEMORY_BASE;
    return lpc_mem_map[address];
}

static inline void xenium_busy_wait(uint32_t address) {
    volatile uint8_t dummy;
    while ((dummy = xenium_flash_read_byte(address)) != xenium_flash_read_byte(address))
        ;
}

static inline void xenium_reset(void) {
    lpc_send_byte(0x0000, 0xF0);
}

static void xenium_sector_erase(uint32_t address) {
    // Address is any address within the sector to erase
    xenium_reset();
    lpc_send_byte(0xAAA, 0xAA);
    lpc_send_byte(0x555, 0x55);
    lpc_send_byte(0xAAA, 0x80);
    lpc_send_byte(0xAAA, 0xAA);
    lpc_send_byte(0x555, 0x55);
    lpc_send_byte(address, 0x30);
}

static uint8_t xenium_address_to_bank(uint32_t address) {
    if (address >= 0x300000) return XENIUM_BANK_EXT_2_1024; // 0x300000 to 0x3FFFFF (4MB flash only)
    if (address >= 0x200000) return XENIUM_BANK_EXT_1_1024; // 0x200000 to 0x2FFFFF (4MB flash only)
    if (address < 0x100000) return XENIUM_BANK_1_1024;      // 0x000000 to 0x0FFFFF
    if (address < 0x180000) return XENIUM_BANK_XENIUMOS;    // 0x100000 to 0x17FFFF
    if (address < 0x1C0000) return XENIUM_BANK_BOOTLOADER;  // 0x180000 to 0x1BFFFF
    return XENIUM_BANK_RECOVERY;                            // 0x1C0000 to 0x1FFFFF
}

// Sector numbers only need to be unique per physical sector. They are used to detect when a new sector must be erased.
static uint8_t xenium_address_to_sector(uint32_t address) {
    if (flash_is_4mb) {
        // 32Mbit top boot (MX29LV320ET and the others in xenium_is_4mb_flash()). The CPLD maps the standard
        // 2MB layout to the upper half of the chip, so the chip's 8 x 8kB boot sectors (0x3F0000+) appear at
        // 0x1F0000 to 0x1FFFFF. The extension at 0x200000+ is the lower half of the chip, which is all 64kB sectors.
        if (address >= 0x200000) return 39 + (address - 0x200000) / XENIUM_FLASH_SECTOR_SIZE; // 39 to 70
        if (address <= 0x1EFFFF) return address / XENIUM_FLASH_SECTOR_SIZE;                 // 0 to 30
        return 31 + (address - 0x1F0000) / 0x2000;                                        // 31 to 38
    }
    // 29LV160 top boot
    if (address <= 0x1EFFFF) return address / XENIUM_FLASH_SECTOR_SIZE;
    if (address <= 0x1F7FFF) return 31;
    if (address <= 0x1F9FFF) return 32;
    if (address <= 0x1FBFFF) return 33;
    if (address <= 0x1FFFFF) return 34;
    return 34;
}

void xenium_set_led(uint8_t led) {
    _io_output(XENIUM_REGISTER_LED, led);
}

void xenium_flash_read_stream(uint32_t address, uint8_t *data, uint32_t len) {
    volatile uint8_t *volatile lpc_mem_map = (uint8_t *)LPC_MEMORY_BASE;
    uint8_t bank = xenium_get_bank();
    uint8_t original_bank = bank;

    for (uint32_t i = 0; i < len; i++) {
        uint32_t read_address = address + i;

        // Make sure we are on the right bank
        uint8_t wanted_bank = xenium_address_to_bank(read_address);
        if (wanted_bank != bank) {
            bank = wanted_bank;
            xenium_set_bank(wanted_bank);
        }
        data[i] = lpc_mem_map[read_address];
    }
    xenium_set_bank(original_bank);
}

bool xenium_flash_program_stream(uint32_t address, uint8_t *data, uint32_t *len, uint32_t *error_count,
                                 bool erase_blank) {
    bool res = true;

    uint8_t sector = 0xFF;
    uint8_t bank = xenium_get_bank();

    uint32_t wl = *len;    

    for (uint32_t i = 0; i < wl; i++) {
        *len = *len - 1;
        uint32_t write_address = address + i;

        // Without erase_blank, 0xFF bytes are skipped entirely, so all 0xFF sectors are never erased
        if (!erase_blank && data[i] == 0xFF) {
            continue;
        }

        // Make sure we are on the right bank
        uint8_t wanted_bank = xenium_address_to_bank(write_address);
        if (wanted_bank != bank) {
            bank = wanted_bank;
            if (!xenium_set_bank(wanted_bank)) {
                // Never erase or program with the wrong bank selected
                *error_count = *error_count + 1;
                res = false;
                break;
            }
        }

        // If the sector has changed, we need to erase it before writing.
        // With erase_blank this happens even if the new data for the sector is all 0xFF, so no old data is left behind.
        uint8_t wanted_sector = xenium_address_to_sector(write_address);
        if (wanted_sector != sector) {
            sector = wanted_sector;
            xenium_sector_erase(write_address);
            xenium_busy_wait(write_address);
        }

        // Erased bytes are already 0xFF, no need to program them. They are still verified below to catch failed erases.
        if (data[i] != 0xFF) {
            lpc_send_byte(0xAAA, 0xAA);
            lpc_send_byte(0x555, 0x55);
            lpc_send_byte(0xAAA, 0xA0);
            lpc_send_byte(write_address, data[i]);
            xenium_busy_wait(write_address);
        }

        // Verify the data
        // On a legacy xodus xenium these sectors are protected, so don't worry about verifying this data
        // FIXME, only skip on a legacy xenium
        if (!flash_is_4mb && (sector == 28 || sector == 29 || sector == 32)) {
            continue;
        }

        uint8_t read_back = xenium_flash_read_byte(write_address);
        if (read_back != data[i]) {
            *error_count = *error_count + 1;
            res = false;
        }
    }
    xenium_reset();
    xenium_set_bank(XENIUM_BANK_BOOTLOADER);
    return res;
}

void xenium_chip_ids(uint8_t *manufacturer_id, uint8_t *device_id) {
    // A legacy xodus xenium needs something similar to a real Xos boot process to start working
    // Must be something quirky in the CPLD. This seems to work:
    unsigned char temp[8];
    uint8_t original_bank = xenium_get_bank();
    xenium_flash_read_stream(0x70, temp, 8);
    xenium_write_reg(XENIUM_BANK_XENIUMOS);
    xenium_flash_read_stream(0x70, temp, 8);
    xenium_write_reg(XENIUM_BANK_RECOVERY);
    xenium_flash_read_stream(0x70, temp, 8);
    // Checked write: the ID commands below must not go to another bank if this write is dropped
    xenium_set_bank(XENIUM_BANK_BOOTLOADER);

    xenium_reset();
    lpc_send_byte(0xAAA, 0xAA);
    lpc_send_byte(0x555, 0x55);
    lpc_send_byte(0xAAA, 0x90);
    *manufacturer_id = 0x00;
    *device_id = 0x00;
    *manufacturer_id = xenium_flash_read_byte(0x00);
    *device_id = xenium_flash_read_byte(0x02);
    // Leave autoselect mode, otherwise following reads return ID data instead of the array
    xenium_reset();
    xenium_set_bank(original_bank);
}

bool xenium_is_4mb_flash(uint8_t manufacturer_id, uint8_t device_id) {
    return (manufacturer_id == 0xC2 && device_id == XENIUM_DEVICE_ID_4MB) || // Macronix MX29LV320T / MX29LV320ET
           (manufacturer_id == 0x01 && device_id == 0xF6) ||                 // AMD / Spansion AM29LV320DT, S29AL032D (top)
           (manufacturer_id == 0x04 && device_id == 0xF6) ||                 // Fujitsu MBM29LV320TE
           (manufacturer_id == 0x20 && device_id == 0xCA);                   // ST / Numonyx M29W320DT
}

bool xenium_cpld_has_4mb(void) {
    // Write bank 0x01 with bit 7 clear. A 4MB capable CPLD reads bit 7 back as '0', older ones always read '1'.
    // Variant k also reads bit 6 as '1', but bit 7 is the test that the 4MB support itself works.
    uint8_t original = xenium_read_reg();
    bool detected = false;
    for (int tries = 0; tries < 16; tries++) {
        xenium_write_reg(XENIUM_BANK_BOOTLOADER);
        uint8_t reg = xenium_read_reg();
        if ((reg & 0x0F) == XENIUM_BANK_BOOTLOADER) { // The write stuck, so bit 7 is meaningful
            detected = (reg & XENIUM_BANK_LOWER_HALF) == 0;
            break;
        }
    }
    cpld_has_4mb = detected;
    xenium_set_bank(original & xenium_bank_mask());
    return detected;
}

uint32_t xenium_flash_detect(void) {
    uint8_t manufacturer_id, device_id;
    xenium_chip_ids(&manufacturer_id, &device_id);
    // The sector geometry follows the chip, but the extension is only reachable if the CPLD drives A21
    flash_is_4mb = xenium_is_4mb_flash(manufacturer_id, device_id);
    bool has_ext = flash_is_4mb && xenium_cpld_has_4mb();
    return has_ext ? XENIUM_FLASH_SIZE_MAX : XENIUM_FLASH_SIZE;
}
