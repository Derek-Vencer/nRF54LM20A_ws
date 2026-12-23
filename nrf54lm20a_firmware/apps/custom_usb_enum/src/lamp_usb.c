#include "lamp_usb.h"
#include "lamp_array.h"
#include "rgb_fx_lab.h"
#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/usb/class/usbd_hid.h>
static struct lamp_array lamp;
static struct k_spinlock guard;
static bool ready,allowed;
static const struct device *const dev_lamp=DEVICE_DT_GET(DT_NODELABEL(hid_lamp));
void lamp_usb_link(bool link)
{
    k_spinlock_key_t k=k_spin_lock(&guard);
    bool changed=allowed!=link;
    if(!link&&allowed)lamp_reset(&lamp);
    allowed=link;
    k_spin_unlock(&guard,k);
    if(changed)rgb_fx_host_changed();
}
bool lamp_usb_active(void)
{
    k_spinlock_key_t k=k_spin_lock(&guard);
    bool active=ready&&allowed&&lamp.host;
    k_spin_unlock(&guard,k);return active;
}
bool lamp_usb_snapshot(struct fx_image *image)
{
    k_spinlock_key_t k=k_spin_lock(&guard);
    bool active=ready&&allowed&&lamp.host;
    if(active)*image=lamp.frame;
    k_spin_unlock(&guard,k);return active;
}
static void iface(const struct device *d,bool up)
{
    ARG_UNUSED(d);
    k_spinlock_key_t k=k_spin_lock(&guard);
    ready=up;allowed=false;lamp_reset(&lamp);
    k_spin_unlock(&guard,k);rgb_fx_host_changed();
}
static int get(const struct device *d,uint8_t type,uint8_t id,uint16_t len,uint8_t *const buf)
{
    ARG_UNUSED(d);
    if(type!=HID_REPORT_TYPE_FEATURE)return -ENOTSUP;
    k_spinlock_key_t k=k_spin_lock(&guard);
    int rc=lamp_get(&lamp,id,len,buf);
    k_spin_unlock(&guard,k);return rc;
}
static int set(const struct device *d,uint8_t type,uint8_t id,uint16_t len,const uint8_t *const buf)
{
    ARG_UNUSED(d);
    if(type!=HID_REPORT_TYPE_FEATURE)return -ENOTSUP;
    k_spinlock_key_t k=k_spin_lock(&guard);
    /* Attribute enumeration is allowed independently of keyboard mode.
     * Reject lighting ownership/update outside a live keyboard session. */
    bool was_host=lamp.host;
    uint32_t seq=lamp.frame_seq;
    int rc=(id==LAMP_REQUEST||(ready&&allowed))?lamp_set(&lamp,id,len,buf):-EBUSY;
    bool changed=was_host!=lamp.host||seq!=lamp.frame_seq;
    k_spin_unlock(&guard,k);
    if(!rc&&changed)rgb_fx_host_changed();
    return rc;
}
static const struct hid_device_ops ops={.iface_ready=iface,.get_report=get,.set_report=set};
int lamp_usb_register(void)
{
    if(!device_is_ready(dev_lamp)||!lamp_init(&lamp))return -ENODEV;
    return hid_device_register(dev_lamp,lamp_descriptor,lamp_descriptor_size,&ops);
}
