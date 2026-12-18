#include "dfu_package.h"
#include <errno.h>
#include <string.h>
uint32_t kdf_le32(const uint8_t *p)
{
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
int kdf_manifest_parse(const uint8_t *p,size_t n,struct nrf54lm20a_dfu_image *out)
{
    if(!p||!out||n!=KDF_MANIFEST||memcmp(p,"KDF1",4))return -EINVAL;
    struct nrf54lm20a_dfu_image i={0};
    i.target=kdf_le32(p+4);i.size=kdf_le32(p+8);
    i.release=kdf_le32(p+12);i.security_counter=kdf_le32(p+16);
    memcpy(i.sha256,p+20,32);
    if(i.target!=KDF_TARGET||!i.size||i.size>KDF_CAPACITY||!i.release||
       i.security_counter!=i.release)return -ERANGE;
    *out=i;return 0;
}
int kdf_chunk_check(uint32_t size,uint32_t written,uint32_t offset,unsigned int n)
{
    if(!size||size>KDF_CAPACITY||written>size||offset!=written||
       offset%KDF_CHUNK||!n||n>KDF_CHUNK||n>size-written)return -ERANGE;
    if(n!=KDF_CHUNK&&n!=size-written)return -EINVAL;
    return 0;
}
