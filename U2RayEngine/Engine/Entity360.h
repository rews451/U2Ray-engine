#pragma once
#include <xtl.h>
#include <xboxmath.h>

namespace Entity360
{
    static const int MAX_ENTITIES = 256;

    enum ColliderType
    {
        COLLIDER_NONE   = 0,
        COLLIDER_AABB   = 1,
        COLLIDER_SPHERE = 2
    };

    struct Transform360
    {
        XMFLOAT3 position;
        XMFLOAT3 rotation;     // pitch, yaw, roll (radians)
        XMFLOAT3 scale;
        int      parentIndex;  // -1 for root
    };

    struct EntityRecord
    {
        int          id;
        char         name[32];
        bool         active;
        Transform360 transform;
        XMFLOAT4X4   worldMatrix;
        int          meshId;
        ColliderType colliderType;
        XMFLOAT3     colliderHalfExtents;
        FLOAT        colliderRadius;
    };

    void Init();
    void Clear();

    // Loads entities from game:\Data\scene.txt (silent fallback if missing)
    void LoadFromFile(const char* path = "game:\\Data\\scene.txt");

    int  CreateEntity(
        const char* name,
        const XMFLOAT3& pos,
        const XMFLOAT3& rot,
        const XMFLOAT3& scale,
        int parentIndex,
        int meshId,
        ColliderType colliderType);

    int                 GetCount();
    const EntityRecord* GetByIndex(int index);
    EntityRecord*       GetMutableByIndex(int index);
    int                 FindByName(const char* name);

    // Recomputes local -> world matrices for all active entities respecting parentIndex
    void UpdateWorldMatrices();
}
