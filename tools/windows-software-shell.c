// Ask the pinned Blood shell for its regular, redirected HWND path before it
// creates the window. DirectComposition opts out of the GDI redirection bitmap.
#define DCompositionCreateDevice bw_create_composition
#include "shell_win.c"
#undef DCompositionCreateDevice

STDAPI DCompositionCreateDevice(IUnknown *, REFIID, void **);
bool bw_use_d3d12(void);

STDAPI bw_create_composition(IUnknown *device, REFIID iid, void **out) {
    if (bw_use_d3d12()) return DCompositionCreateDevice(device, iid, out);
    *out = NULL;
    return E_NOTIMPL;
}
