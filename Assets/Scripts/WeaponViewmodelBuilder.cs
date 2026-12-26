// Unity 5.3 / 5.4 (C# 4.0) — Xbox 360 target (low-poly composite primitive AK-74 viewmodel)
// Builds a clean, detailed AK-74 / AKS-74U first-person weapon rig from optimized primitives:
// - Stamped steel receiver + dust cover + iron rear sight block
// - Ribbed wooden handguard (using Env_WeatheredWood)
// - Curved 30-round bakelite magazine (separate pivot for reload drop/insert animation)
// - Pistol grip, moving bolt carrier + charging handle, gas tube, barrel, hooded front sight, DTK muzzle brake
// - Pre-allocated 0.04s Muzzle Flash (Point Light + cross-shaped star sprite)

using UnityEngine;

namespace StalkerRemake
{
    public static class WeaponViewmodelBuilder
    {
        public struct WeaponRigParts
        {
            public GameObject root;
            public Transform muzzlePoint;
            public Transform boltCarrier;
            public Transform magazinePivot;
            public GameObject muzzleFlashCross;
            public Light muzzleFlashLight;
        }

        public static WeaponRigParts BuildAK74Viewmodel(
            Transform cameraParent,
            Material steelMat,
            Material darkMetalMat,
            Material woodMat,
            Material bakeliteMat,
            Material flashMat,
            int viewmodelLayer)
        {
            WeaponRigParts parts = new WeaponRigParts();

            GameObject root = new GameObject("AK74_Viewmodel");
            root.transform.SetParent(cameraParent, false);
            root.transform.localPosition = new Vector3(0.22f, -0.21f, 0.44f);
            root.transform.localRotation = Quaternion.Euler(0.0f, -1.5f, 0.0f);
            parts.root = root;

            // 1. Stamped Steel Receiver + Ribbed Dust Cover
            AddBox(root.transform, "Receiver_Main", new Vector3(0.0f, 0.0f, 0.0f), new Vector3(0.056f, 0.072f, 0.28f), steelMat, Vector3.zero);
            AddBox(root.transform, "DustCover_Top", new Vector3(0.0f, 0.044f, -0.01f), new Vector3(0.050f, 0.022f, 0.25f), darkMetalMat, Vector3.zero);
            AddBox(root.transform, "Buttstock_Stub", new Vector3(0.0f, -0.018f, -0.20f), new Vector3(0.042f, 0.088f, 0.16f), woodMat, new Vector3(6.0f, 0.0f, 0.0f));

            // 2. Moving Bolt Carrier + Charging Handle (kicks back on every shot)
            GameObject bolt = new GameObject("BoltCarrier");
            bolt.transform.SetParent(root.transform, false);
            bolt.transform.localPosition = new Vector3(0.024f, 0.022f, 0.03f);
            AddBox(bolt.transform, "BoltBody", Vector3.zero, new Vector3(0.014f, 0.024f, 0.11f), darkMetalMat, Vector3.zero);
            AddBox(bolt.transform, "ChargingHandle", new Vector3(0.022f, 0.0f, 0.03f), new Vector3(0.036f, 0.014f, 0.016f), steelMat, new Vector3(0.0f, 0.0f, 10.0f));
            parts.boltCarrier = bolt.transform;

            // 3. Iron Rear Sight Block + Leaf
            AddBox(root.transform, "RearSight_Block", new Vector3(0.0f, 0.058f, 0.115f), new Vector3(0.036f, 0.026f, 0.055f), darkMetalMat, Vector3.zero);
            AddBox(root.transform, "RearSight_LeftPost", new Vector3(-0.012f, 0.074f, 0.105f), new Vector3(0.008f, 0.012f, 0.022f), steelMat, Vector3.zero);
            AddBox(root.transform, "RearSight_RightPost", new Vector3(0.012f, 0.074f, 0.105f), new Vector3(0.008f, 0.012f, 0.022f), steelMat, Vector3.zero);

            // 4. Pistol Grip + Trigger Guard
            AddBox(root.transform, "PistolGrip", new Vector3(0.0f, -0.082f, -0.085f), new Vector3(0.036f, 0.115f, 0.044f), bakeliteMat, new Vector3(-22.0f, 0.0f, 0.0f));
            AddBox(root.transform, "TriggerGuard", new Vector3(0.0f, -0.052f, -0.025f), new Vector3(0.018f, 0.008f, 0.065f), darkMetalMat, Vector3.zero);

            // 5. Curved 30-Round Magazine (pivot for reload drop/insert animation)
            GameObject magPivot = new GameObject("MagazinePivot");
            magPivot.transform.SetParent(root.transform, false);
            magPivot.transform.localPosition = new Vector3(0.0f, -0.042f, 0.065f);
            AddBox(magPivot.transform, "Mag_Upper", new Vector3(0.0f, -0.062f, 0.012f), new Vector3(0.034f, 0.125f, 0.066f), bakeliteMat, new Vector3(14.0f, 0.0f, 0.0f));
            AddBox(magPivot.transform, "Mag_Lower", new Vector3(0.0f, -0.155f, 0.048f), new Vector3(0.033f, 0.115f, 0.064f), bakeliteMat, new Vector3(28.0f, 0.0f, 0.0f));
            parts.magazinePivot = magPivot.transform;

            // 6. Ribbed Wooden Handguard (lower + upper forend using weathered_wood)
            AddBox(root.transform, "Handguard_Lower", new Vector3(0.0f, -0.004f, 0.225f), new Vector3(0.052f, 0.048f, 0.185f), woodMat, Vector3.zero);
            AddBox(root.transform, "Handguard_Upper", new Vector3(0.0f, 0.034f, 0.215f), new Vector3(0.044f, 0.032f, 0.155f), woodMat, Vector3.zero);
            // Subtle handguard ribs
            for (int i = 0; i < 3; i++)
            {
                float rz = 0.17f + i * 0.05f;
                AddBox(root.transform, "Handguard_Rib_" + i, new Vector3(0.0f, -0.004f, rz), new Vector3(0.056f, 0.012f, 0.010f), woodMat, Vector3.zero);
            }

            // 7. Gas Tube + Gas Block
            AddCyl(root.transform, "GasTube", new Vector3(0.0f, 0.038f, 0.28f), new Vector3(0.020f, 0.11f, 0.020f), darkMetalMat, new Vector3(90.0f, 0.0f, 0.0f));
            AddBox(root.transform, "GasBlock", new Vector3(0.0f, 0.026f, 0.365f), new Vector3(0.028f, 0.044f, 0.034f), steelMat, new Vector3(18.0f, 0.0f, 0.0f));

            // 8. Barrel + Cleaning Rod + Hooded Front Sight + AK-74 DTK Muzzle Brake
            AddCyl(root.transform, "Barrel_Main", new Vector3(0.0f, 0.010f, 0.36f), new Vector3(0.020f, 0.19f, 0.020f), darkMetalMat, new Vector3(90.0f, 0.0f, 0.0f));
            AddCyl(root.transform, "CleaningRod", new Vector3(0.0f, -0.014f, 0.37f), new Vector3(0.007f, 0.14f, 0.007f), steelMat, new Vector3(90.0f, 0.0f, 0.0f));

            // Front sight base + protective side ears + post
            AddBox(root.transform, "FrontSight_Base", new Vector3(0.0f, 0.032f, 0.485f), new Vector3(0.024f, 0.042f, 0.028f), darkMetalMat, Vector3.zero);
            AddBox(root.transform, "FrontSight_EarL", new Vector3(-0.011f, 0.064f, 0.485f), new Vector3(0.004f, 0.028f, 0.014f), steelMat, Vector3.zero);
            AddBox(root.transform, "FrontSight_EarR", new Vector3(0.011f, 0.064f, 0.485f), new Vector3(0.004f, 0.028f, 0.014f), steelMat, Vector3.zero);
            AddBox(root.transform, "FrontSight_Post", new Vector3(0.0f, 0.060f, 0.485f), new Vector3(0.004f, 0.022f, 0.004f), steelMat, Vector3.zero);

            // AK-74 DTK-2 Muzzle Brake
            AddCyl(root.transform, "DTK_MuzzleBrake", new Vector3(0.0f, 0.010f, 0.56f), new Vector3(0.027f, 0.042f, 0.027f), steelMat, new Vector3(90.0f, 0.0f, 0.0f));

            // 9. Muzzle Point + Cross-Shaped Muzzle Flash Sprite + Flash Light (0.04s)
            GameObject muzzle = new GameObject("MuzzlePoint");
            muzzle.transform.SetParent(root.transform, false);
            muzzle.transform.localPosition = new Vector3(0.0f, 0.010f, 0.61f);
            parts.muzzlePoint = muzzle.transform;

            GameObject flashCross = new GameObject("MuzzleFlashCross");
            flashCross.transform.SetParent(muzzle.transform, false);
            flashCross.transform.localPosition = new Vector3(0.0f, 0.0f, 0.05f);
            AddBox(flashCross.transform, "FlashBlade_H", Vector3.zero, new Vector3(0.24f, 0.032f, 0.09f), flashMat, Vector3.zero);
            AddBox(flashCross.transform, "FlashBlade_V", Vector3.zero, new Vector3(0.032f, 0.24f, 0.09f), flashMat, Vector3.zero);
            AddBox(flashCross.transform, "FlashBlade_D1", Vector3.zero, new Vector3(0.18f, 0.024f, 0.06f), flashMat, new Vector3(0.0f, 0.0f, 45.0f));
            AddBox(flashCross.transform, "FlashBlade_D2", Vector3.zero, new Vector3(0.18f, 0.024f, 0.06f), flashMat, new Vector3(0.0f, 0.0f, -45.0f));
            flashCross.SetActive(false);
            parts.muzzleFlashCross = flashCross;

            GameObject lightObj = new GameObject("MuzzleFlashLight");
            lightObj.transform.SetParent(muzzle.transform, false);
            lightObj.transform.localPosition = new Vector3(0.0f, 0.02f, 0.08f);
            Light flashLight = lightObj.AddComponent<Light>();
            flashLight.type = LightType.Point;
            flashLight.range = 9.0f;
            flashLight.intensity = 4.2f;
            flashLight.color = new Color(1.0f, 0.72f, 0.28f);
            flashLight.enabled = false;
            parts.muzzleFlashLight = flashLight;

            // Put entire viewmodel on dedicated Viewmodel layer so depth-overlay camera prevents wall clipping
            if (viewmodelLayer >= 0 && viewmodelLayer <= 31)
            {
                SetLayerRecursive(root, viewmodelLayer);
            }

            return parts;
        }

        private static void AddBox(Transform parent, string name, Vector3 pos, Vector3 scale, Material mat, Vector3 euler)
        {
            GameObject go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name;
            Object.DestroyImmediate(go.GetComponent<Collider>());
            go.transform.SetParent(parent, false);
            go.transform.localPosition = pos;
            go.transform.localRotation = Quaternion.Euler(euler);
            go.transform.localScale = scale;
            if (mat != null)
            {
                go.GetComponent<Renderer>().sharedMaterial = mat;
            }
        }

        private static void AddCyl(Transform parent, string name, Vector3 pos, Vector3 scale, Material mat, Vector3 euler)
        {
            GameObject go = GameObject.CreatePrimitive(PrimitiveType.Cylinder);
            go.name = name;
            Object.DestroyImmediate(go.GetComponent<Collider>());
            go.transform.SetParent(parent, false);
            go.transform.localPosition = pos;
            go.transform.localRotation = Quaternion.Euler(euler);
            go.transform.localScale = scale;
            if (mat != null)
            {
                go.GetComponent<Renderer>().sharedMaterial = mat;
            }
        }

        private static void SetLayerRecursive(GameObject obj, int layer)
        {
            obj.layer = layer;
            Transform t = obj.transform;
            for (int i = 0; i < t.childCount; i++)
            {
                SetLayerRecursive(t.GetChild(i).gameObject, layer);
            }
        }
    }
}
