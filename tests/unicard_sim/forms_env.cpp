// forms.cpp links setup_form.cpp, which links the RAM disks page
// (setup_page_ramdisks.cpp): a card that knows nothing - the page's own
// checks (forms_ramdisks.cpp) bring one that does.
#include "setup_page_ramdisks.hpp"

namespace rdpage {
uint32_t rd_ram_free(const char*, const char*, const char*) { return 0; }
int rd_stat(const char*, uint32_t* size) { *size = 0; return ST_MISSING; }
bool rd_vol_free_kb(const char*, uint32_t*) { return false; }
}
