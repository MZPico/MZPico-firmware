// The SDK's firmware image as it is: what the packed upload must reproduce
#include <stddef.h>
#include <stdint.h>
#define CYW43_RESOURCE_ATTRIBUTE
#include "w43439A0_7_95_49_00_combined.h"
const unsigned char *ref_image = w43439A0_7_95_49_00_combined;
const size_t ref_image_len = sizeof(w43439A0_7_95_49_00_combined);
const size_t ref_fw_len = CYW43_WIFI_FW_LEN, ref_clm_len = CYW43_CLM_LEN;
