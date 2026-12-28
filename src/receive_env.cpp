// The clock and the random numbers of receive.cpp
#include "receive.hpp"
#include "pico/stdlib.h"
#ifdef USE_PICO_W
#include "pico/rand.h"
#endif

uint32_t rx_ms(void) { return to_ms_since_boot(get_absolute_time()); }
uint32_t rx_random(void) {
#ifdef USE_PICO_W
    return get_rand_32();
#else
    return 0;
#endif
}
