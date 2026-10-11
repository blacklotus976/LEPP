#pragma once
#include "ITranslationLayer.h"

class NoneLayer : public ITranslationLayer {
public:
    void transform(InputEvent&) const override {}   // pass-through
    const char* name() const override { return "None"; }
};