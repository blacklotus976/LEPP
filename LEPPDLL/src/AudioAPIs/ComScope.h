// ComScope.h
// One BALANCED COM reference for as long as an audio backend holds COM
// objects (WASAPI clients, an ASIO driver). Construct it before creating any
// COM object, keep it as a member declared so it is destroyed after they are
// released: the thread's COM then cannot be torn down by ANOTHER backend's
// destruction while this one still holds a driver (the ASIO -> WASAPI swap
// crash, 0xC0000409, came from an unbalanced CoUninitialize).
//
// Works on either apartment: if the thread is already STA (e.g. OLE was
// initialised for VST3 hosting), joining that apartment still takes a
// reference, and only a reference actually taken is ever released.
// Must be destroyed on the thread that created it (backends are created and
// destroyed on the runtime's calling thread).
#pragma once
#include <objbase.h>

class ComScope {
public:
    // preferSTA: ASIO drivers register as "Apartment" COM objects with no
    // proxy/stub, so they only load on an STA thread. WASAPI works on either.
    explicit ComScope(bool preferSTA = false) {
        const DWORD first  = preferSTA ? COINIT_APARTMENTTHREADED : COINIT_MULTITHREADED;
        const DWORD second = preferSTA ? COINIT_MULTITHREADED : COINIT_APARTMENTTHREADED;
        HRESULT hr = CoInitializeEx(nullptr, first);
        m_sta = preferSTA;
        if (hr == RPC_E_CHANGED_MODE) { hr = CoInitializeEx(nullptr, second); m_sta = !preferSTA; }
        m_owned = SUCCEEDED(hr);   // S_OK and S_FALSE both need a matching CoUninitialize
    }
    bool isSTA() const { return m_sta; }
    ~ComScope() { if (m_owned) CoUninitialize(); }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
private:
    bool m_owned = false;
    bool m_sta = false;
};
