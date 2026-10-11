// MaxiFactory.cpp -- see MaxiFactory.h.
#include "MaxiFactory.h"
#include "MaxiEngine.h"

IMusicEngine* lepp_create_maxi_engine() {
    return new MaxiEngine();
}
