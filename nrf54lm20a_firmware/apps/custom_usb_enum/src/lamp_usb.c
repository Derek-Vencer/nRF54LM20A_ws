#include "lamp_usb.h"
#include "lamp_array.h"
#include "rgb_fx_lab.h"
#include "debug_hid.h"
#include <string.h>
#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/usb/class/usbd_hid.h>
static struct lamp_array lamp;
static struct k_spinlock guard;
static bool ready,allowed;
static uint16_t anchors[LAMP_DIAG_POINTS];
static uint8_t inquiry_seen[RGB_PHYSICAL_COUNT];
static uint32_t attr_get,response_get,unique_get,multi_set,range_set,errors;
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
bool lamp_usb_snapshot(struct fx_image *image,uint32_t *seq)
{
    k_spinlock_key_t k=k_spin_lock(&guard);
    bool active=ready&&allowed&&lamp.host;
    if(active){*image=lamp.frame;*seq=lamp.frame_seq;}
    k_spin_unlock(&guard,k);return active;
}
/* Diagnostics read the immutable mapping; never log while holding the USB spinlock. */
void lamp_usb_diag_colors(const struct fx_image *image,uint32_t rgb[LAMP_DIAG_POINTS])
{
    for(unsigned i=0;i<LAMP_DIAG_POINTS;++i)rgb[i]=lamp_diag_rgb(&lamp,image,anchors[i]);
}
void lamp_usb_diag_info(bool map)
{
    uint32_t attr,response,unique,multi,range,err,seq;
    bool active,up,link;
    uint8_t queried[LAMP_DIAG_POINTS];
    k_spinlock_key_t k=k_spin_lock(&guard);
    attr=attr_get;response=response_get;unique=unique_get;
    multi=multi_set;range=range_set;err=errors;seq=lamp.frame_seq;
    up=ready;link=allowed;active=ready&&allowed&&lamp.host;
    for(unsigned i=0;i<LAMP_DIAG_POINTS;++i)queried[i]=inquiry_seen[anchors[i]];
    k_spin_unlock(&guard,k);
    nrf54lm20a_usb_debug_printf("[LAMP_ENUM] ready=%u link=%u host=%u attr=%u resp=%u unique=%u multi=%u range=%u err=%u seq=%u",
        (unsigned)up,(unsigned)link,(unsigned)active,attr,response,unique,multi,range,err,seq);
    if(!map)return;
    nrf54lm20a_usb_debug_printf("[LAMP_BOX] count=%u w=%u h=%u interval_us=%u",lamp.count,LAMP_WIDTH_UM,LAMP_HEIGHT_UM,LAMP_INTERVAL_US);
    for(unsigned i=0;i<LAMP_DIAG_POINTS;++i){
        struct lamp_position l=lamp.pos[anchors[i]];
        const struct rgb_physical_position *p=&rgb_physical_map[l.chip][l.group][l.sw];
        nrf54lm20a_usb_debug_printf("[LAMP_MAP] %c id=%u x_um=%u y_um=%u chip=%u group=%u sw=%u queried=%u",
            (int)(65u+i),anchors[i],(uint32_t)p->x*LAMP_WIDTH_UM/RGB_GLOBAL_X_MAX,
            (uint32_t)p->y*LAMP_HEIGHT_UM/RGB_GLOBAL_Y_MAX,l.chip,l.group,l.sw,queried[i]);
    }
}
static void iface(const struct device *d,bool up)
{
    ARG_UNUSED(d);
    k_spinlock_key_t k=k_spin_lock(&guard);
    ready=up;allowed=false;lamp_reset(&lamp);
    attr_get=response_get=unique_get=multi_set=range_set=errors=0;
    memset(inquiry_seen,0,sizeof(inquiry_seen));
    k_spin_unlock(&guard,k);rgb_fx_host_changed();
}
static int get(const struct device *d,uint8_t type,uint8_t id,uint16_t len,uint8_t *const buf)
{
    ARG_UNUSED(d);
    if(type!=HID_REPORT_TYPE_FEATURE)return -ENOTSUP;
    k_spinlock_key_t k=k_spin_lock(&guard);
    int rc=lamp_get(&lamp,id,len,buf);
    if(rc<0)++errors;
    else if(id==LAMP_ATTR)++attr_get;
    else if(id==LAMP_RESPONSE){
        ++response_get;
        unsigned index=(unsigned)buf[1]|((unsigned)buf[2]<<8);
        if(index<RGB_PHYSICAL_COUNT&&!inquiry_seen[index]){inquiry_seen[index]=1;++unique_get;}
    }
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
    if(rc<0)++errors;
    else if(was_host&&id==LAMP_MULTI)++multi_set;
    else if(was_host&&id==LAMP_RANGE)++range_set;
    bool changed=was_host!=lamp.host||seq!=lamp.frame_seq;
    k_spin_unlock(&guard,k);
    if(!rc&&changed)rgb_fx_host_changed();
    return rc;
}
static const struct hid_device_ops ops={.iface_ready=iface,.get_report=get,.set_report=set};
int lamp_usb_register(void)
{
    if(!device_is_ready(dev_lamp)||!lamp_init(&lamp)||!lamp_diag_anchors(&lamp,anchors))return -ENODEV;
    return hid_device_register(dev_lamp,lamp_descriptor,lamp_descriptor_size,&ops);
}
