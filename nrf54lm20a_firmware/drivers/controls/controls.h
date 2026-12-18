#ifndef NRF54LM20A_CONTROLS_H
#define NRF54LM20A_CONTROLS_H
#include <stdbool.h>
#include <stdint.h>

#define NRF54LM20A_ENCODERS 2u
/* AB = (A << 1) | B. Full-step uses one detent state; half-step also
 * uses its bitwise opposite. Direction is a configurable convention. */
struct nrf54lm20a_encoder_config { uint8_t detent_ab, edges; bool reverse; };
struct nrf54lm20a_encoder {
    struct nrf54lm20a_encoder_config cfg;
    uint8_t previous;
    int8_t partial;
    bool initialized, synced;
    uint32_t invalid;
};
int nrf54lm20a_encoder_init(struct nrf54lm20a_encoder *e, struct nrf54lm20a_encoder_config cfg);
/* Re-arm after power, input error or sampling gap; no synthetic steps. */
void nrf54lm20a_encoder_resync(struct nrf54lm20a_encoder *e);
/* Valid coherent sample only. Returns status; *step = -1, 0 or +1. */
int nrf54lm20a_encoder_sample(struct nrf54lm20a_encoder *e, uint8_t ab, int8_t *step);

/* Consumer page 0x0C, separate from keyboard page 0x07.
 * Speaker mute is not microphone mute. No product assignments implied. */
enum nrf54lm20a_media_usage {
    NRF54LM20A_MEDIA_RELEASE = 0, NRF54LM20A_MEDIA_NEXT = 0xb5,
    NRF54LM20A_MEDIA_PREV = 0xb6, NRF54LM20A_MEDIA_PLAY_PAUSE = 0xcd,
    NRF54LM20A_MEDIA_MUTE = 0xe2, NRF54LM20A_MEDIA_VOL_UP = 0xe9,
    NRF54LM20A_MEDIA_VOL_DOWN = 0xea
};
#define NRF54LM20A_MEDIA_CAPACITY 16u
#define NRF54LM20A_MEDIA_TIMEOUT_MS 1000u
/* Semantic consumer action, not a combined USB/BLE/RF wire format. */
struct nrf54lm20a_media_action { uint32_t token, epoch; uint16_t usage; };
struct nrf54lm20a_media {
    uint16_t queue[NRF54LM20A_MEDIA_CAPACITY];
    uint8_t head, count;
    bool ready, synced, pressed, pending;
    uint32_t epoch, next_token, issued_ms, dropped;
    int fault;
    struct nrf54lm20a_media_action in_flight;
};
/* Single owner. Init only after quiescing old transport/callbacks. */
void nrf54lm20a_media_init(struct nrf54lm20a_media *m);
/* On a changed link/epoch, discard old events; adapter must quiesce
 * old sends before marking a new link ready. */
int nrf54lm20a_media_link(struct nrf54lm20a_media *m, bool ready, uint32_t epoch);
/* Accept one pulse only when synchronized and ready. Full queue rejects
 * newest event. Local actions (profile, mic, haptic etc.) are not usages. */
int nrf54lm20a_media_enqueue(struct nrf54lm20a_media *m, uint16_t usage);
/* 1 = copy and dispatch once; 0 = wait; negative = fault/error.
 * Initial zero, then press/release pairs; completion before next action.
 * Time in ordered uint32_t milliseconds with gaps < half range. */
int nrf54lm20a_media_tick(struct nrf54lm20a_media *m, uint32_t now, struct nrf54lm20a_media_action *out);
int nrf54lm20a_media_complete(struct nrf54lm20a_media *m, uint32_t token, uint32_t epoch,
                           int status, uint32_t now);
int nrf54lm20a_controls_selftest(void);
#endif
