#include "ble_report.h"
#include <errno.h>
#include <string.h>

const uint8_t nrf54lm20a_ble_report_map[] = {
    0x05, 0x01, 0x09, 0x06, 0xa1, 0x01,
    0x05, 0x07, 0x19, 0xe0, 0x29, 0xe7,
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
    0x75, 0x08, 0x95, 0x01, 0x81, 0x03,
    0x19, 0x00, 0x29, 0xdf, 0x15, 0x00, 0x26, 0xdf, 0x00,
    0x75, 0x08, 0x95, 0x06, 0x81, 0x00,
    0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x05, 0x91, 0x02,
    0x75, 0x03, 0x95, 0x01, 0x91, 0x03, 0xc0
};
const uint16_t nrf54lm20a_ble_report_map_size = sizeof(nrf54lm20a_ble_report_map);

static bool pressed(const struct nrf54lm20a_key_state *keys, unsigned int u)
{
    return (keys->bits[u / 32u] & (UINT32_C(1) << (u % 32u))) != 0u;
}

int nrf54lm20a_ble_encode(const struct nrf54lm20a_key_state *keys,
                       uint8_t out[NRF54LM20A_BLE_KBD_SIZE])
{
    uint8_t report[NRF54LM20A_BLE_KBD_SIZE] = {0};
    unsigned int n = 0;
    if (!keys || !out) return -EINVAL;
    if ((keys->bits[0] & UINT32_C(0x0f)) ||
        (keys->bits[7] & UINT32_C(0xffffff00))) return -ERANGE;
    for (unsigned int u = 0xe0; u <= 0xe7; ++u)
        if (pressed(keys, u)) report[0] |= (uint8_t)(1u << (u - 0xe0));
    for (unsigned int u = 4; u <= 0xdf; ++u) {
        if (!pressed(keys, u)) continue;
        if (n == 6u) { memset(&report[2], 1, 6); break; }
        report[2u + n++] = (uint8_t)u;
    }
    memcpy(out, report, sizeof(report));
    return 0;
}

#define CHECK(c) do { if (!(c)) return __LINE__; } while (0)
static void set(struct nrf54lm20a_key_state *keys, unsigned int u)
{
    keys->bits[u / 32u] |= UINT32_C(1) << (u % 32u);
}
int nrf54lm20a_ble_selftest(void)
{
    struct nrf54lm20a_key_state keys = {0};
    uint8_t report[8], saved[8];
    unsigned int size = 0, count = 0, in_bits = 0, out_bits = 0;
    for (unsigned int i = 0; i < nrf54lm20a_ble_report_map_size;) {
        uint8_t item = nrf54lm20a_ble_report_map[i++];
        unsigned int n = item & 3u;
        CHECK(item != 0xfeu && n <= 2u && i + n <= nrf54lm20a_ble_report_map_size);
        unsigned int value = n ? nrf54lm20a_ble_report_map[i] : 0u;
        if (n == 2u) value |= (unsigned int)nrf54lm20a_ble_report_map[i + 1u] << 8;
        i += n;
        CHECK((item & 0xfcu) != 0x84u);
        if (item == 0x75u) size = value;
        if (item == 0x95u) count = value;
        if (item == 0x81u) in_bits += size * count;
        if (item == 0x91u) out_bits += size * count;
    }
    CHECK(in_bits == 64u && out_bits == 8u);
    CHECK(nrf54lm20a_ble_encode(&keys, report) == 0);
    for (unsigned int i = 0; i < 8; ++i) CHECK(report[i] == 0);
    set(&keys, 0xe0); set(&keys, 0xe7); set(&keys, 0xdf); set(&keys, 4);
    CHECK(nrf54lm20a_ble_encode(&keys, report) == 0);
    CHECK(report[0] == 0x81 && report[1] == 0 && report[2] == 4 && report[3] == 0xdf);
    for (unsigned int i = 4; i < 8; ++i) CHECK(report[i] == 0);
    for (unsigned int u = 5; u <= 8; ++u) set(&keys, u);
    CHECK(nrf54lm20a_ble_encode(&keys, report) == 0 && report[7] == 0xdf);
    set(&keys, 9);
    CHECK(nrf54lm20a_ble_encode(&keys, report) == 0 && report[0] == 0x81 && report[1] == 0);
    for (unsigned int i = 2; i < 8; ++i) CHECK(report[i] == 1);
    memcpy(saved, report, sizeof(report));
    set(&keys, 1);
    CHECK(nrf54lm20a_ble_encode(&keys, report) == -ERANGE && !memcmp(saved, report, 8));
    keys.bits[0] &= ~UINT32_C(2); set(&keys, 0xe8);
    CHECK(nrf54lm20a_ble_encode(&keys, report) == -ERANGE && !memcmp(saved, report, 8));
    CHECK(nrf54lm20a_ble_encode(NULL, report) == -EINVAL);
    CHECK(nrf54lm20a_ble_encode(&keys, NULL) == -EINVAL);
    memset(&keys, 0, sizeof(keys));
    CHECK(nrf54lm20a_ble_encode(&keys, report) == 0);
    for (unsigned int i = 0; i < 8; ++i) CHECK(report[i] == 0);
    return 0;
}
