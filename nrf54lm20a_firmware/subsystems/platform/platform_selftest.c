#include "platform_policy.h"
#define CHECK(c) do { if (!(c)) return __LINE__; } while (0)
int nrf54lm20a_platform_selftest(void)
{
    for (unsigned int tier = 0; tier < 4; ++tier) {
        for (unsigned int sw = 0; sw < 2; ++sw) {
            for (unsigned int vb = 0; vb < 2; ++vb) {
                for (unsigned int clients = 0; clients < 4; ++clients) {
                    struct nrf54lm20a_platform_sample s = {
                        true, sw != 0, vb != 0, (tier & 2u) != 0, (tier & 1u) != 0
                    };
                    struct nrf54lm20a_platform_decision d =
                        nrf54lm20a_platform_decide(s, true, WORK_RF,
                            (clients & 1u) != 0, (clients & 2u) != 0);
                    enum nrf54lm20a_layout expected[] = {
                        LAYOUT_US, LAYOUT_EU, LAYOUT_JP, LAYOUT_UNKNOWN
                    };
                    bool usable = tier == 0 || tier == 2;
                    enum nrf54lm20a_work_request work =
                        sw ? WORK_RF : vb ? WORK_USB : WORK_OFF;
                    if (!usable && work != WORK_OFF) work = WORK_UNKNOWN;
                    CHECK(d.layout == expected[tier] && d.layout_supported == usable);
                    CHECK(d.external_present == (vb != 0) && d.work == work);
                    bool active = work == WORK_RF || work == WORK_USB;
                    CHECK(d.rgb_requested == (active && (clients & 1u)));
                    CHECK(d.lcd_requested == (active && (clients & 2u)));
                    CHECK(d.boost_requested == (active && clients != 0));
                    d = nrf54lm20a_platform_decide(s, false, WORK_BLE, true, true);
                    CHECK(d.work == (vb ? (usable ? WORK_USB : WORK_UNKNOWN) : WORK_OFF));
                    CHECK(!d.boost_requested);
                }
            }
        }
    }
    struct nrf54lm20a_platform_sample s = {true, true, true, false, false};
    CHECK(nrf54lm20a_platform_decide(s, true, WORK_BLE, false, true).work == WORK_BLE);
    CHECK(nrf54lm20a_platform_decide(s, true, WORK_BLE, false, true).boost_requested);
    CHECK(nrf54lm20a_platform_decide(s, true, WORK_USB, true, true).work == WORK_UNKNOWN);
    s.valid = false;
    struct nrf54lm20a_platform_decision d =
        nrf54lm20a_platform_decide(s, true, WORK_BLE, true, true);
    CHECK(d.work == WORK_UNKNOWN && d.layout == LAYOUT_UNKNOWN && !d.boost_requested);
    return 0;
}