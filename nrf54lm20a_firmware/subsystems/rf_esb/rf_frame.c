#include "rf_frame.h"
#include <errno.h>
#include <string.h>

int nrf54lm20a_rf_encode(const struct nrf54lm20a_rf_frame *frame,
                      uint8_t out[NRF54LM20A_RF_FRAME_SIZE])
{
    uint8_t next[NRF54LM20A_RF_FRAME_SIZE];
    if (!frame || !out) return -EINVAL;
    if (frame->report[28] & 0xf0u) return -ERANGE;
    next[0] = NRF54LM20A_RF_TAG;
    next[1] = (uint8_t)frame->seq;
    next[2] = (uint8_t)(frame->seq >> 8);
    memcpy(&next[3], frame->report, NRF54LM20A_RF_REPORT_SIZE);
    memcpy(out, next, sizeof(next));
    return 0;
}

int nrf54lm20a_rf_decode(const uint8_t *data, size_t len,
                      struct nrf54lm20a_rf_frame *out)
{
    struct nrf54lm20a_rf_frame next = {0};
    if (!data || !out) return -EINVAL;
    if (len != NRF54LM20A_RF_FRAME_SIZE) return -EMSGSIZE;
    if (data[0] != NRF54LM20A_RF_TAG || (data[31] & 0xf0u)) return -EBADMSG;
    next.seq = (uint16_t)((uint16_t)data[1] | ((uint16_t)data[2] << 8));
    memcpy(next.report, &data[3], sizeof(next.report));
    *out = next;
    return 0;
}

enum nrf54lm20a_rf_order nrf54lm20a_rf_track(struct nrf54lm20a_rf_tracker *tracker,
                                       uint16_t seq, uint16_t *missing)
{
    /* Callers must provide a valid tracker and output. */
    *missing = 0;
    if (!tracker->valid) {
        tracker->valid = true;
        tracker->last = seq;
        return NRF54LM20A_RF_FIRST;
    }
    uint16_t delta = (uint16_t)(seq - tracker->last);
    if (delta == 0u) return NRF54LM20A_RF_DUP;
    if (delta >= 0x8000u) return NRF54LM20A_RF_OLD;
    tracker->last = seq;
    *missing = (uint16_t)(delta - 1u);
    return delta == 1u ? NRF54LM20A_RF_NEXT : NRF54LM20A_RF_GAP;
}

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
int nrf54lm20a_rf_selftest(void)
{
    struct nrf54lm20a_rf_frame src = {.seq = 0xabcd}, dst = {0};
    uint8_t wire[32], saved[32];
    struct nrf54lm20a_rf_tracker tr = {0};
    uint16_t missing = 99;
    for (unsigned int i = 0; i < 28u; ++i) src.report[i] = (uint8_t)(i * 9u);
    src.report[28] = 0x0f;
    CHECK(nrf54lm20a_rf_encode(&src, wire) == 0);
    CHECK(wire[0] == 0xc1 && wire[1] == 0xcd && wire[2] == 0xab);
    CHECK(nrf54lm20a_rf_decode(wire, sizeof(wire), &dst) == 0);
    CHECK(dst.seq == src.seq && !memcmp(dst.report, src.report, 29));
    memcpy(saved, wire, sizeof(wire));
    src.report[28] = 0x10;
    CHECK(nrf54lm20a_rf_encode(&src, wire) == -ERANGE && !memcmp(wire, saved, 32));
    CHECK(nrf54lm20a_rf_decode(wire, 31, &dst) == -EMSGSIZE);
    CHECK(nrf54lm20a_rf_decode(wire, 33, &dst) == -EMSGSIZE);
    wire[0] = 0;
    CHECK(nrf54lm20a_rf_decode(wire, 32, &dst) == -EBADMSG);
    wire[0] = 0xc1; wire[31] = 0x80;
    CHECK(nrf54lm20a_rf_decode(wire, 32, &dst) == -EBADMSG);
    CHECK(dst.seq == 0xabcd && !memcmp(dst.report, &saved[3], 29));
    CHECK(nrf54lm20a_rf_encode(NULL, wire) == -EINVAL);
    CHECK(nrf54lm20a_rf_encode(&src, NULL) == -EINVAL);
    CHECK(nrf54lm20a_rf_decode(NULL, 32, &dst) == -EINVAL);
    CHECK(nrf54lm20a_rf_decode(wire, 32, NULL) == -EINVAL);
    CHECK(nrf54lm20a_rf_track(&tr, 65534, &missing) == NRF54LM20A_RF_FIRST && missing == 0);
    CHECK(nrf54lm20a_rf_track(&tr, 65535, &missing) == NRF54LM20A_RF_NEXT && missing == 0);
    CHECK(nrf54lm20a_rf_track(&tr, 0, &missing) == NRF54LM20A_RF_NEXT && missing == 0);
    CHECK(nrf54lm20a_rf_track(&tr, 0, &missing) == NRF54LM20A_RF_DUP && missing == 0);
    CHECK(nrf54lm20a_rf_track(&tr, 65535, &missing) == NRF54LM20A_RF_OLD && tr.last == 0);
    CHECK(nrf54lm20a_rf_track(&tr, 3, &missing) == NRF54LM20A_RF_GAP && missing == 2);
    CHECK(nrf54lm20a_rf_track(&tr, 32771, &missing) == NRF54LM20A_RF_OLD && tr.last == 3);
    CHECK(nrf54lm20a_rf_track(&tr, 4, &missing) == NRF54LM20A_RF_NEXT && missing == 0);
    return 0;
}
