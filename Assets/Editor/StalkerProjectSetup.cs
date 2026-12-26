// Unity 5.3 / 5.4 Editor automation for StalkerRemake (Xbox 360 / 720p / 512 MB RAM)
// Menu: StalkerRemake ->
//   1. Setup Xbox 360 Input & 720p Settings
//   2. Generate Cordon Test Scene (120x120m Cordon slice with Bumped Diffuse textures)
//   3. Optimize Textures (Pillow)
//   4. Build & Deploy to Xbox 360

using System.Diagnostics;
using System.IO;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace StalkerRemake.EditorTools
{
    public static class StalkerProjectSetup
    {
        private const string TestScenePath = "Assets/Scenes/Cordon_Test.unity";
        private const string EnvTexRoot = "Assets/Textures/Environment/";
        private const int ViewmodelLayer = 8;

        [MenuItem("StalkerRemake/1. Setup Xbox 360 Input & 720p Settings")]
        public static void SetupProjectSettings()
        {
            SetupInputAxes();
            EnsureTag("Bolt");
            EnsureLayer(ViewmodelLayer, "Viewmodel");

            // Target 720p (1280x720) & console-friendly defaults
            PlayerSettings.companyName = "StalkerRemakeTeam";
            PlayerSettings.productName = "StalkerRemake";
            PlayerSettings.defaultScreenWidth = 1280;
            PlayerSettings.defaultScreenHeight = 720;
            PlayerSettings.defaultIsFullScreen = false;
            PlayerSettings.runInBackground = true;

            AssetDatabase.SaveAssets();
            UnityEngine.Debug.Log("[StalkerRemake] Xbox 360 Input axes, 'Bolt' tag, and 720p settings configured.");
        }

        [MenuItem("StalkerRemake/2. Generate Cordon Test Scene")]
        public static void GenerateCordonTestScene()
        {
            SetupProjectSettings();
            ConfigureEnvironmentTextures();

            Scene scene = EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects, NewSceneMode.Single);

            // Disable Enlighten Realtime/Baked GI (saves RAM/CPU on Xbox 360 & allows headless batch builds)
            Lightmapping.realtimeGI = false;
            Lightmapping.bakedGI = false;
            Lightmapping.giWorkflowMode = Lightmapping.GIWorkflowMode.OnDemand;

            // Overcast Chornobyl Morning lighting: cool muted sky/sun contrasting with warm bunker & campfire lights
            Color fogTint = new Color(0.22f, 0.27f, 0.28f, 1.0f);
            RenderSettings.fog = true;
            RenderSettings.fogMode = FogMode.ExponentialSquared;
            RenderSettings.fogColor = fogTint;
            RenderSettings.fogDensity = 0.034f;
            RenderSettings.ambientMode = UnityEngine.Rendering.AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.16f, 0.21f, 0.24f, 1.0f);
            RenderSettings.skybox = CreateOrLoadOvercastSkybox(fogTint);

            Light sunLight = Object.FindObjectOfType<Light>();
            if (sunLight != null && sunLight.type == LightType.Directional)
            {
                sunLight.name = "Sun_OvercastMorningCordon";
                sunLight.color = new Color(0.62f, 0.72f, 0.80f);
                sunLight.intensity = 0.48f;
                sunLight.shadows = LightShadows.Hard;
                sunLight.transform.rotation = Quaternion.Euler(22.0f, -40.0f, 0.0f);
            }

            // Destroy default Main Camera (dedicated FPS rig created below)
            Camera defaultCam = Camera.main;
            if (defaultCam != null)
            {
                Object.DestroyImmediate(defaultCam.gameObject);
            }

            // Centralized procedural SoundManager (ambient wind + pooled 3D SFX)
            GameObject soundMgrObj = new GameObject("SoundManager");
            soundMgrObj.AddComponent<SoundManager>();

            // Xbox 360 friendly Bumped Diffuse materials (512x512 Albedo + Normal Map, mipmaps, DXT1)
            Material groundMat = CreateBumpedMaterial("Assets/Materials/Env_ZoneGround.mat", "zone_ground", new Vector2(24.0f, 24.0f), Color.white);
            Material moundMat = CreateBumpedMaterial("Assets/Materials/Env_EarthMound.mat", "zone_ground", new Vector2(3.0f, 3.0f), new Color(0.88f, 0.90f, 0.85f));
            Material roadMat = CreateBumpedMaterial("Assets/Materials/Env_RoadConcrete.mat", "cracked_concrete", new Vector2(2.0f, 18.0f), new Color(0.82f, 0.83f, 0.80f));
            Material concreteMat = CreateBumpedMaterial("Assets/Materials/Env_CrackedConcrete.mat", "cracked_concrete", new Vector2(2.0f, 2.0f), Color.white);
            Material brickMat = CreateBumpedMaterial("Assets/Materials/Env_BrickWall.mat", "brick_wall", new Vector2(2.0f, 1.5f), Color.white);
            Material metalMat = CreateBumpedMaterial("Assets/Materials/Env_RustyMetal.mat", "rusty_metal", new Vector2(2.0f, 2.0f), Color.white);
            Material woodMat = CreateBumpedMaterial("Assets/Materials/Env_WeatheredWood.mat", "weathered_wood", new Vector2(2.0f, 2.0f), Color.white);

            // Lightweight Diffuse accent materials
            Material weaponMat = CreateSimpleMaterial("Assets/Materials/Weapon_Metal.mat", new Color(0.18f, 0.19f, 0.20f));
            Material weaponDarkMat = CreateSimpleMaterial("Assets/Materials/Weapon_DarkMetal.mat", new Color(0.10f, 0.11f, 0.12f));
            Material bakeliteMat = CreateSimpleMaterial("Assets/Materials/Weapon_Bakelite.mat", new Color(0.46f, 0.21f, 0.10f));
            Material muzzleFlashMat = CreateEmissiveSimpleMaterial("Assets/Materials/Weapon_MuzzleFlash.mat", new Color(1.0f, 0.80f, 0.30f));
            Material boltMat = CreateSimpleMaterial("Assets/Materials/Bolt_Steel.mat", new Color(0.72f, 0.74f, 0.76f));
            Material emberMat = CreateEmissiveSimpleMaterial("Assets/Materials/Campfire_Embers.mat", new Color(1.0f, 0.42f, 0.08f));
            Material medusaMat = CreateEmissiveSimpleMaterial("Assets/Materials/Artifact_Medusa.mat", new Color(0.42f, 0.95f, 0.44f));
            Material wrenchedMat = CreateEmissiveSimpleMaterial("Assets/Materials/Artifact_Wrenched.mat", new Color(0.96f, 0.68f, 0.24f));
            Material dogMat = CreateSimpleMaterial("Assets/Materials/Mutant_BlindDog.mat", new Color(0.36f, 0.25f, 0.19f));
            Material medkitMat = CreateSimpleMaterial("Assets/Materials/Supply_Medkit_AI2.mat", new Color(0.90f, 0.32f, 0.14f));
            Material bandageMat = CreateSimpleMaterial("Assets/Materials/Supply_Bandage.mat", new Color(0.82f, 0.84f, 0.78f));
            Material antiradMat = CreateSimpleMaterial("Assets/Materials/Supply_Antirad.mat", new Color(0.24f, 0.60f, 0.84f));
            Material ammoMat = CreateSimpleMaterial("Assets/Materials/Supply_Ammo545.mat", new Color(0.25f, 0.35f, 0.20f));
            Material stripeRedMat = CreateSimpleMaterial("Assets/Materials/Barrier_Red.mat", new Color(0.68f, 0.16f, 0.14f));
            Material stripeWhiteMat = CreateSimpleMaterial("Assets/Materials/Barrier_White.mat", new Color(0.78f, 0.78f, 0.74f));
            Material barkMat = CreateSimpleMaterial("Assets/Materials/Tree_Bark.mat", new Color(0.24f, 0.19f, 0.14f));
            Material foliageMat = CreateSimpleMaterial("Assets/Materials/Tree_ZoneFoliage.mat", new Color(0.23f, 0.28f, 0.16f));
            Material bushMat = CreateSimpleMaterial("Assets/Materials/Bush_DryZone.mat", new Color(0.28f, 0.30f, 0.17f));
            Material banditCoatMat = CreateSimpleMaterial("Assets/Materials/Bandit_Coat.mat", new Color(0.14f, 0.14f, 0.16f));
            Material banditMaskMat = CreateSimpleMaterial("Assets/Materials/Bandit_Mask.mat", new Color(0.22f, 0.20f, 0.18f));

            // 1. Ground (120m x 120m) + Soviet slab road through Cordon
            GameObject ground = GameObject.CreatePrimitive(PrimitiveType.Plane);
            ground.name = "Cordon_Ground_120x120";
            ground.transform.position = Vector3.zero;
            ground.transform.localScale = new Vector3(12.0f, 1.0f, 12.0f);
            ground.isStatic = true;
            ground.GetComponent<Renderer>().sharedMaterial = groundMat;

            CreateStaticBox("Cordon_ConcreteRoad", new Vector3(5.0f, 0.03f, 12.0f), new Vector3(6.2f, 0.06f, 82.0f), roadMat);

            // 2. Player FPS rig (spawns facing the farmstead, bunker on left, road/KPP ahead)
            PlayerController360 pc = CreatePlayerRig(
                new Vector3(0.0f, 1.1f, -9.5f),
                weaponMat,
                weaponDarkMat,
                woodMat,
                bakeliteMat,
                muzzleFlashMat,
                boltMat,
                fogTint
            );

            // 3. Sidorovich-style Rookie Bunker with sloped ramp, blast door, Trader zone, and starting supplies
            BuildSidorovichBunker(new Vector3(-13.5f, 0.0f, -4.0f), pc, concreteMat, moundMat, metalMat, woodMat, ammoMat, medkitMat, bandageMat);

            // 4. Half-ruined brick & concrete Farmstead / ATP with rusted roof, glowing campfire & 2 bandits
            Transform[] atpCovers = BuildRuinedFarmstead(new Vector3(-3.0f, 0.0f, 7.5f), brickMat, concreteMat, metalMat, woodMat, emberMat, ammoMat, medkitMat, bandageMat);
            CreateBandit("Bandit_ATP_01", new Vector3(-0.2f, 0.95f, 12.8f), 195.0f, banditCoatMat, banditMaskMat, weaponMat, pc, atpCovers);
            CreateBandit("Bandit_ATP_02", new Vector3(3.4f, 0.95f, 9.6f), 220.0f, banditCoatMat, banditMaskMat, weaponMat, pc, atpCovers);

            // 5. Abandoned Checkpoint / KPP with FBS blocks, boom barrier, watchtower, targets & 2 bandits
            Transform[] kppCovers = BuildAbandonedCheckpoint(new Vector3(5.0f, 0.0f, 28.0f), concreteMat, woodMat, metalMat, stripeRedMat, stripeWhiteMat);
            CreateBandit("Bandit_KPP_01", new Vector3(3.4f, 0.95f, 29.8f), 185.0f, banditCoatMat, banditMaskMat, weaponMat, pc, kppCovers);
            CreateBandit("Bandit_KPP_02", new Vector3(8.5f, 0.95f, 30.8f), 170.0f, banditCoatMat, banditMaskMat, weaponMat, pc, kppCovers);

            // 6. Anomalous Hollow with rusted barrels, broken pipes, radiation, Springboards & Artifacts
            BuildAnomalousHollow(
                new Vector3(15.0f, 0.0f, 12.0f),
                new Vector3(-13.5f, 0.0f, 16.5f),
                concreteMat,
                metalMat,
                woodMat,
                medusaMat,
                wrenchedMat,
                antiradMat,
                ammoMat,
                medkitMat
            );

            // 7. Perimeter low-poly Zone trees & bushes (shared meshes, hides 120x120 map borders in fog)
            BuildPerimeterFoliage(barkMat, foliageMat, bushMat);

            // 8. Three Blind Dogs patrolling open Cordon outskirts
            CreateBlindDog("BlindDog_01", new Vector3(15.0f, 0.55f, 25.0f), dogMat, pc);
            CreateBlindDog("BlindDog_02", new Vector3(-15.0f, 0.55f, 24.5f), dogMat, pc);
            CreateBlindDog("BlindDog_03", new Vector3(5.5f, 0.55f, 41.0f), dogMat, pc);

            Directory.CreateDirectory(Path.GetDirectoryName(TestScenePath));
            EditorSceneManager.SaveScene(scene, TestScenePath);

            EditorBuildSettings.scenes = new EditorBuildSettingsScene[]
            {
                new EditorBuildSettingsScene(TestScenePath, true)
            };

            AssetDatabase.SaveAssets();
            UnityEngine.Debug.Log("[StalkerRemake] Generated full 120x120 Cordon scene: " + TestScenePath);
        }

        [MenuItem("StalkerRemake/3. Optimize Textures (Pillow)")]
        public static void RunTextureOptimizer()
        {
            RunPythonScript("Scripts/optimize_textures.py", "");
        }

        [MenuItem("StalkerRemake/4. Build & Deploy to Xbox 360")]
        public static void BuildAndDeployXbox360()
        {
            string projectRoot = Path.GetFullPath(Path.Combine(Application.dataPath, ".."));
            string[] scenes = new string[] { TestScenePath };

            if (!File.Exists(Path.Combine(projectRoot, TestScenePath)))
            {
                GenerateCordonTestScene();
            }

            string peRoot = Path.Combine(EditorApplication.applicationContentsPath, "PlaybackEngines");
            bool hasXbox360Support = Directory.Exists(Path.Combine(peRoot, "XenonPlayer"))
                || Directory.Exists(Path.Combine(peRoot, "Xbox360Player"))
                || Directory.Exists(Path.Combine(peRoot, "xbox360player"));

            if (hasXbox360Support)
            {
                string buildDir = Path.Combine(projectRoot, "Build");
                Directory.CreateDirectory(buildDir);

                UnityEngine.Debug.Log("[StalkerRemake] Building Xbox 360 target -> " + buildDir);
                string err = BuildPipeline.BuildPlayer(scenes, buildDir, BuildTarget.XBOX360, BuildOptions.None);
                if (!string.IsNullOrEmpty(err))
                {
                    UnityEngine.Debug.LogError("[StalkerRemake] Xbox 360 build failed: " + err);
                    return;
                }

                UnityEngine.Debug.Log("[StalkerRemake] Xbox 360 build succeeded in: " + buildDir);
            }
            else
            {
                string pcDir = Path.Combine(projectRoot, "Build_PC");
                Directory.CreateDirectory(pcDir);
                string exePath = Path.Combine(pcDir, "StalkerRemake_720p.exe");

                UnityEngine.Debug.LogWarning(
                    "[StalkerRemake] Xbox 360 Build Support module is not installed in this Unity Editor. " +
                    "Building 720p Windows PC prototype instead -> " + exePath
                );

                string err = BuildPipeline.BuildPlayer(scenes, exePath, BuildTarget.StandaloneWindows64, BuildOptions.None);
                if (!string.IsNullOrEmpty(err))
                {
                    UnityEngine.Debug.LogError("[StalkerRemake] PC prototype build failed: " + err);
                }
                else
                {
                    UnityEngine.Debug.Log("[StalkerRemake] PC prototype build finished: " + exePath);
                }
            }
        }

        private static PlayerController360 CreatePlayerRig(
            Vector3 spawnPos,
            Material weaponSteelMat,
            Material weaponDarkMat,
            Material weaponWoodMat,
            Material weaponBakeliteMat,
            Material muzzleFlashMat,
            Material boltMat,
            Color fogTint)
        {
            GameObject playerObj = new GameObject("Player_Stalker");
            playerObj.transform.position = spawnPos;
            CharacterController cc = playerObj.AddComponent<CharacterController>();
            cc.height = 1.8f;
            cc.radius = 0.35f;
            cc.center = new Vector3(0.0f, 0.9f, 0.0f);

            PlayerController360 pc = playerObj.AddComponent<PlayerController360>();

            GameObject pivotObj = new GameObject("CameraPivot");
            pivotObj.transform.SetParent(playerObj.transform, false);
            pivotObj.transform.localPosition = new Vector3(0.0f, 1.62f, 0.0f);

            GameObject camObj = new GameObject("Main Camera");
            camObj.tag = "MainCamera";
            camObj.transform.SetParent(pivotObj.transform, false);
            Camera cam = camObj.AddComponent<Camera>();
            cam.fieldOfView = 65.0f;
            cam.nearClipPlane = 0.06f;
            // Tight far clip behind dense 45-65m fog wall to save Xbox 360 GPU fill/vertex cost
            cam.farClipPlane = 72.0f;
            cam.clearFlags = CameraClearFlags.Skybox;
            cam.backgroundColor = fogTint;
            cam.cullingMask = ~(1 << ViewmodelLayer);
            cam.depth = 0;
            camObj.AddComponent<AudioListener>();

            // Dedicated Viewmodel Depth-Overlay Camera so AK-74 never clips into walls up close
            GameObject vmCamObj = new GameObject("WeaponViewmodelCamera");
            vmCamObj.transform.SetParent(camObj.transform, false);
            Camera vmCam = vmCamObj.AddComponent<Camera>();
            vmCam.fieldOfView = 58.0f;
            vmCam.nearClipPlane = 0.01f;
            vmCam.farClipPlane = 3.0f;
            vmCam.clearFlags = CameraClearFlags.Depth;
            vmCam.cullingMask = (1 << ViewmodelLayer);
            vmCam.depth = 1;

            // Flashlight (X button / F)
            GameObject lightObj = new GameObject("Flashlight");
            lightObj.transform.SetParent(camObj.transform, false);
            lightObj.transform.localPosition = new Vector3(0.18f, -0.12f, 0.25f);
            Light spot = lightObj.AddComponent<Light>();
            spot.type = LightType.Spot;
            spot.range = 34.0f;
            spot.spotAngle = 48.0f;
            spot.intensity = 2.6f;
            spot.color = new Color(1.0f, 0.95f, 0.84f);
            spot.enabled = false;

            pc.cameraPivot = pivotObj.transform;
            pc.cameraTransform = camObj.transform;
            pc.flashlight = spot;

            // Detailed composite AK-74 Viewmodel + BallisticsWeapon
            WeaponViewmodelBuilder.WeaponRigParts akRig = WeaponViewmodelBuilder.BuildAK74Viewmodel(
                camObj.transform,
                weaponSteelMat,
                weaponDarkMat,
                weaponWoodMat,
                weaponBakeliteMat,
                muzzleFlashMat,
                ViewmodelLayer
            );

            BallisticsWeapon weapon = akRig.root.AddComponent<BallisticsWeapon>();
            weapon.playerController = pc;
            weapon.mainCamera = cam;
            weapon.viewmodelCamera = vmCam;
            weapon.muzzlePoint = akRig.muzzlePoint;
            weapon.weaponViewmodel = akRig.root.transform;
            weapon.boltCarrier = akRig.boltCarrier;
            weapon.magazinePivot = akRig.magazinePivot;
            weapon.muzzleFlashCross = akRig.muzzleFlashCross;
            weapon.muzzleFlashLight = akRig.muzzleFlashLight;

            pc.equippedWeapon = weapon;

            BoltThrower boltThrower = playerObj.AddComponent<BoltThrower>();
            boltThrower.throwOrigin = camObj.transform;
            boltThrower.boltMaterial = boltMat;

            PlayerStatus status = playerObj.AddComponent<PlayerStatus>();
            InventorySystem inv = playerObj.AddComponent<InventorySystem>();
            StalkerHUD hud = playerObj.AddComponent<StalkerHUD>();
            SaveSystem saveSys = playerObj.AddComponent<SaveSystem>();
            SettingsMenu settingsMenu = playerObj.AddComponent<SettingsMenu>();

            inv.playerStatus = status;
            inv.weapon = weapon;
            inv.hud = hud;

            hud.player = pc;
            hud.playerStatus = status;
            hud.inventory = inv;
            hud.weapon = weapon;

            saveSys.playerController = pc;
            saveSys.playerStatus = status;
            saveSys.inventory = inv;
            saveSys.weapon = weapon;
            saveSys.hud = hud;

            settingsMenu.playerController = pc;
            settingsMenu.hud = hud;

            // Lightweight floating Zone dust/ash particles around the player (max 50 particles for Xbox 360)
            GameObject dustObj = new GameObject("ZoneDustAsh");
            dustObj.transform.SetParent(playerObj.transform, false);
            dustObj.transform.localPosition = new Vector3(0.0f, 2.2f, 0.0f);
            ParticleSystem dustPs = dustObj.AddComponent<ParticleSystem>();
            dustPs.startLifetime = 6.5f;
            dustPs.startSpeed = 0.35f;
            dustPs.startSize = 0.065f;
            dustPs.startColor = new Color(0.76f, 0.80f, 0.74f, 0.34f);
            dustPs.maxParticles = 50;
            dustPs.gravityModifier = 0.015f;
            dustPs.simulationSpace = ParticleSystemSimulationSpace.World;
            ParticleSystem.ShapeModule dustShape = dustPs.shape;
            dustShape.enabled = true;
            dustShape.shapeType = ParticleSystemShapeType.Box;
            dustShape.box = new Vector3(14.0f, 4.5f, 14.0f);

            return pc;
        }

        private static void BuildSidorovichBunker(
            Vector3 origin,
            PlayerController360 player,
            Material concreteMat,
            Material moundMat,
            Material metalMat,
            Material woodMat,
            Material ammoMat,
            Material medkitMat,
            Material bandageMat)
        {
            GameObject root = new GameObject("Bunker_Sidorovich");
            root.transform.position = origin;

            // Main concrete bunker block & earthen cover mound
            CreateChildBox(root, "Bunker_Core", new Vector3(0.0f, 1.35f, 0.0f), new Vector3(7.5f, 2.7f, 6.5f), concreteMat);
            CreateChildBox(root, "Bunker_EarthTop", new Vector3(-0.3f, 2.85f, 0.0f), new Vector3(8.4f, 0.75f, 7.6f), moundMat);
            CreateChildBox(root, "Bunker_SideBermL", new Vector3(-4.2f, 1.1f, 0.0f), new Vector3(1.8f, 2.2f, 7.2f), moundMat, new Vector3(0.0f, 0.0f, 22.0f));
            CreateChildBox(root, "Bunker_SideBermBack", new Vector3(0.0f, 1.1f, -3.7f), new Vector3(8.2f, 2.2f, 1.8f), moundMat, new Vector3(-22.0f, 0.0f, 0.0f));

            // Concrete entry corridor + sloped ramp on the east side facing the camp
            CreateChildBox(root, "Entry_WallNorth", new Vector3(5.4f, 1.2f, 1.45f), new Vector3(3.6f, 2.4f, 0.45f), concreteMat);
            CreateChildBox(root, "Entry_WallSouth", new Vector3(5.4f, 1.2f, -1.45f), new Vector3(3.6f, 2.4f, 0.45f), concreteMat);
            CreateChildBox(root, "Entry_Roof", new Vector3(5.2f, 2.55f, 0.0f), new Vector3(3.8f, 0.35f, 3.35f), concreteMat);
            CreateChildBox(root, "Entry_Ramp", new Vector3(5.8f, 0.12f, 0.0f), new Vector3(4.2f, 0.16f, 2.4f), concreteMat, new Vector3(0.0f, 0.0f, -6.0f));

            // Heavy steel blast door ("Гермодверь") + locking wheel
            CreateChildBox(root, "Metal_BlastDoor", new Vector3(3.85f, 1.15f, 0.0f), new Vector3(0.24f, 2.15f, 1.65f), metalMat);
            GameObject wheel = GameObject.CreatePrimitive(PrimitiveType.Cylinder);
            wheel.name = "Metal_DoorWheel";
            wheel.transform.SetParent(root.transform, false);
            wheel.transform.localPosition = new Vector3(4.05f, 1.15f, -0.35f);
            wheel.transform.localRotation = Quaternion.Euler(0.0f, 0.0f, 90.0f);
            wheel.transform.localScale = new Vector3(0.42f, 0.05f, 0.42f);
            wheel.isStatic = true;
            wheel.GetComponent<Renderer>().sharedMaterial = metalMat;

            // Strong warm amber bunker doorway bulb (contrasts with cold overcast morning)
            GameObject lamp = new GameObject("Bunker_EntryLight");
            lamp.transform.SetParent(root.transform, false);
            lamp.transform.localPosition = new Vector3(5.1f, 2.15f, 0.0f);
            Light l = lamp.AddComponent<Light>();
            l.type = LightType.Point;
            l.range = 10.5f;
            l.intensity = 2.8f;
            l.color = new Color(1.0f, 0.62f, 0.22f);

            // Interactive Trader zone right in front of the blast door
            GameObject traderZone = new GameObject("Trader_SidorovichZone");
            traderZone.transform.SetParent(root.transform, false);
            traderZone.transform.localPosition = new Vector3(5.1f, 0.9f, 0.0f);
            TraderBunker trader = traderZone.AddComponent<TraderBunker>();
            if (player != null)
            {
                trader.playerTransform = player.transform;
                trader.inventory = player.GetComponent<InventorySystem>();
                trader.weapon = player.GetComponentInChildren<BallisticsWeapon>();
            }

            // Wooden pallet & starting supply stash outside the bunker entrance
            CreateChildBox(root, "SupplyPallet", new Vector3(7.5f, 0.08f, -2.2f), new Vector3(1.8f, 0.16f, 1.3f), woodMat);
            CreatePickup("Supply_Bunker_Ammo", PickupItem.PickupKind.Ammo545, "5.45x39 Ammo", 30,
                origin + new Vector3(7.2f, 0.29f, -2.0f), new Vector3(0.45f, 0.26f, 0.30f), ammoMat);
            CreatePickup("Supply_Bunker_Medkit", PickupItem.PickupKind.Medkit, "Medkit AI-2", 1,
                origin + new Vector3(7.9f, 0.22f, -2.4f), new Vector3(0.24f, 0.12f, 0.20f), medkitMat);
            CreatePickup("Supply_Bunker_Bandage", PickupItem.PickupKind.Bandage, "Bandage", 2,
                origin + new Vector3(7.5f, 0.21f, -1.75f), new Vector3(0.20f, 0.10f, 0.16f), bandageMat);
        }

        private static Transform[] BuildRuinedFarmstead(
            Vector3 origin,
            Material brickMat,
            Material concreteMat,
            Material metalMat,
            Material woodMat,
            Material emberMat,
            Material ammoMat,
            Material medkitMat,
            Material bandageMat)
        {
            GameObject root = new GameObject("Farmstead_ATP");
            root.transform.position = origin;

            // Concrete floor slab
            CreateChildBox(root, "Floor_Slab", new Vector3(0.0f, 0.06f, 0.0f), new Vector3(10.0f, 0.12f, 8.6f), concreteMat);

            // Corner concrete support columns
            CreateChildBox(root, "Pillar_SW", new Vector3(-4.8f, 1.85f, -4.1f), new Vector3(0.55f, 3.7f, 0.55f), concreteMat);
            CreateChildBox(root, "Pillar_SE", new Vector3( 4.8f, 1.85f, -4.1f), new Vector3(0.55f, 3.7f, 0.55f), concreteMat);
            CreateChildBox(root, "Pillar_NW", new Vector3(-4.8f, 1.85f,  4.1f), new Vector3(0.55f, 3.7f, 0.55f), concreteMat);
            CreateChildBox(root, "Pillar_NE", new Vector3( 4.8f, 1.25f,  4.1f), new Vector3(0.55f, 2.5f, 0.55f), concreteMat);

            // South brick wall with wide entry doorway facing player
            CreateChildBox(root, "Wall_SouthLeft", new Vector3(-2.85f, 1.75f, -4.1f), new Vector3(3.4f, 3.5f, 0.36f), brickMat);
            CreateChildBox(root, "Wall_SouthRight", new Vector3(2.85f, 1.75f, -4.1f), new Vector3(3.4f, 3.5f, 0.36f), brickMat);
            CreateChildBox(root, "Wall_SouthLintel", new Vector3(0.0f, 3.05f, -4.1f), new Vector3(2.4f, 0.9f, 0.38f), concreteMat);

            // West brick wall with broken window opening
            CreateChildBox(root, "Wall_WestBase", new Vector3(-4.8f, 0.65f, 0.0f), new Vector3(0.36f, 1.3f, 7.8f), brickMat);
            CreateChildBox(root, "Wall_WestNorth", new Vector3(-4.8f, 2.4f, 2.5f), new Vector3(0.36f, 2.2f, 2.8f), brickMat);
            CreateChildBox(root, "Wall_WestSouth", new Vector3(-4.8f, 2.4f, -2.5f), new Vector3(0.36f, 2.2f, 2.8f), brickMat);
            CreateChildBox(root, "Wall_WestTop", new Vector3(-4.8f, 3.25f, 0.0f), new Vector3(0.36f, 0.55f, 2.3f), brickMat);

            // East brick wall (partially breached doorway toward anomalous hollow)
            CreateChildBox(root, "Wall_EastSouth", new Vector3(4.8f, 1.75f, -2.2f), new Vector3(0.36f, 3.5f, 3.4f), brickMat);
            CreateChildBox(root, "Wall_EastNorthRuined", new Vector3(4.8f, 0.95f, 2.6f), new Vector3(0.36f, 1.9f, 2.6f), brickMat);

            // North brick wall (half-collapsed toward checkpoint)
            CreateChildBox(root, "Wall_NorthLeft", new Vector3(-2.4f, 1.75f, 4.1f), new Vector3(4.4f, 3.5f, 0.36f), brickMat);
            CreateChildBox(root, "Wall_NorthRuined", new Vector3(2.4f, 0.85f, 4.1f), new Vector3(4.4f, 1.7f, 0.36f), brickMat);

            // Wooden rafters + partially intact corrugated rusty iron roof
            CreateChildBox(root, "Beam_01", new Vector3(-2.3f, 3.62f, 0.0f), new Vector3(0.24f, 0.24f, 8.6f), woodMat);
            CreateChildBox(root, "Beam_02", new Vector3( 1.2f, 3.52f, -1.0f), new Vector3(0.24f, 0.24f, 6.4f), woodMat);
            CreateChildBox(root, "Metal_RoofWest", new Vector3(-2.3f, 3.88f, 0.0f), new Vector3(5.6f, 0.14f, 9.2f), metalMat, new Vector3(0.0f, 0.0f, 8.0f));
            CreateChildBox(root, "Metal_RoofEastPartial", new Vector3(2.4f, 3.62f, -2.1f), new Vector3(5.2f, 0.14f, 4.6f), metalMat, new Vector3(0.0f, 0.0f, -9.0f));

            // Interior wooden crates & cover
            CreateChildBox(root, "WoodCrate_Inside1", new Vector3(-3.3f, 0.52f, 2.4f), new Vector3(1.1f, 0.9f, 1.1f), woodMat);
            CreateChildBox(root, "WoodCrate_Inside2", new Vector3(-2.1f, 0.42f, 2.6f), new Vector3(0.85f, 0.7f, 0.85f), woodMat, new Vector3(0.0f, 22.0f, 0.0f));

            // Warm flickering Stalker campfire INSIDE the ruined farmstead
            CreateCampfire("Campfire_Cordon", origin + new Vector3(-0.6f, 0.10f, -0.3f), woodMat, emberMat, concreteMat);

            // Supplies near the campfire
            CreatePickup("Supply_Camp_Ammo545", PickupItem.PickupKind.Ammo545, "5.45x39 Ammo", 30,
                origin + new Vector3(-2.2f, 0.26f, -1.6f), new Vector3(0.45f, 0.26f, 0.30f), ammoMat);
            CreatePickup("Supply_Camp_Medkit", PickupItem.PickupKind.Medkit, "Medkit AI-2", 1,
                origin + new Vector3(-3.3f, 1.03f, 2.4f), new Vector3(0.24f, 0.12f, 0.20f), medkitMat);
            CreatePickup("Supply_Camp_Bandage", PickupItem.PickupKind.Bandage, "Bandage", 2,
                origin + new Vector3(-2.1f, 0.82f, 2.6f), new Vector3(0.20f, 0.10f, 0.16f), bandageMat);

            // Cover anchors for ATP bandits
            return new Transform[]
            {
                CreateCoverAnchor(root, "Cover_ATP_NorthWall", new Vector3(-2.0f, 0.0f, 5.2f)),
                CreateCoverAnchor(root, "Cover_ATP_EastWall", new Vector3(5.8f, 0.0f, 1.8f)),
                CreateCoverAnchor(root, "Cover_ATP_NorthEast", new Vector3(3.2f, 0.0f, 5.2f))
            };
        }

        private static Transform[] BuildAbandonedCheckpoint(
            Vector3 origin,
            Material concreteMat,
            Material woodMat,
            Material metalMat,
            Material stripeRedMat,
            Material stripeWhiteMat)
        {
            GameObject root = new GameObject("Checkpoint_KPP");
            root.transform.position = origin;

            // Staggered FBS concrete roadblocks (chicane barricade)
            CreateChildBox(root, "FBS_Block_01", new Vector3(-2.0f, 0.55f, -3.5f), new Vector3(2.8f, 1.1f, 0.75f), concreteMat, new Vector3(0.0f, 8.0f, 0.0f));
            CreateChildBox(root, "FBS_Block_02", new Vector3( 2.2f, 0.55f, -1.2f), new Vector3(2.8f, 1.1f, 0.75f), concreteMat, new Vector3(0.0f, -12.0f, 0.0f));
            CreateChildBox(root, "FBS_Block_03", new Vector3(-1.8f, 0.55f,  2.8f), new Vector3(2.8f, 1.1f, 0.75f), concreteMat);
            CreateChildBox(root, "FBS_Block_04", new Vector3( 4.2f, 0.55f,  2.6f), new Vector3(2.6f, 1.1f, 0.75f), concreteMat, new Vector3(0.0f, 18.0f, 0.0f));

            // Striped Boom Barrier ("Шлагбаум")
            CreateChildBox(root, "Barrier_Base", new Vector3(-3.6f, 0.65f, 0.5f), new Vector3(0.65f, 1.3f, 0.65f), concreteMat);
            GameObject poleRoot = new GameObject("Metal_BoomBarrier");
            poleRoot.transform.SetParent(root.transform, false);
            poleRoot.transform.localPosition = new Vector3(-3.6f, 1.15f, 0.5f);
            poleRoot.transform.localRotation = Quaternion.Euler(0.0f, 0.0f, 22.0f);
            for (int i = 0; i < 6; i++)
            {
                Material segMat = (i % 2 == 0) ? stripeRedMat : stripeWhiteMat;
                CreateChildBox(poleRoot, "Stripe_" + i, new Vector3(0.55f + i * 1.0f, 0.0f, 0.0f), new Vector3(1.0f, 0.14f, 0.14f), segMat);
            }

            // Watchtower ("Вышка") on the west shoulder of the checkpoint
            GameObject tower = new GameObject("KPP_Watchtower");
            tower.transform.SetParent(root.transform, false);
            tower.transform.localPosition = new Vector3(-6.2f, 0.0f, 1.8f);

            Vector3[] legs = new Vector3[]
            {
                new Vector3(-1.2f, 2.0f, -1.2f),
                new Vector3( 1.2f, 2.0f, -1.2f),
                new Vector3(-1.2f, 2.0f,  1.2f),
                new Vector3( 1.2f, 2.0f,  1.2f)
            };
            for (int i = 0; i < legs.Length; i++)
            {
                CreateChildBox(tower, "TowerLeg_" + i, legs[i], new Vector3(0.26f, 4.0f, 0.26f), woodMat);
            }

            CreateChildBox(tower, "TowerPlatform", new Vector3(0.0f, 3.95f, 0.0f), new Vector3(3.1f, 0.22f, 3.1f), woodMat);
            CreateChildBox(tower, "Cabin_Back", new Vector3(0.0f, 4.95f, 1.35f), new Vector3(2.8f, 1.8f, 0.20f), woodMat);
            CreateChildBox(tower, "Cabin_Left", new Vector3(-1.35f, 4.55f, 0.0f), new Vector3(0.20f, 1.0f, 2.7f), woodMat);
            CreateChildBox(tower, "Cabin_Right", new Vector3(1.35f, 4.55f, 0.0f), new Vector3(0.20f, 1.0f, 2.7f), woodMat);
            CreateChildBox(tower, "Cabin_Front", new Vector3(0.0f, 4.55f, -1.35f), new Vector3(2.8f, 1.0f, 0.20f), woodMat);
            CreateChildBox(tower, "Metal_TowerRoof", new Vector3(0.0f, 6.05f, 0.0f), new Vector3(3.6f, 0.16f, 3.6f), metalMat, new Vector3(8.0f, 0.0f, 0.0f));

            // Shooting practice targets near the checkpoint barricade
            for (int i = 0; i < 3; i++)
            {
                GameObject target = GameObject.CreatePrimitive(PrimitiveType.Cube);
                target.name = "Target_" + (i + 1);
                target.transform.SetParent(root.transform, false);
                target.transform.localPosition = new Vector3(-2.6f + i * 2.8f, 0.95f, 6.2f + (i % 2) * 1.4f);
                target.transform.localScale = new Vector3(0.75f, 1.75f, 0.22f);
                target.GetComponent<Renderer>().sharedMaterial = woodMat;
                target.AddComponent<ShootingTarget>();
            }

            // Cover anchors behind the FBS concrete roadblocks
            return new Transform[]
            {
                CreateCoverAnchor(root, "Cover_KPP_FBS1", new Vector3(-2.0f, 0.0f, -2.3f)),
                CreateCoverAnchor(root, "Cover_KPP_FBS2", new Vector3( 2.2f, 0.0f,  0.1f)),
                CreateCoverAnchor(root, "Cover_KPP_FBS3", new Vector3(-1.8f, 0.0f,  4.0f)),
                CreateCoverAnchor(root, "Cover_KPP_FBS4", new Vector3( 4.2f, 0.0f,  3.8f))
            };
        }

        private static void BuildAnomalousHollow(
            Vector3 eastHollowPos,
            Vector3 westAnomalyPos,
            Material concreteMat,
            Material metalMat,
            Material woodMat,
            Material medusaMat,
            Material wrenchedMat,
            Material antiradMat,
            Material ammoMat,
            Material medkitMat)
        {
            GameObject root = new GameObject("Anomalous_Hollow");
            root.transform.position = eastHollowPos;

            // Broken concrete drainage pipes
            for (int i = 0; i < 2; i++)
            {
                GameObject pipe = GameObject.CreatePrimitive(PrimitiveType.Cylinder);
                pipe.name = "Concrete_Pipe_" + i;
                pipe.transform.SetParent(root.transform, false);
                pipe.transform.localPosition = new Vector3(-2.6f + i * 3.8f, 0.72f, -2.4f + i * 1.6f);
                pipe.transform.localRotation = Quaternion.Euler(90.0f, 28.0f - i * 42.0f, 0.0f);
                pipe.transform.localScale = new Vector3(1.45f, 2.2f, 1.45f);
                pipe.isStatic = true;
                pipe.GetComponent<Renderer>().sharedMaterial = concreteMat;
            }

            // Scattered weathered planks & physics crates
            CreateChildBox(root, "Debris_Plank1", new Vector3(-1.4f, 0.18f, 2.2f), new Vector3(2.8f, 0.10f, 0.42f), woodMat, new Vector3(6.0f, 34.0f, 0.0f));
            for (int i = 0; i < 3; i++)
            {
                GameObject crate = GameObject.CreatePrimitive(PrimitiveType.Cube);
                crate.name = "Crate_" + (i + 1);
                crate.transform.position = eastHollowPos + new Vector3(-4.2f + i * 1.2f, 0.55f, -4.5f);
                crate.transform.localScale = new Vector3(0.72f, 0.72f, 0.72f);
                crate.GetComponent<Renderer>().sharedMaterial = woodMat;
                Rigidbody rb = crate.AddComponent<Rigidbody>();
                rb.mass = 12.0f;
            }

            // Radiation zone with rusty waste barrels + high-value supplies
            CreateRadiationZone("Radiation_BarrelDump", eastHollowPos, metalMat);
            CreatePickup("Supply_Rad_Antirad", PickupItem.PickupKind.Antirad, "Antirad", 2,
                eastHollowPos + new Vector3(-1.9f, 0.14f, -0.9f), new Vector3(0.22f, 0.12f, 0.16f), antiradMat);
            CreatePickup("Supply_Rad_Ammo545", PickupItem.PickupKind.Ammo545, "5.45x39 Crate", 60,
                eastHollowPos + new Vector3(0.6f, 0.20f, 1.5f), new Vector3(0.52f, 0.30f, 0.34f), ammoMat);
            CreatePickup("Supply_Rad_Medkit", PickupItem.PickupKind.Medkit, "Medkit AI-2", 1,
                eastHollowPos + new Vector3(1.5f, 0.14f, -0.7f), new Vector3(0.24f, 0.12f, 0.20f), medkitMat);

            // Two "Springboard" ("Трамплин") anomalies guarding hidden artifacts
            CreateSpringboardAnomaly("Anomaly_Tramplin_01", eastHollowPos + new Vector3(-4.8f, 0.8f, 1.4f));
            CreateArtifact("Artifact_Medusa", "Медуза", ArtifactItem.ArtifactKind.Medusa,
                eastHollowPos + new Vector3(-3.0f, 0.65f, 2.2f), medusaMat, new Color(0.45f, 1.0f, 0.45f), 35.0f, 100.0f, 65.0f);

            CreateSpringboardAnomaly("Anomaly_Tramplin_02", westAnomalyPos);
            CreateArtifact("Artifact_Wrenched", "Выверт", ArtifactItem.ArtifactKind.Wrenched,
                westAnomalyPos + new Vector3(-1.9f, 0.65f, -1.2f), wrenchedMat, new Color(1.0f, 0.72f, 0.28f), 55.0f, 65.0f, 15.0f);
        }

        private static void BuildPerimeterFoliage(Material barkMat, Material foliageMat, Material bushMat)
        {
            Mesh treeMesh = CreateOrLoadLowPolyTreeMesh("Assets/Meshes/LowPolyZoneTree.asset");
            Mesh bushMesh = CreateOrLoadLowPolyBushMesh("Assets/Meshes/LowPolyZoneBush.asset");

            GameObject root = new GameObject("Cordon_PerimeterFoliage");
            Material[] treeMats = new Material[] { barkMat, foliageMat };
            System.Random rng = new System.Random(2007);

            // 44 low-poly trees forming a natural ring around the 120x120 map edges (hidden in fog)
            int perimeterCount = 44;
            for (int i = 0; i < perimeterCount; i++)
            {
                float angle = (i / (float)perimeterCount) * Mathf.PI * 2.0f + (float)(rng.NextDouble() * 0.12 - 0.06);
                float dist = 42.0f + (float)(rng.NextDouble() * 13.0);
                float x = Mathf.Cos(angle) * dist;
                float z = Mathf.Sin(angle) * dist;

                // Keep road corridor slightly open at south/north entrances
                if (Mathf.Abs(x - 5.0f) < 5.5f)
                {
                    x += (x >= 5.0f) ? 6.5f : -6.5f;
                }

                SpawnLowPolyTree(root, "ZoneTree_" + i, new Vector3(x, 0.0f, z), treeMesh, treeMats, rng);
            }

            // A few landmark trees framing the bunker, farmstead, and hollow
            Vector3[] interiorTrees = new Vector3[]
            {
                new Vector3(-22.0f, 0.0f, -11.0f),
                new Vector3(-19.5f, 0.0f,   5.0f),
                new Vector3( 24.0f, 0.0f,  -4.0f),
                new Vector3( 26.5f, 0.0f,  18.0f),
                new Vector3(-24.0f, 0.0f,  28.0f),
                new Vector3( 19.0f, 0.0f,  35.0f)
            };
            for (int i = 0; i < interiorTrees.Length; i++)
            {
                SpawnLowPolyTree(root, "ZoneTree_Mid_" + i, interiorTrees[i], treeMesh, treeMats, rng);
            }

            // 32 low-poly dry Zone bushes scattered near trees and ruins
            for (int i = 0; i < 32; i++)
            {
                float angle = (float)(rng.NextDouble() * Mathf.PI * 2.0);
                float dist = 22.0f + (float)(rng.NextDouble() * 30.0);
                float x = Mathf.Cos(angle) * dist;
                float z = Mathf.Sin(angle) * dist;
                if (Mathf.Abs(x - 5.0f) < 4.5f)
                {
                    continue;
                }

                GameObject bush = new GameObject("ZoneBush_" + i);
                bush.transform.SetParent(root.transform, false);
                bush.transform.position = new Vector3(x, 0.0f, z);
                bush.transform.rotation = Quaternion.Euler(0.0f, (float)(rng.NextDouble() * 360.0), 0.0f);
                float s = 0.85f + (float)(rng.NextDouble() * 0.95);
                bush.transform.localScale = new Vector3(s, s * 0.72f, s);
                bush.isStatic = true;

                MeshFilter mf = bush.AddComponent<MeshFilter>();
                mf.sharedMesh = bushMesh;
                MeshRenderer mr = bush.AddComponent<MeshRenderer>();
                mr.sharedMaterial = bushMat;
            }
        }

        private static void SpawnLowPolyTree(
            GameObject parent,
            string name,
            Vector3 pos,
            Mesh mesh,
            Material[] mats,
            System.Random rng)
        {
            GameObject tree = new GameObject(name);
            tree.transform.SetParent(parent.transform, false);
            tree.transform.position = pos;
            tree.transform.rotation = Quaternion.Euler(0.0f, (float)(rng.NextDouble() * 360.0), 0.0f);
            float scaleXZ = 0.85f + (float)(rng.NextDouble() * 0.55);
            float scaleY = 0.90f + (float)(rng.NextDouble() * 0.65);
            tree.transform.localScale = new Vector3(scaleXZ, scaleY, scaleXZ);
            tree.isStatic = true;

            MeshFilter mf = tree.AddComponent<MeshFilter>();
            mf.sharedMesh = mesh;
            MeshRenderer mr = tree.AddComponent<MeshRenderer>();
            mr.sharedMaterials = mats;

            CapsuleCollider col = tree.AddComponent<CapsuleCollider>();
            col.radius = 0.35f;
            col.height = 4.5f;
            col.center = new Vector3(0.0f, 2.25f, 0.0f);
        }

        private static Mesh CreateOrLoadLowPolyTreeMesh(string assetPath)
        {
            Mesh existing = AssetDatabase.LoadAssetAtPath<Mesh>(assetPath);
            if (existing != null)
            {
                return existing;
            }

            Directory.CreateDirectory(Path.GetDirectoryName(assetPath));
            Mesh mesh = new Mesh();
            mesh.name = "LowPolyZoneTree";

            const int segs = 6;
            // Submesh 0: 6-sided tapered trunk (12 verts)
            // Submesh 1: 2 stacked 6-sided low-poly foliage cones (14 verts)
            Vector3[] verts = new Vector3[segs * 2 + (segs + 1) * 2];
            int v = 0;

            for (int i = 0; i < segs; i++)
            {
                float a = (i / (float)segs) * Mathf.PI * 2.0f;
                verts[v++] = new Vector3(Mathf.Cos(a) * 0.36f, 0.0f, Mathf.Sin(a) * 0.36f);
            }
            for (int i = 0; i < segs; i++)
            {
                float a = (i / (float)segs) * Mathf.PI * 2.0f;
                verts[v++] = new Vector3(Mathf.Cos(a) * 0.16f, 4.4f, Mathf.Sin(a) * 0.16f);
            }

            // Lower foliage cone
            int c1Base = v;
            for (int i = 0; i < segs; i++)
            {
                float a = (i / (float)segs) * Mathf.PI * 2.0f;
                verts[v++] = new Vector3(Mathf.Cos(a) * 2.15f, 2.6f, Mathf.Sin(a) * 2.15f);
            }
            int c1Apex = v;
            verts[v++] = new Vector3(0.0f, 6.2f, 0.0f);

            // Upper foliage cone (rotated 30 deg for fuller silhouette)
            int c2Base = v;
            for (int i = 0; i < segs; i++)
            {
                float a = ((i + 0.5f) / (float)segs) * Mathf.PI * 2.0f;
                verts[v++] = new Vector3(Mathf.Cos(a) * 1.45f, 4.5f, Mathf.Sin(a) * 1.45f);
            }
            int c2Apex = v;
            verts[v++] = new Vector3(0.0f, 8.1f, 0.0f);

            int[] trunkTris = new int[segs * 6];
            int t = 0;
            for (int i = 0; i < segs; i++)
            {
                int next = (i + 1) % segs;
                int b0 = i;
                int b1 = next;
                int u0 = segs + i;
                int u1 = segs + next;
                trunkTris[t++] = b0; trunkTris[t++] = u0; trunkTris[t++] = u1;
                trunkTris[t++] = b0; trunkTris[t++] = u1; trunkTris[t++] = b1;
            }

            int[] foliageTris = new int[segs * 6];
            int f = 0;
            for (int i = 0; i < segs; i++)
            {
                int next = (i + 1) % segs;
                foliageTris[f++] = c1Base + i; foliageTris[f++] = c1Apex; foliageTris[f++] = c1Base + next;
                foliageTris[f++] = c2Base + i; foliageTris[f++] = c2Apex; foliageTris[f++] = c2Base + next;
            }

            mesh.vertices = verts;
            mesh.subMeshCount = 2;
            mesh.SetTriangles(trunkTris, 0);
            mesh.SetTriangles(foliageTris, 1);
            mesh.RecalculateNormals();
            mesh.RecalculateBounds();

            AssetDatabase.CreateAsset(mesh, assetPath);
            return mesh;
        }

        private static Mesh CreateOrLoadLowPolyBushMesh(string assetPath)
        {
            Mesh existing = AssetDatabase.LoadAssetAtPath<Mesh>(assetPath);
            if (existing != null)
            {
                return existing;
            }

            Directory.CreateDirectory(Path.GetDirectoryName(assetPath));
            Mesh mesh = new Mesh();
            mesh.name = "LowPolyZoneBush";

            const int segs = 7;
            Vector3[] verts = new Vector3[segs + 2];
            verts[0] = new Vector3(0.0f, 0.0f, 0.0f);
            for (int i = 0; i < segs; i++)
            {
                float a = (i / (float)segs) * Mathf.PI * 2.0f;
                float r = (i % 2 == 0) ? 1.15f : 0.88f;
                verts[i + 1] = new Vector3(Mathf.Cos(a) * r, 0.42f + (i % 2) * 0.14f, Mathf.Sin(a) * r);
            }
            verts[segs + 1] = new Vector3(0.0f, 1.35f, 0.0f);

            int[] tris = new int[segs * 6];
            int idx = 0;
            for (int i = 0; i < segs; i++)
            {
                int cur = i + 1;
                int next = ((i + 1) % segs) + 1;
                tris[idx++] = cur; tris[idx++] = segs + 1; tris[idx++] = next;
                tris[idx++] = 0; tris[idx++] = cur; tris[idx++] = next;
            }

            mesh.vertices = verts;
            mesh.triangles = tris;
            mesh.RecalculateNormals();
            mesh.RecalculateBounds();

            AssetDatabase.CreateAsset(mesh, assetPath);
            return mesh;
        }

        private static void ConfigureEnvironmentTextures()
        {
            AssetDatabase.Refresh();
            string[] names = new string[] { "cracked_concrete", "rusty_metal", "zone_ground", "weathered_wood", "brick_wall" };

            for (int i = 0; i < names.Length; i++)
            {
                ConfigureTextureImporter(EnvTexRoot + names[i] + ".png", false);
                ConfigureTextureImporter(EnvTexRoot + names[i] + "_n.png", true);
            }
        }

        private static void ConfigureTextureImporter(string assetPath, bool isNormalMap)
        {
            TextureImporter importer = AssetImporter.GetAtPath(assetPath) as TextureImporter;
            if (importer == null)
            {
                return;
            }

            bool dirty = false;
            TextureImporterType desiredType = isNormalMap ? TextureImporterType.Bump : TextureImporterType.Image;
            if (importer.textureType != desiredType) { importer.textureType = desiredType; dirty = true; }
            if (isNormalMap && importer.convertToNormalmap) { importer.convertToNormalmap = false; dirty = true; }
            if (!importer.mipmapEnabled) { importer.mipmapEnabled = true; dirty = true; }
            if (importer.maxTextureSize != 512) { importer.maxTextureSize = 512; dirty = true; }
            if (importer.wrapMode != TextureWrapMode.Repeat) { importer.wrapMode = TextureWrapMode.Repeat; dirty = true; }
            if (importer.anisoLevel != 4) { importer.anisoLevel = 4; dirty = true; }
            if (importer.textureFormat != TextureImporterFormat.AutomaticCompressed)
            {
                importer.textureFormat = TextureImporterFormat.AutomaticCompressed;
                dirty = true;
            }

            if (dirty)
            {
                importer.SaveAndReimport();
            }
        }

        private static Material CreateBumpedMaterial(string assetPath, string texBaseName, Vector2 tiling, Color tint)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(assetPath));
            Shader shader = Shader.Find("Legacy Shaders/Bumped Diffuse");
            if (shader == null)
            {
                shader = Shader.Find("Diffuse");
            }

            Material mat = AssetDatabase.LoadAssetAtPath<Material>(assetPath);
            if (mat == null)
            {
                mat = new Material(shader);
                AssetDatabase.CreateAsset(mat, assetPath);
            }
            else
            {
                mat.shader = shader;
            }

            Texture2D albedo = AssetDatabase.LoadAssetAtPath<Texture2D>(EnvTexRoot + texBaseName + ".png");
            Texture2D normal = AssetDatabase.LoadAssetAtPath<Texture2D>(EnvTexRoot + texBaseName + "_n.png");

            mat.color = tint;
            if (albedo != null)
            {
                mat.SetTexture("_MainTex", albedo);
                mat.SetTextureScale("_MainTex", tiling);
            }
            if (normal != null && mat.HasProperty("_BumpMap"))
            {
                mat.SetTexture("_BumpMap", normal);
                mat.SetTextureScale("_BumpMap", tiling);
            }

            EditorUtility.SetDirty(mat);
            return mat;
        }

        private static Material CreateSimpleMaterial(string assetPath, Color color)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(assetPath));
            Shader shader = Shader.Find("Diffuse");
            if (shader == null) shader = Shader.Find("Standard");

            Material mat = AssetDatabase.LoadAssetAtPath<Material>(assetPath);
            if (mat == null)
            {
                mat = new Material(shader);
                AssetDatabase.CreateAsset(mat, assetPath);
            }
            else
            {
                mat.shader = shader;
            }

            mat.color = color;
            EditorUtility.SetDirty(mat);
            return mat;
        }

        private static Material CreateEmissiveSimpleMaterial(string assetPath, Color color)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(assetPath));
            Shader shader = Shader.Find("Self-Illumin/Diffuse");
            if (shader == null) shader = Shader.Find("Diffuse");

            Material mat = AssetDatabase.LoadAssetAtPath<Material>(assetPath);
            if (mat == null)
            {
                mat = new Material(shader);
                AssetDatabase.CreateAsset(mat, assetPath);
            }
            else
            {
                mat.shader = shader;
            }

            mat.color = color;
            EditorUtility.SetDirty(mat);
            return mat;
        }

        private static Material CreateOrLoadOvercastSkybox(Color fogTint)
        {
            string assetPath = "Assets/Materials/Sky_ZoneOvercast.mat";
            Directory.CreateDirectory(Path.GetDirectoryName(assetPath));

            Shader skyShader = Shader.Find("Skybox/Procedural");
            if (skyShader == null)
            {
                return null;
            }

            Material sky = AssetDatabase.LoadAssetAtPath<Material>(assetPath);
            if (sky == null)
            {
                sky = new Material(skyShader);
                AssetDatabase.CreateAsset(sky, assetPath);
            }
            else
            {
                sky.shader = skyShader;
            }

            // Brooding low-contrast Chornobyl overcast morning sky matching the cold fog wall
            if (sky.HasProperty("_SunSize")) sky.SetFloat("_SunSize", 0.018f);
            if (sky.HasProperty("_AtmosphereThickness")) sky.SetFloat("_AtmosphereThickness", 1.55f);
            if (sky.HasProperty("_Exposure")) sky.SetFloat("_Exposure", 0.46f);
            if (sky.HasProperty("_SkyTint")) sky.SetColor("_SkyTint", new Color(0.28f, 0.36f, 0.40f, 1.0f));
            if (sky.HasProperty("_GroundColor")) sky.SetColor("_GroundColor", fogTint);

            EditorUtility.SetDirty(sky);
            return sky;
        }

        private static GameObject CreateStaticBox(string name, Vector3 pos, Vector3 scale, Material mat)
        {
            GameObject go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name;
            go.transform.position = pos;
            go.transform.localScale = scale;
            go.isStatic = true;
            go.GetComponent<Renderer>().sharedMaterial = mat;
            return go;
        }

        private static GameObject CreateChildBox(GameObject parent, string name, Vector3 localPos, Vector3 localScale, Material mat)
        {
            return CreateChildBox(parent, name, localPos, localScale, mat, Vector3.zero);
        }

        private static GameObject CreateChildBox(GameObject parent, string name, Vector3 localPos, Vector3 localScale, Material mat, Vector3 euler)
        {
            GameObject go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name;
            go.transform.SetParent(parent.transform, false);
            go.transform.localPosition = localPos;
            go.transform.localRotation = Quaternion.Euler(euler);
            go.transform.localScale = localScale;
            go.isStatic = true;
            go.GetComponent<Renderer>().sharedMaterial = mat;
            return go;
        }

        private static void CreateSpringboardAnomaly(string name, Vector3 pos)
        {
            GameObject go = new GameObject(name);
            go.transform.position = pos;

            AnomalyZone zone = go.AddComponent<AnomalyZone>();

            GameObject flashObj = new GameObject("DischargeFlash");
            flashObj.transform.SetParent(go.transform, false);
            Light flashLight = flashObj.AddComponent<Light>();
            flashLight.type = LightType.Point;
            flashLight.range = 14.0f;
            flashLight.color = new Color(0.75f, 0.90f, 1.0f);
            flashLight.intensity = 0.0f;
            flashLight.enabled = false;
            zone.dischargeFlashLight = flashLight;

            // Subtle pulsing gravitational shimmer glow (Xbox 360 lightweight alternative to GrabPass distortion)
            GameObject shimmerLightObj = new GameObject("AnomalyShimmerLight");
            shimmerLightObj.transform.SetParent(go.transform, false);
            shimmerLightObj.transform.localPosition = new Vector3(0.0f, 0.6f, 0.0f);
            Light shimmerLight = shimmerLightObj.AddComponent<Light>();
            shimmerLight.type = LightType.Point;
            shimmerLight.range = 7.5f;
            shimmerLight.color = new Color(0.55f, 0.88f, 0.72f);
            shimmerLight.intensity = 0.75f;
            zone.ambientShimmerLight = shimmerLight;

            GameObject idlePsObj = new GameObject("IdleDistortion");
            idlePsObj.transform.SetParent(go.transform, false);
            ParticleSystem idlePs = idlePsObj.AddComponent<ParticleSystem>();
            idlePs.startLifetime = 1.6f;
            idlePs.startSpeed = 0.6f;
            idlePs.startSize = 0.16f;
            idlePs.startColor = new Color(0.65f, 0.72f, 0.62f, 0.45f);
            idlePs.maxParticles = 40;
            zone.idleParticles = idlePs;

            GameObject burstPsObj = new GameObject("DischargeBurst");
            burstPsObj.transform.SetParent(go.transform, false);
            ParticleSystem burstPs = burstPsObj.AddComponent<ParticleSystem>();
            burstPs.playOnAwake = false;
            burstPs.loop = false;
            burstPs.startLifetime = 0.45f;
            burstPs.startSpeed = 8.0f;
            burstPs.startSize = 0.35f;
            burstPs.startColor = new Color(0.8f, 0.92f, 1.0f, 0.85f);
            burstPs.maxParticles = 45;
            zone.dischargeParticles = burstPs;

            AudioSource audioSrc = go.AddComponent<AudioSource>();
            audioSrc.playOnAwake = false;
            audioSrc.spatialBlend = 1.0f;
            audioSrc.maxDistance = 24.0f;
            zone.anomalyAudio = audioSrc;
        }

        private static void CreateCampfire(string name, Vector3 pos, Material woodMat, Material emberMat, Material stoneMat)
        {
            GameObject root = new GameObject(name);
            root.transform.position = pos;

            for (int i = 0; i < 6; i++)
            {
                float angle = (i / 6.0f) * Mathf.PI * 2.0f;
                GameObject stone = GameObject.CreatePrimitive(PrimitiveType.Sphere);
                stone.name = "Stone_" + i;
                stone.transform.SetParent(root.transform, false);
                stone.transform.localPosition = new Vector3(Mathf.Cos(angle) * 0.65f, 0.12f, Mathf.Sin(angle) * 0.65f);
                stone.transform.localScale = new Vector3(0.32f, 0.22f, 0.28f);
                stone.isStatic = true;
                stone.GetComponent<Renderer>().sharedMaterial = stoneMat;
            }

            for (int i = 0; i < 2; i++)
            {
                GameObject log = GameObject.CreatePrimitive(PrimitiveType.Cylinder);
                log.name = "Log_" + i;
                log.transform.SetParent(root.transform, false);
                log.transform.localPosition = new Vector3(0.0f, 0.14f, 0.0f);
                log.transform.localRotation = Quaternion.Euler(82.0f, i * 90.0f + 25.0f, 0.0f);
                log.transform.localScale = new Vector3(0.14f, 0.45f, 0.14f);
                log.isStatic = true;
                log.GetComponent<Renderer>().sharedMaterial = woodMat;
            }

            GameObject embers = GameObject.CreatePrimitive(PrimitiveType.Sphere);
            embers.name = "Embers";
            Object.DestroyImmediate(embers.GetComponent<Collider>());
            embers.transform.SetParent(root.transform, false);
            embers.transform.localPosition = new Vector3(0.0f, 0.08f, 0.0f);
            embers.transform.localScale = new Vector3(0.65f, 0.14f, 0.65f);
            embers.GetComponent<Renderer>().sharedMaterial = emberMat;

            GameObject lightObj = new GameObject("CampfireLight");
            lightObj.transform.SetParent(root.transform, false);
            lightObj.transform.localPosition = new Vector3(0.0f, 0.85f, 0.0f);
            Light fireLight = lightObj.AddComponent<Light>();
            fireLight.type = LightType.Point;
            fireLight.range = 19.0f;
            fireLight.intensity = 4.2f;
            fireLight.color = new Color(1.0f, 0.50f, 0.14f);

            GameObject psObj = new GameObject("FireParticles");
            psObj.transform.SetParent(root.transform, false);
            psObj.transform.localPosition = new Vector3(0.0f, 0.22f, 0.0f);
            psObj.transform.localRotation = Quaternion.Euler(-90.0f, 0.0f, 0.0f);
            ParticleSystem ps = psObj.AddComponent<ParticleSystem>();
            ps.startLifetime = 1.1f;
            ps.startSpeed = 1.15f;
            ps.startSize = 0.22f;
            ps.startColor = new Color(1.0f, 0.58f, 0.16f, 0.78f);
            ps.maxParticles = 36;

            // Soft rising warm heat-haze / glow shimmer above the campfire
            GameObject hazeObj = new GameObject("CampfireHeatShimmer");
            hazeObj.transform.SetParent(root.transform, false);
            hazeObj.transform.localPosition = new Vector3(0.0f, 0.55f, 0.0f);
            hazeObj.transform.localRotation = Quaternion.Euler(-90.0f, 0.0f, 0.0f);
            ParticleSystem hazePs = hazeObj.AddComponent<ParticleSystem>();
            hazePs.startLifetime = 1.6f;
            hazePs.startSpeed = 0.75f;
            hazePs.startSize = 0.58f;
            hazePs.startColor = new Color(1.0f, 0.68f, 0.34f, 0.18f);
            hazePs.maxParticles = 18;

            AudioSource audioSrc = root.AddComponent<AudioSource>();
            audioSrc.spatialBlend = 1.0f;
            audioSrc.maxDistance = 18.0f;

            CampfireFlicker flicker = root.AddComponent<CampfireFlicker>();
            flicker.fireLight = fireLight;
            flicker.fireAudio = audioSrc;
            flicker.baseIntensity = 4.0f;
            flicker.flickerAmplitude = 0.85f;
        }

        private static void CreateRadiationZone(string name, Vector3 pos, Material barrelMat)
        {
            GameObject root = new GameObject(name);
            root.transform.position = pos;

            RadiationZone rad = root.AddComponent<RadiationZone>();
            rad.outerRadius = 9.0f;
            rad.coreRadius = 2.6f;
            rad.peakIntensity = 0.85f;
            rad.maxDamagePerSecond = 8.5f;

            Vector3[] offsets = new Vector3[]
            {
                new Vector3(0.0f, 0.6f, 0.0f),
                new Vector3(0.85f, 0.6f, 0.45f),
                new Vector3(-0.75f, 0.35f, 0.65f),
                new Vector3(0.35f, 0.35f, -0.95f)
            };

            for (int i = 0; i < offsets.Length; i++)
            {
                GameObject barrel = GameObject.CreatePrimitive(PrimitiveType.Cylinder);
                barrel.name = "MetalBarrel_Rad_" + i;
                barrel.transform.SetParent(root.transform, false);
                barrel.transform.localPosition = offsets[i];
                barrel.transform.localScale = new Vector3(0.62f, 0.6f, 0.62f);
                if (i >= 2)
                {
                    barrel.transform.localRotation = Quaternion.Euler(90.0f, 35.0f * i, 0.0f);
                }
                barrel.isStatic = true;
                barrel.GetComponent<Renderer>().sharedMaterial = barrelMat;
            }
        }

        private static void CreateArtifact(
            string name,
            string displayName,
            ArtifactItem.ArtifactKind kind,
            Vector3 pos,
            Material mat,
            Color glowColor,
            float heal,
            float stamina,
            float radClear)
        {
            GameObject go = GameObject.CreatePrimitive(PrimitiveType.Sphere);
            go.name = name;
            Object.DestroyImmediate(go.GetComponent<Collider>());
            go.transform.position = pos;
            go.transform.localScale = new Vector3(0.32f, 0.24f, 0.32f);
            Renderer rend = go.GetComponent<Renderer>();
            rend.sharedMaterial = mat;

            GameObject lightObj = new GameObject("ArtifactGlow");
            lightObj.transform.SetParent(go.transform, false);
            Light glow = lightObj.AddComponent<Light>();
            glow.type = LightType.Point;
            glow.range = 5.5f;
            glow.color = glowColor;
            glow.intensity = 2.4f;

            ArtifactItem item = go.AddComponent<ArtifactItem>();
            item.artifactKind = kind;
            item.displayName = displayName;
            item.healAmount = heal;
            item.staminaRestore = stamina;
            item.radiationClear = radClear;
            item.visualRenderer = rend;
            item.glowLight = glow;
        }

        private static void CreatePickup(
            string name,
            PickupItem.PickupKind kind,
            string displayName,
            int quantity,
            Vector3 pos,
            Vector3 scale,
            Material mat)
        {
            GameObject go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name;
            Object.DestroyImmediate(go.GetComponent<Collider>());
            go.transform.position = pos;
            go.transform.localScale = scale;
            go.GetComponent<Renderer>().sharedMaterial = mat;

            PickupItem pickup = go.AddComponent<PickupItem>();
            pickup.kind = kind;
            pickup.displayName = displayName;
            pickup.quantity = quantity;
        }

        private static void CreateBlindDog(string name, Vector3 pos, Material dogMat, PlayerController360 player)
        {
            GameObject root = new GameObject(name);
            root.transform.position = pos;

            CharacterController cc = root.AddComponent<CharacterController>();
            cc.height = 0.85f;
            cc.radius = 0.42f;
            cc.center = new Vector3(0.0f, 0.45f, 0.0f);

            GameObject body = GameObject.CreatePrimitive(PrimitiveType.Cube);
            body.name = "Body";
            Object.DestroyImmediate(body.GetComponent<Collider>());
            body.transform.SetParent(root.transform, false);
            body.transform.localPosition = new Vector3(0.0f, 0.46f, 0.0f);
            body.transform.localScale = new Vector3(0.42f, 0.36f, 0.92f);
            body.GetComponent<Renderer>().sharedMaterial = dogMat;

            GameObject head = GameObject.CreatePrimitive(PrimitiveType.Cube);
            head.name = "Head";
            Object.DestroyImmediate(head.GetComponent<Collider>());
            head.transform.SetParent(root.transform, false);
            head.transform.localPosition = new Vector3(0.0f, 0.56f, 0.58f);
            head.transform.localScale = new Vector3(0.28f, 0.26f, 0.38f);
            head.GetComponent<Renderer>().sharedMaterial = dogMat;

            Vector3[] legPos = new Vector3[]
            {
                new Vector3(-0.15f, 0.20f,  0.32f),
                new Vector3( 0.15f, 0.20f,  0.32f),
                new Vector3(-0.15f, 0.20f, -0.32f),
                new Vector3( 0.15f, 0.20f, -0.32f)
            };
            for (int i = 0; i < legPos.Length; i++)
            {
                GameObject leg = GameObject.CreatePrimitive(PrimitiveType.Cube);
                leg.name = "Leg_" + i;
                Object.DestroyImmediate(leg.GetComponent<Collider>());
                leg.transform.SetParent(root.transform, false);
                leg.transform.localPosition = legPos[i];
                leg.transform.localScale = new Vector3(0.11f, 0.38f, 0.11f);
                leg.GetComponent<Renderer>().sharedMaterial = dogMat;
            }

            MutantAI ai = root.AddComponent<MutantAI>();
            ai.playerTarget = player;
        }

        private static Transform CreateCoverAnchor(GameObject parent, string name, Vector3 localPos)
        {
            GameObject anchor = new GameObject(name);
            anchor.transform.SetParent(parent.transform, false);
            anchor.transform.localPosition = localPos;
            return anchor.transform;
        }

        private static void CreateBandit(
            string name,
            Vector3 pos,
            float yawDegrees,
            Material coatMat,
            Material maskMat,
            Material gunMat,
            PlayerController360 player,
            Transform[] covers)
        {
            GameObject root = new GameObject(name);
            root.transform.position = pos;
            root.transform.rotation = Quaternion.Euler(0.0f, yawDegrees, 0.0f);

            CharacterController cc = root.AddComponent<CharacterController>();
            cc.height = 1.78f;
            cc.radius = 0.34f;
            cc.center = new Vector3(0.0f, 0.89f, 0.0f);

            BanditAI ai = root.AddComponent<BanditAI>();
            ai.playerTarget = player;
            ai.coverPoints = covers;

            // Humanoid bandit silhouette (trenchcoat torso, legs, balaclava head with headshot collider, AK rifle)
            GameObject torso = GameObject.CreatePrimitive(PrimitiveType.Cube);
            torso.name = "Torso";
            Object.DestroyImmediate(torso.GetComponent<Collider>());
            torso.transform.SetParent(root.transform, false);
            torso.transform.localPosition = new Vector3(0.0f, 1.02f, 0.0f);
            torso.transform.localScale = new Vector3(0.50f, 0.72f, 0.30f);
            torso.GetComponent<Renderer>().sharedMaterial = coatMat;

            for (int i = 0; i < 2; i++)
            {
                GameObject leg = GameObject.CreatePrimitive(PrimitiveType.Cube);
                leg.name = "Leg_" + i;
                Object.DestroyImmediate(leg.GetComponent<Collider>());
                leg.transform.SetParent(root.transform, false);
                leg.transform.localPosition = new Vector3(i == 0 ? -0.14f : 0.14f, 0.35f, 0.0f);
                leg.transform.localScale = new Vector3(0.18f, 0.70f, 0.20f);
                leg.GetComponent<Renderer>().sharedMaterial = coatMat;
            }

            // Dedicated Head hitbox with SphereCollider for 2.5x headshot multiplier
            GameObject head = GameObject.CreatePrimitive(PrimitiveType.Sphere);
            head.name = "Head_Hitbox";
            head.transform.SetParent(root.transform, false);
            head.transform.localPosition = new Vector3(0.0f, 1.56f, 0.02f);
            head.transform.localScale = new Vector3(0.28f, 0.30f, 0.28f);
            head.GetComponent<Renderer>().sharedMaterial = maskMat;
            BanditHeadHitbox headHitbox = head.AddComponent<BanditHeadHitbox>();
            headHitbox.owner = ai;

            // Bandit rifle + muzzle point + brief muzzle flash light
            GameObject gun = GameObject.CreatePrimitive(PrimitiveType.Cube);
            gun.name = "Bandit_AK";
            Object.DestroyImmediate(gun.GetComponent<Collider>());
            gun.transform.SetParent(root.transform, false);
            gun.transform.localPosition = new Vector3(0.26f, 1.18f, 0.34f);
            gun.transform.localScale = new Vector3(0.07f, 0.10f, 0.72f);
            gun.GetComponent<Renderer>().sharedMaterial = gunMat;

            GameObject muzzle = new GameObject("MuzzlePoint");
            muzzle.transform.SetParent(gun.transform, false);
            muzzle.transform.localPosition = new Vector3(0.0f, 0.02f, 0.62f);
            ai.muzzlePoint = muzzle.transform;

            GameObject flashObj = new GameObject("MuzzleFlashLight");
            flashObj.transform.SetParent(muzzle.transform, false);
            Light flash = flashObj.AddComponent<Light>();
            flash.type = LightType.Point;
            flash.range = 6.5f;
            flash.intensity = 3.2f;
            flash.color = new Color(1.0f, 0.76f, 0.35f);
            flash.enabled = false;
            ai.muzzleFlashLight = flash;
        }

        private static void SetupInputAxes()
        {
            Object inputAsset = AssetDatabase.LoadAllAssetsAtPath("ProjectSettings/InputManager.asset")[0];
            SerializedObject serialized = new SerializedObject(inputAsset);
            SerializedProperty axes = serialized.FindProperty("m_Axes");

            EnsureJoystickAxis(axes, "RightStickX", 3, 0.05f, 1.0f, false);
            EnsureJoystickAxis(axes, "RightStickY", 4, 0.05f, 1.0f, false);
            EnsureJoystickAxis(axes, "DPadX", 5, 0.1f, 1.0f, false);
            EnsureJoystickAxis(axes, "DPadY", 6, 0.1f, 1.0f, false);
            EnsureJoystickAxis(axes, "LeftTrigger", 8, 0.05f, 1.0f, false);
            EnsureJoystickAxis(axes, "RightTrigger", 9, 0.05f, 1.0f, false);

            serialized.ApplyModifiedProperties();
        }

        private static void EnsureJoystickAxis(
            SerializedProperty axesProp,
            string axisName,
            int axisIndexZeroBased,
            float deadzone,
            float sensitivity,
            bool invert)
        {
            for (int i = 0; i < axesProp.arraySize; i++)
            {
                SerializedProperty existing = axesProp.GetArrayElementAtIndex(i);
                if (existing.FindPropertyRelative("m_Name").stringValue == axisName)
                {
                    return;
                }
            }

            axesProp.arraySize++;
            SerializedProperty axis = axesProp.GetArrayElementAtIndex(axesProp.arraySize - 1);
            axis.FindPropertyRelative("m_Name").stringValue = axisName;
            axis.FindPropertyRelative("descriptiveName").stringValue = "";
            axis.FindPropertyRelative("descriptiveNegativeName").stringValue = "";
            axis.FindPropertyRelative("negativeButton").stringValue = "";
            axis.FindPropertyRelative("positiveButton").stringValue = "";
            axis.FindPropertyRelative("altNegativeButton").stringValue = "";
            axis.FindPropertyRelative("altPositiveButton").stringValue = "";
            axis.FindPropertyRelative("gravity").floatValue = 0.0f;
            axis.FindPropertyRelative("dead").floatValue = deadzone;
            axis.FindPropertyRelative("sensitivity").floatValue = sensitivity;
            axis.FindPropertyRelative("snap").boolValue = false;
            axis.FindPropertyRelative("invert").boolValue = invert;
            axis.FindPropertyRelative("type").intValue = 2; // Joystick Axis
            axis.FindPropertyRelative("axis").intValue = axisIndexZeroBased;
            axis.FindPropertyRelative("joyNum").intValue = 0; // All Joysticks
        }

        private static void EnsureTag(string tagName)
        {
            Object tagAsset = AssetDatabase.LoadAllAssetsAtPath("ProjectSettings/TagManager.asset")[0];
            SerializedObject serialized = new SerializedObject(tagAsset);
            SerializedProperty tags = serialized.FindProperty("tags");

            for (int i = 0; i < tags.arraySize; i++)
            {
                if (tags.GetArrayElementAtIndex(i).stringValue == tagName)
                {
                    return;
                }
            }

            tags.arraySize++;
            tags.GetArrayElementAtIndex(tags.arraySize - 1).stringValue = tagName;
            serialized.ApplyModifiedProperties();
        }

        private static void EnsureLayer(int layerIndex, string layerName)
        {
            Object tagAsset = AssetDatabase.LoadAllAssetsAtPath("ProjectSettings/TagManager.asset")[0];
            SerializedObject serialized = new SerializedObject(tagAsset);
            SerializedProperty layers = serialized.FindProperty("layers");
            if (layers == null || layerIndex < 0 || layerIndex >= layers.arraySize)
            {
                return;
            }

            SerializedProperty slot = layers.GetArrayElementAtIndex(layerIndex);
            if (slot.stringValue != layerName)
            {
                slot.stringValue = layerName;
                serialized.ApplyModifiedProperties();
            }
        }

        private static void RunPythonScript(string relativeScriptPath, string extraArgs)
        {
            string projectRoot = Path.GetFullPath(Path.Combine(Application.dataPath, ".."));
            string scriptPath = Path.Combine(projectRoot, relativeScriptPath);

            ProcessStartInfo psi = new ProcessStartInfo();
            psi.FileName = "python";
            psi.Arguments = "\"" + scriptPath + "\" " + extraArgs;
            psi.WorkingDirectory = projectRoot;
            psi.UseShellExecute = false;
            psi.RedirectStandardOutput = true;
            psi.RedirectStandardError = true;
            psi.CreateNoWindow = true;

            using (Process proc = Process.Start(psi))
            {
                string stdout = proc.StandardOutput.ReadToEnd();
                string stderr = proc.StandardError.ReadToEnd();
                proc.WaitForExit();

                if (!string.IsNullOrEmpty(stdout))
                {
                    UnityEngine.Debug.Log(stdout);
                }
                if (!string.IsNullOrEmpty(stderr))
                {
                    UnityEngine.Debug.LogWarning(stderr);
                }
            }
        }
    }
}
