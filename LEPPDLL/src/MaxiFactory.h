// MaxiFactory.h -- internal: the ONE place MaxiEngine is constructed (its
// template-heavy internals must not be instantiated in a second binary).
// Not exported: lepp.dll's only exports are the C API.
#pragma once
class IMusicEngine;
IMusicEngine* lepp_create_maxi_engine();
