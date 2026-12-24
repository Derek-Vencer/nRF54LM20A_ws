#include "raw_api.h"
#include <errno.h>
#include <string.h>
int raw_api_dispatch(struct km_state *k,const char *version,
                     const uint8_t *q,size_t len,uint8_t out[RAW_API_SIZE])
{
    if(!k||!version||!q||!out||len<2||len>RAW_API_SIZE||q[0]!=0xfa||
       k->profile>=KM_PROFILES)return -EINVAL;
    memset(out,0,RAW_API_SIZE);
    unsigned int p,l,r,s;
    switch(q[1]){
    case RAW_API_VERSION: {
        /* ASCII FW <version>, compatible with legacy Version parser. */
        size_t n=strlen(version);
        if(n>RAW_API_SIZE-4u)return -ERANGE;
        memcpy(out,"FW ",3);
        memcpy(out+3,version,n);
        return 1;
    }
    case RAW_API_PROFILE_SET:
        if(len<3||q[2]<1||q[2]>KM_PROFILES)return -ERANGE;
        /* Never remap a held action; physical release still uses its latch. */
        return km_select_profile(k,q[2]-1u);
    case RAW_API_PROFILE_GET:
        out[0]=(uint8_t)(k->profile+1u);
        out[1]=k->layers;
        out[2]=(k->layers&4u)?2u:(k->layers&2u)?1u:0u;
        out[3]='K';out[4]='M';out[5]=1; /* existing extension marker */
        out[6]='L';out[7]='Y';out[8]=1;out[9]=k->forced_layer;
        out[19]='C';out[20]='C';out[21]=1; /* existing brightness capability */
        out[22]='C';out[23]='M';out[24]=1; /* extended Consumer action table */
        out[25]='P';out[26]='C';out[27]=1; /* direct profile key actions */
        out[28]='S';out[29]='C';out[30]=1; /* SOCD group API */
        return 1;
    case RAW_API_LAYER_SET:
        if(len<3)return -EINVAL;
        return km_set_active_layer(k,q[2]);
    case RAW_API_LAYER_GET:
        out[0]=(k->layers&4u)?2u:(k->layers&2u)?1u:0u;
        out[1]=k->layers;
        out[2]=k->forced_layer;
        out[3]=(uint8_t)(k->profile+1u);
        out[4]='L';out[5]='Y';out[6]=1;
        return 1;
    case RAW_API_SOCD_GET:
    case RAW_API_SOCD_SET:
    case RAW_API_SOCD_CLEAR: {
        /* Reference GET/SET/CLEAR framing. Explicit application status:
         * 0=OK, 1=invalid, 2=overlap, 3=busy. */
        out[1]=q[1];out[2]=len>=3?q[2]:KM_SOCD_ALL;
        int rc=-EINVAL;
        if(len>=3){
            unsigned int g=q[2];
            if(q[1]==RAW_API_SOCD_GET&&g<KM_SOCD_GROUPS){
                memcpy(out+3,k->socd.groups[g],KM_SOCD_BYTES);
                out[12]=km_socd_state(k,g);rc=0;
            }else if(q[1]==RAW_API_SOCD_SET&&len>=12)rc=km_socd_set(k,g,q+3);
            else if(q[1]==RAW_API_SOCD_CLEAR)rc=km_socd_clear(k,g);
        }
        out[0]=rc==0?0u:rc==-EEXIST?2u:rc==-EBUSY?3u:1u;
        return 1;
    }
    case RAW_API_KEY_BATCH: {
        /* FA 71 P L count packed(R*8+S) ...; KB01 P L count 16-bit
         * ordered coordinate tag, then up to twelve BE16 actions. */
        if(len<5u||q[2]<1u||q[2]>KM_PROFILES||q[3]>=KM_LAYERS||
           !q[4]||q[4]>RAW_API_BATCH_MAX||len<5u+q[4])return -EINVAL;
        uint16_t tag=0;
        for(unsigned int i=0;i<q[4];++i){
            r=q[5u+i]/8u;s=q[5u+i]%8u;
            if(r>=NRF54LM20A_MATRIX_R||s>=NRF54LM20A_MATRIX_S)return -ERANGE;
            tag=(uint16_t)(tag*31u+q[5u+i]);
            km_action a=k->map[q[2]-1u][q[3]][s][r];
            out[8u+2u*i]=(uint8_t)(a>>8);out[9u+2u*i]=(uint8_t)a;
        }
        out[0]='K';out[1]='B';out[2]=1;out[3]=q[2];out[4]=q[3];out[5]=q[4];
        out[6]=(uint8_t)tag;out[7]=(uint8_t)(tag>>8);return 1;
    }
    case RAW_API_KEY_SET:
    case RAW_API_KEY_GET:
        if(len<(q[1]==RAW_API_KEY_SET?8u:6u))return -EINVAL;
        if(q[2]<1||q[2]>KM_PROFILES||q[3]>=KM_LAYERS||
           q[4]>=NRF54LM20A_MATRIX_R||q[5]>=NRF54LM20A_MATRIX_S)return -ERANGE;
        p=q[2]-1u;l=q[3];r=q[4];s=q[5];
        if(q[1]==RAW_API_KEY_SET)
            return km_set(k,p,l,s,r,(km_action)(((uint16_t)q[6]<<8)|q[7]));
        memcpy(out,q+2,4);
        km_action a=k->map[p][l][s][r];
        out[4]=(uint8_t)(a>>8);out[5]=(uint8_t)a;
        return 1;
    default:
        return -ENOTSUP;
    }
}

