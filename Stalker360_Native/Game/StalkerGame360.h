#pragma once
#include "Engine/IGame360.h"

// ============================================================================
// StalkerGame360.h — IGame360 Adapter for XenRay (S.T.A.L.K.E.R. Cordon slice)
// Static zero-alloc singleton instance.
// ============================================================================

class StalkerGame360 : public IGame360
{
public:
    StalkerGame360() {}
    static IGame360* GetInstance();

    virtual bool        OnInit();
    virtual void        OnUpdate(float dt);
    virtual void        OnRender3D();
    virtual void        OnRenderHUD();
    virtual void        OnShutdown();
    virtual const char* GetName() const;

private:
    StalkerGame360(const StalkerGame360&);
    StalkerGame360& operator=(const StalkerGame360&);
};
