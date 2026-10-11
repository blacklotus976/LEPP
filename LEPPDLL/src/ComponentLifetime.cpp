// ComponentLifetime.cpp -- see ComponentLifetime.h.
#include "ComponentLifetime.h"

std::recursive_mutex& leppComponentLifetimeMutex() {
    static std::recursive_mutex m;
    return m;
}

int lepp_screen_frame_try_begin(void) {
    return leppComponentLifetimeMutex().try_lock() ? 1 : 0;
}

void lepp_screen_frame_end(void) {
    leppComponentLifetimeMutex().unlock();
}
