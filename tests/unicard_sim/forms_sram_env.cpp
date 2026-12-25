// forms.cpp and forms_ramdisks.cpp link setup_form.cpp, which links the
// SRAM card's rows (setup_page_sram.cpp): a card that knows the two
// built-in images and holds nothing - the rows' own checks (forms_sram.cpp)
// bring one that does.
#include "setup_page_sram.hpp"
#include <string.h>

namespace srpage {
uint32_t sr_image_bytes(const char* image) { return !strcmp(image, "@menu") ? 12042 : !strcmp(image, "@explorer") ? 23029 : 0; }
uint32_t sr_ram_held(const char*) { return 0; }
}
