#pragma once

#include <xtl.h>

namespace Stream360
{
    bool Init();
    void TickAndCapture(IDirect3DDevice9* pDevice);
    void Shutdown();
}
