/* Official DK HIDS lab. Physical buttons only; no product GPIO or automatic typing. */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/settings/settings.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <bluetooth/services/hids.h>
#include "ble_report.h"

#if !defined(CONFIG_BOARD_NRF54LM20DK)
#error "BLE lab requires official nRF54LM20 DK"
#endif

#define ADV_WINDOW_MS 60000
#define NAME CONFIG_BT_DEVICE_NAME
BT_HIDS_DEF(hids, 1, NRF54LM20A_BLE_KBD_SIZE);
static const struct bt_data ad[] = {
    BT_DATA_BYTES(BT_DATA_FLAGS, BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR),
    BT_DATA_BYTES(BT_DATA_GAP_APPEARANCE, 0xc1, 0x03),
    BT_DATA_BYTES(BT_DATA_UUID16_ALL, BT_UUID_16_ENCODE(BT_UUID_HIDS_VAL)),
};
static const struct bt_data sd[] = {
    BT_DATA(BT_DATA_NAME_COMPLETE, NAME, sizeof(NAME) - 1),
};
static const struct gpio_dt_spec buttons[] = {
    GPIO_DT_SPEC_GET(DT_ALIAS(sw0), gpios), GPIO_DT_SPEC_GET(DT_ALIAS(sw1), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(sw2), gpios), GPIO_DT_SPEC_GET(DT_ALIAS(sw3), gpios),
};

static struct k_spinlock peer_lock;
static struct bt_conn *peer;
static atomic_t epoch, boot_mode, suspended, secured, advertising, leds;
static int64_t adv_deadline;

/* References protect the connection object, not the live link.
 * Never hold peer_lock while invoking HIDS or the Bluetooth stack. */
static struct bt_conn *peer_get(void)
{
    struct bt_conn *c;
    k_spinlock_key_t key = k_spin_lock(&peer_lock);
    c = peer ? bt_conn_ref(peer) : NULL;
    k_spin_unlock(&peer_lock, key);
    return c;
}

static void notify_changed(enum bt_hids_notify_evt evt)
{
    atomic_inc(&epoch);
    printk("[BLE] report CCC event=%d\n", evt);
}

static void output_changed(struct bt_hids_rep *rep, struct bt_conn *conn, bool write)
{
    ARG_UNUSED(conn);
    if (write && rep && rep->data && rep->size == 1u) {
        atomic_set(&leds, rep->data[0] & 0x1f);
        printk("[BLE] LED output=0x%02x\n", (unsigned int)atomic_get(&leds));
    }
}

static void mode_changed(enum bt_hids_pm_evt evt, struct bt_conn *conn)
{
    ARG_UNUSED(conn);
    atomic_set(&boot_mode, evt == BT_HIDS_PM_EVT_BOOT_MODE_ENTERED);
    atomic_inc(&epoch);
    printk("[BLE] protocol=%s\n", atomic_get(&boot_mode) ? "boot" : "report");
}

static void control_changed(enum bt_hids_cp_evt evt, struct bt_conn *conn)
{
    ARG_UNUSED(conn);
    if (evt == BT_HIDS_CP_EVT_HOST_SUSP) atomic_set(&suspended, 1);
    else if (evt == BT_HIDS_CP_EVT_HOST_EXIT_SUSP) atomic_clear(&suspended);
    else return;
    atomic_inc(&epoch);
    printk("[BLE] host suspended=%d\n", (int)atomic_get(&suspended));
}

static int hid_init(void)
{
    struct bt_hids_init_param init = {0};
    init.info.bcd_hid = 0x0101;
    init.info.b_country_code = 0;
    /* No remote wake or always-connectable claim: advertising is manual. */
    init.info.flags = 0;
    init.rep_map.data = nrf54lm20a_ble_report_map;
    init.rep_map.size = nrf54lm20a_ble_report_map_size;
    init.inp_rep_group_init.cnt = 1;
    init.inp_rep_group_init.reports[0].id = 0;
    init.inp_rep_group_init.reports[0].size = NRF54LM20A_BLE_KBD_SIZE;
    init.inp_rep_group_init.reports[0].handler = notify_changed;
    init.outp_rep_group_init.cnt = 1;
    init.outp_rep_group_init.reports[0].id = 0;
    init.outp_rep_group_init.reports[0].size = 1;
    init.outp_rep_group_init.reports[0].handler = output_changed;
    init.is_kb = true;
    init.boot_kb_notif_handler = notify_changed;
    init.boot_kb_outp_rep_handler = output_changed;
    init.pm_evt_handler = mode_changed;
    init.conn_cp_evt_handler = control_changed;
    return bt_hids_init(&hids, &init);
}

static void connected(struct bt_conn *conn, uint8_t err)
{
    atomic_clear(&advertising);
    if (err) {
        printk("[BLE] connection failed=0x%02x; press SW3 again\n", err);
        return;
    }
    atomic_clear(&secured);
    atomic_clear(&suspended);
    atomic_clear(&boot_mode);
    atomic_clear(&leds);
    int rc = bt_hids_connected(&hids, conn);
    if (rc) {
        printk("[BLE] HIDS context failed=%d\n", rc);
        (void)bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
        return;
    }
    k_spinlock_key_t key = k_spin_lock(&peer_lock);
    peer = bt_conn_ref(conn);
    atomic_inc(&epoch);
    k_spin_unlock(&peer_lock, key);
    struct bt_conn_info info;
    if (!bt_conn_get_info(conn, &info))
        printk("[BLE] connected interval_us=%u latency=%u\n",
               (unsigned int)info.le.interval_us, info.le.latency);
    rc = bt_conn_set_security(conn, BT_SECURITY_L2);
    if (rc) {
        printk("[BLE] security request failed=%d\n", rc);
        (void)bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
    }
}

static void disconnected(struct bt_conn *conn, uint8_t reason)
{
    struct bt_conn *old = NULL;
    k_spinlock_key_t key = k_spin_lock(&peer_lock);
    if (peer == conn) {
        old = peer;
        peer = NULL;
        atomic_clear(&secured);
        atomic_inc(&epoch);
    }
    k_spin_unlock(&peer_lock, key);
    if (old) {
        (void)bt_hids_disconnected(&hids, conn);
        bt_conn_unref(old);
    }
    printk("[BLE] disconnected=0x%02x; press SW3 to reconnect\n", reason);
}

static void security_changed(struct bt_conn *conn, bt_security_t level,
                             enum bt_security_err err)
{
    atomic_set(&secured, err == 0 && level >= BT_SECURITY_L2);
    atomic_inc(&epoch);
    printk("[BLE] security=%u err=%d\n", level, err);
    if (err || level < BT_SECURITY_L2)
        (void)bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
}

static void params_changed(struct bt_conn *conn, uint16_t interval,
                           uint16_t latency, uint16_t timeout)
{
    ARG_UNUSED(conn);
    printk("[BLE] interval_us=%u latency=%u timeout_ms=%u\n",
           (unsigned int)interval * 1250u, latency, (unsigned int)timeout * 10u);
}

BT_CONN_CB_DEFINE(ble_callbacks) = {
    .connected = connected,
    .disconnected = disconnected,
    .security_changed = security_changed,
    .le_param_updated = params_changed,
};

static void pairing_complete(struct bt_conn *conn, bool bonded)
{
    ARG_UNUSED(conn);
    printk("[BLE] pairing complete bonded=%u\n", (unsigned int)bonded);
}
static void pairing_failed(struct bt_conn *conn, enum bt_security_err reason)
{
    printk("[BLE] pairing failed=%d\n", reason);
    (void)bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
}
static struct bt_conn_auth_info_cb pairing_callbacks = {
    .pairing_complete = pairing_complete,
    .pairing_failed = pairing_failed,
};

static int start_adv(void)
{
    if (!atomic_cas(&advertising, 0, 1)) return 0;
    adv_deadline = k_uptime_get() + ADV_WINDOW_MS;
    int rc = bt_le_adv_start(BT_LE_ADV_PARAM(BT_LE_ADV_OPT_CONN,
                             BT_GAP_ADV_FAST_INT_MIN_2, BT_GAP_ADV_FAST_INT_MAX_2, NULL),
                             ad, ARRAY_SIZE(ad), sd, ARRAY_SIZE(sd));
    if (rc) atomic_clear(&advertising);
    printk("[BLE] manual 60s advertising rc=%d\n", rc);
    return rc;
}

static int read_buttons(void)
{
    unsigned int mask = 0;
    for (unsigned int i = 0; i < ARRAY_SIZE(buttons); ++i) {
        int v = gpio_pin_get_dt(&buttons[i]);
        if (v < 0) return v;
        if (v) mask |= BIT(i);
    }
    return (int)mask;
}

int main(void)
{
    printk("nRF54LM20A BLE HIDS DK lab v" NRF54LM20A_FW_VERSION "\n");
    int rc = nrf54lm20a_ble_selftest();
    if (rc) { printk("[BLE_REPORT_SELFTEST] FAIL line=%d\n", rc); return rc; }
    printk("[BLE_REPORT_SELFTEST] PASS (encoding only)\n");
    for (unsigned int i = 0; i < ARRAY_SIZE(buttons); ++i) {
        if (!gpio_is_ready_dt(&buttons[i])) return -ENODEV;
        rc = gpio_pin_configure_dt(&buttons[i], GPIO_INPUT);
        if (rc) return rc;
    }
    rc = bt_conn_auth_info_cb_register(&pairing_callbacks);
    if (rc) return rc;
    rc = hid_init();
    if (rc) return rc;
    rc = bt_enable(NULL);
    if (rc) return rc;
    rc = settings_load();
    if (rc) { printk("[BLE] settings load failed=%d; no advertising\n", rc); return rc; }
    printk("[BLE] initialized; release all buttons then press SW3 to advertise\n");
    printk("[BLE] SW0..2 = F13..F15; encrypted Just Works lab only\n");

    atomic_val_t seen = -1;
    int previous = -1, stable = 0, old_stable = 0;
    unsigned int samples = 0;
    bool released = false, armed = false, initial = true;
    uint8_t sent[NRF54LM20A_BLE_KBD_SIZE] = {0};
    int64_t last_error = -1000;
    for (;;) {
        int raw = read_buttons();
        old_stable = stable;
        if (raw < 0) {
            released = false;
            armed = false;
            stable = 0; previous = -1; samples = 0;
        } else {
            if (raw != previous) { previous = raw; samples = 1; }
            else if (samples < 3u) ++samples;
            if (samples == 3u) stable = raw;
            if (samples == 3u && raw == 0) released = true;
        }

        struct bt_conn *c = peer_get();
        if (!c && released && (stable & BIT(3)) && !(old_stable & BIT(3)))
            (void)start_adv();
        if (atomic_get(&advertising) && k_uptime_get() >= adv_deadline) {
            rc = bt_le_adv_stop();
            if (rc == 0 || rc == -EALREADY) {
                atomic_clear(&advertising);
                printk("[BLE] advertising window closed\n");
            }
        }

        atomic_val_t current = atomic_get(&epoch);
        if (current != seen) {
            seen = current;
            armed = false;
            initial = true;
        }
        if (c && atomic_get(&secured) && !atomic_get(&suspended) &&
            bt_conn_get_security(c) >= BT_SECURITY_L2) {
            if (!initial && raw == 0 && samples == 3u) armed = true;
            struct nrf54lm20a_key_state keys = {0};
            uint8_t desired[NRF54LM20A_BLE_KBD_SIZE];
            if (armed && !initial) {
                for (unsigned int i = 0; i < 3u; ++i) {
                    unsigned int u = 0x68u + i;
                    if (stable & BIT(i)) keys.bits[u / 32u] |= UINT32_C(1) << (u % 32u);
                }
            }
            rc = nrf54lm20a_ble_encode(&keys, desired);
            if (!rc && (initial || memcmp(sent, desired, sizeof(sent)) != 0)) {
                if (atomic_get(&epoch) == current) {
                    rc = atomic_get(&boot_mode) ?
                         bt_hids_boot_kb_inp_rep_send(&hids, c, desired, sizeof(desired), NULL) :
                         bt_hids_inp_rep_send(&hids, c, 0, desired, sizeof(desired), NULL);
                    if (!rc && atomic_get(&epoch) == current) {
                        memcpy(sent, desired, sizeof(sent));
                        if (initial) printk("[BLE] initial release queued; release buttons to arm\n");
                        initial = false;
                    } else if (rc && k_uptime_get() - last_error >= 1000) {
                        printk("[BLE] notify pending/failed=%d\n", rc);
                        last_error = k_uptime_get();
                    }
                }
            }
        }
        if (c) bt_conn_unref(c);
        k_sleep(K_MSEC(5));
    }
}
