#ifndef NRF54LM20A_DFU_PACKAGE_H
#define NRF54LM20A_DFU_PACKAGE_H
#include "dfu_policy.h"
#include <stddef.h>
#define KDF_TARGET UINT32_C(0x4c4d3230)
/* Earliest signed MCUboot DFU + KMP1/2/3 compatible release (0.2.5.14).
 * This is a format/compatibility floor, NOT a monotonic security counter. */
#ifdef NRF54LM20A_WIRELESS_DFU
#define KDF_MIN_RELEASE UINT32_C(0x00030001)
#else
#define KDF_MIN_RELEASE UINT32_C(0x0002050e)
#endif
#define KDF_FLAG_DOWNGRADE 64u
#define KDF_HEADER 52u
#define KDF_SIGNATURE 64u
#define KDF_MANIFEST (KDF_HEADER+KDF_SIGNATURE)
#define KDF_CHUNK 16u
#define KDF_CAPACITY (512u*1024u)
#define KDF_INFO 0xd0u
#define KDF_MANIFEST_PART 0xd1u
#define KDF_BEGIN 0xd2u
#define KDF_DATA 0xd3u
#define KDF_FINISH 0xd4u
#define KDF_TEST 0xd5u
#define KDF_ABORT 0xd6u
#define KDF_CONFIRM 0xd7u
#define KDF_REBOOT 0xd8u
uint32_t kdf_le32(const uint8_t *p);
int kdf_manifest_parse(const uint8_t *p,size_t n,struct nrf54lm20a_dfu_image *out);
/* Exactly sequential, aligned writes; final short chunk gets erased-value padding. */
int kdf_chunk_check(uint32_t size,uint32_t written,uint32_t offset,unsigned int n);
#endif
