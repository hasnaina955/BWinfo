// Both the DirectWrite rasterizer and D3D12 uploader must use the same atlas.
// The pinned Blood host uses normalized UVs and queries texture dimensions.
// 1024 preserves Windows' 256-byte row and 512-byte upload alignment and cuts
// each CPU, upload and GPU atlas to a quarter of its original capacity.
#include "ui_win.h"
#if UI_ATLAS_DIM != 2048u
#error Review the BWinfo atlas override before upgrading the Blood Windows host
#endif
#undef UI_ATLAS_DIM
#define UI_ATLAS_DIM 1024u
