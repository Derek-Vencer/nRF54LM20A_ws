#include "wireless_channel_policy.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    /* All combinations: BLE failure cannot gate local RGB, but power and
     * either DFU lock always gate both. */
    for(unsigned i=0;i<16;++i){
        bool power=(i&1u)!=0,locked=(i&2u)!=0,owned=(i&4u)!=0,ble=(i&8u)!=0;
        bool local=wl_local_allowed(power,locked,owned);
        assert(local==(power&&!locked&&!owned));
        assert(wl_ble_allowed(local,ble)==(power&&!locked&&!owned&&ble));
    }
    struct wl_ch_policy p;wl_ch_init(&p);
    assert(wl_ch_edge(&p,0,2,3,true,0)==WL_CH_NONE);
    assert(!wl_ch_indicator_active(&p));
    assert(wl_ch_enable(&p,true)==WL_CH_NONE);
    assert(wl_ch_edge(&p,0,2,3,true,100)==WL_CH_NONE);
    assert(wl_ch_tick(&p,5099)==WL_CH_NONE);
    assert(wl_ch_tick(&p,5100)==WL_CH_PAIR);
    assert(p.selected==0&&p.led_r==2&&p.led_s==3);
    assert(wl_ch_led_on(&p,5100)&&!wl_ch_led_on(&p,5150)&&wl_ch_led_on(&p,5200));
    assert(wl_ch_edge(&p,0,2,3,false,5200)==WL_CH_NONE);
    assert(!wl_ch_pair_done(&p,1)&&wl_ch_pair_done(&p,0));
    assert(!wl_ch_indicator_active(&p));
    assert(wl_ch_edge(&p,3,9,1,true,6000)==WL_CH_NONE);
    assert(wl_ch_edge(&p,3,9,1,false,6200)==WL_CH_SELECT);
    assert(p.selected==3&&p.led_r==9&&p.led_s==1);
    for(unsigned i=0;i<6;++i)assert(wl_ch_led_on(&p,6200+i*150)==(i%2==0));
    assert(wl_ch_tick(&p,7100)==WL_CH_NONE&&!wl_ch_indicator_active(&p));
    assert(wl_ch_edge(&p,4,1,2,true,7200)==WL_CH_NONE);
    assert(wl_ch_tick(&p,12200)==WL_CH_RF_RESERVED);
    assert(p.selected==4&&p.indicator==WL_CH_FLASH_THREE);
    assert(wl_ch_edge(&p,4,1,2,false,12300)==WL_CH_NONE);
    assert(wl_ch_edge(&p,1,7,2,true,14000)==WL_CH_NONE);
    assert(wl_ch_edge(&p,1,7,2,false,19000)==WL_CH_PAIR);
    assert(wl_ch_tick(&p,78999)==WL_CH_NONE);
    assert(wl_ch_tick(&p,79000)==WL_CH_PAIR_TIMEOUT);
    assert(wl_ch_edge(&p,2,7,3,true,80000)==WL_CH_NONE);
    assert(wl_ch_enable(&p,false)==WL_CH_CANCEL);
    assert(wl_ch_tick(&p,90000)==WL_CH_NONE);
    assert(wl_ch_edge(&p,2,7,3,false,90001)==WL_CH_NONE);
    assert(!wl_ch_indicator_active(&p));
    /* Millisecond wrap: exact 5s boundary must remain correct. */
    assert(wl_ch_enable(&p,true)==WL_CH_NONE);
    assert(wl_ch_edge(&p,0,0,0,true,UINT32_MAX-99u)==WL_CH_NONE);
    assert(wl_ch_tick(&p,4899)==WL_CH_NONE);
    assert(wl_ch_tick(&p,4900)==WL_CH_PAIR);
    const unsigned int before[WL_CH_RF]={1,1,0,1};
    const unsigned int reset[WL_CH_RF]={1,0,0,1};
    const unsigned int wrong_reset[WL_CH_RF]={0,1,0,1};
    const unsigned int paired[WL_CH_RF]={1,1,0,1};
    const unsigned int wrong_pair[WL_CH_RF]={1,0,1,1};
    const unsigned int duplicate[WL_CH_RF]={1,2,0,1};
    assert(wl_ch_bond_scope_matches(before,reset,1,false));
    assert(!wl_ch_bond_scope_matches(before,wrong_reset,1,false));
    assert(wl_ch_bond_scope_matches(before,paired,1,true));
    assert(!wl_ch_bond_scope_matches(before,wrong_pair,1,true));
    assert(!wl_ch_bond_scope_matches(before,duplicate,1,true));
    assert(!wl_ch_bond_scope_matches(before,paired,WL_CH_RF,true));
    const unsigned int no_bonds[WL_CH_RF]={0,0,0,0};
    const unsigned int same_host_slots[WL_CH_RF]={1,1,0,0};
    const unsigned int bt2_only[WL_CH_RF]={0,1,0,0};
    assert(wl_ch_restore(1,same_host_slots)==1);
    assert(wl_ch_restore(0,same_host_slots)==0);
    assert(wl_ch_restore(0,bt2_only)==1);
    assert(wl_ch_restore(255,bt2_only)==1);
    assert(wl_ch_restore(255,no_bonds)==0);
    assert(wl_ch_restore(3,no_bonds)==0);
    for(unsigned mask=0;mask<16u;++mask){
        unsigned int slots[WL_CH_RF];
        uint8_t first=0;bool found=false;
        for(unsigned i=0;i<WL_CH_RF;++i){
            slots[i]=(mask>>i)&1u;
            if(slots[i]&&!found){first=(uint8_t)i;found=true;}
        }
        for(unsigned saved=0;saved<256u;++saved){
            uint8_t expected=(saved<WL_CH_RF&&slots[saved])?(uint8_t)saved:first;
            assert(wl_ch_restore((uint8_t)saved,slots)==expected);
        }
    }
    const uint32_t delays[]={1000,2000,4000,8000,16000,30000,30000};
    for(unsigned i=0;i<sizeof(delays)/sizeof(delays[0]);++i)
        assert(wl_ch_retry_ms(i)==delays[i]);
    assert(wl_ch_retry_ms(UINT32_MAX)==30000);
    /* Default ATT MTU permits 20 bytes, not a 29-byte NKRO report. */
    assert(!wl_ch_hid_fits(23,29,true));
    assert(!wl_ch_hid_fits(31,29,true));
    assert(wl_ch_hid_fits(32,29,true));
    assert(!wl_ch_hid_fits(247,29,false));
    assert(wl_ch_hid_fits(23,8,true));
    assert(!wl_ch_hid_fits(2,0,true));
    for(unsigned int i=0;i<5u;++i){
        assert(wl_ch_pair_establish_retry(true,true,i)==(i<3u));
        assert(!wl_ch_pair_establish_retry(false,true,i));
        assert(!wl_ch_pair_establish_retry(true,false,i));
    }
    assert(!wl_ch_handoff_ready(true,100,1000));
    assert(!wl_ch_handoff_ready(false,100,299));
    assert(wl_ch_handoff_ready(false,100,300));
    assert(wl_ch_handoff_ready(false,UINT32_MAX-99u,100));
    for(unsigned n=0;n<3u;++n){
        uint32_t delay=8000u<<n;
        assert(!wl_ch_adv_refresh_due(true,true,false,false,n,100,100+delay-1));
        assert(wl_ch_adv_refresh_due(true,true,false,false,n,100,100+delay)==(n<2u));
        assert(!wl_ch_adv_refresh_due(false,true,false,false,n,0,60000));
        assert(!wl_ch_adv_refresh_due(true,false,false,false,n,0,60000));
        assert(!wl_ch_adv_refresh_due(true,true,true,false,n,0,60000));
        assert(!wl_ch_adv_refresh_due(true,true,false,true,n,0,60000));
    }
    assert(wl_ch_adv_refresh_due(true,true,false,false,0,UINT32_MAX-99u,7900));
    puts("[WIRELESS_CHANNEL_POLICY_SELFTEST] PASS USB gate, physical remap, 5s hold, 50ms blink, 3 flashes, RF reserve, completion, timeout, wrap, scoped bond counts");
    return 0;
}
