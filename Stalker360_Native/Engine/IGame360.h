#pragma once

// ============================================================================
// IGame360.h — Universal Cross-Genre Game / Scene Interface for U2Ray Engine
// Target: Xbox 360 (C++98, zero-alloc main loop)
// ============================================================================

class IGame360
{
public:
    virtual ~IGame360() {}

    virtual bool        OnInit() = 0;
    virtual void        OnUpdate(float dt) = 0;
    virtual void        OnRender3D() = 0;
    virtual void        OnRenderHUD() = 0;
    virtual void        OnShutdown() = 0;
    virtual const char* GetName() const = 0;
};
