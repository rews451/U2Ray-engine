#pragma once
#include <xtl.h>
#include <xboxmath.h>

// ============================================================================
// SceneFormat360.h — Lightweight Zero-Alloc Data-Driven Scene Parser (no STL)
// Supports:
//   SPAWN  <x> <y> <z> <yaw>
//   LIGHT  <x> <y> <z> <r> <g> <b> <intensity>
//   BOX    <id> <x> <y> <z> <sx> <sy> <sz> <r> <g> <b>
//   PICKUP <id> <type> <x> <y> <z>
// ============================================================================

namespace SceneFormat360
{
    static const int MAX_BOXES   = 64;
    static const int MAX_LIGHTS  = 16;
    static const int MAX_PICKUPS = 16;

    struct SpawnDef
    {
        bool     valid;
        XMFLOAT3 pos;
        FLOAT    yaw;
    };

    struct LightDef
    {
        XMFLOAT3 pos;
        XMFLOAT3 color;
        FLOAT    intensity;
    };

    struct BoxDef
    {
        int      id;
        XMFLOAT3 pos;
        XMFLOAT3 scale;
        XMFLOAT3 color;
    };

    struct PickupDef
    {
        int      id;
        char     type[16];
        XMFLOAT3 pos;
    };

    struct SceneDesc360
    {
        SpawnDef  spawn;
        int       lightCount;
        LightDef  lights[MAX_LIGHTS];
        int       boxCount;
        BoxDef    boxes[MAX_BOXES];
        int       pickupCount;
        PickupDef pickups[MAX_PICKUPS];
    };

    void Reset(SceneDesc360& outDesc);
    bool Load(const char* path, SceneDesc360& outDesc);
}
