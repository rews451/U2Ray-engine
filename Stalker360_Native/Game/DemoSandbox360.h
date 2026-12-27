#pragma once
#include "Engine/IGame360.h"

// ============================================================================
// DemoSandbox360.h — Zero-STALKER-Dependency Cross-Genre Sandbox Game
// Proves U2Ray Engine runs standalone scenes independently of XenRay/Cordon.
// ============================================================================

class DemoSandbox360 : public IGame360
{
public:
    DemoSandbox360() {}
    static IGame360* GetInstance();

    virtual bool        OnInit();
    virtual void        OnUpdate(float dt);
    virtual void        OnRender3D();
    virtual void        OnRenderHUD();
    virtual void        OnShutdown();
    virtual const char* GetName() const;

    // Camera getters for DebugOverlay360
    static void GetCameraState(float& outX, float& outY, float& outZ, float& outYaw, float& outPitch);

private:
    DemoSandbox360(const DemoSandbox360&);
    DemoSandbox360& operator=(const DemoSandbox360&);
};
