// src/tsf_impl.cpp
#include <stdio.h>
#include <string.h>
#include <math.h>

#define TSF_IMPLEMENTATION
#include "tsf.h"

// The bank and program number of preset index i (tsf keeps them private).
int tsf_preset_bank_program(const tsf* f, int i, int* bank, int* program) {
    if (!f || i < 0 || i >= f->presetNum) return 0;
    *bank = f->presets[i].bank; *program = f->presets[i].preset;
    return 1;
}
