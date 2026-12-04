/* LeppAmp.h  --  the LEPP amp (preamp, tone stack, power amp, cabinet, pedal board) behind a plain C interface.
 *
 * lepp_amp.dll is the front door: plain x64 code that checks the CPU once and loads the best build of the amp from its
 * own folder -- lepp_ampcore_avx2.dll (AVX2 + FMA: Intel 2013+, AMD 2015+, every Ryzen) or lepp_ampcore_x64.dll (any
 * 64-bit CPU, about 1.5x the CPU time). Nothing built for AVX2 runs on a CPU without it, so the host never crashes.
 * The pedals load the same way (lepp_pedals.dll), next to it.
 *
 * Settings are text, the amp's own preset keys: "amp_model=hi_gain;drive=8;aa_mode=1". Unknown keys are ignored.
 * Audio is stereo interleaved (L R L R ...), processed in place. lepp_amp_process never allocates, locks or waits.
 * No C++ exception crosses this line: a failure returns 0 / NULL.
 */
#ifndef LEPP_AMP_H
#define LEPP_AMP_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define LEPP_AMP_API_VERSION 1

#if defined(LEPP_AMP_EXPORTING) && defined(_WIN32)   /* the core and the front door define it; a host loads by name (GetProcAddress) */
#define LEPP_AMP_DECL __declspec(dllexport)
#else
#define LEPP_AMP_DECL
#endif

typedef struct LeppAmp LeppAmp;

typedef int32_t  (*LeppAmpVersionFn)(void);
typedef LeppAmp* (*LeppAmpCreateFn)(const char* settings, int32_t sampleRate);   /* NULL on failure */
typedef int32_t  (*LeppAmpApplyFn)(LeppAmp* a, const char* settings);            /* live: knobs while playing; 1 = ok */
typedef void     (*LeppAmpProcessFn)(LeppAmp* a, float* stereo, int32_t frames);
typedef void     (*LeppAmpResetFn)(LeppAmp* a);
typedef int32_t  (*LeppAmpSettingsFn)(LeppAmp* a, char* out, int32_t cap);       /* every knob as "k=v;..."; returns the length needed */
typedef void     (*LeppAmpDestroyFn)(LeppAmp* a);

/* Exported by both the front door and the cores: */
LEPP_AMP_DECL int32_t  lepp_amp_version(void);
LEPP_AMP_DECL LeppAmp* lepp_amp_create(const char* settings, int32_t sampleRate);
LEPP_AMP_DECL int32_t  lepp_amp_apply(LeppAmp* a, const char* settings);
LEPP_AMP_DECL void     lepp_amp_process(LeppAmp* a, float* stereo, int32_t frames);
LEPP_AMP_DECL void     lepp_amp_reset(LeppAmp* a);
LEPP_AMP_DECL int32_t  lepp_amp_settings(LeppAmp* a, char* out, int32_t cap);
LEPP_AMP_DECL void     lepp_amp_destroy(LeppAmp* a);
/* Front door only: which build runs here. 2 = AVX2 + FMA, 1 = plain x64, 0 = none could load. */
LEPP_AMP_DECL int32_t  lepp_amp_core(void);

#ifdef __cplusplus
}
#endif
#endif
