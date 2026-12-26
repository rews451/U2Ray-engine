// Unity 5.3 / 5.4 (C# 4.0) — Xbox 360 target (720p lightweight HUD, zero Update GC)
// Classic S.T.A.L.K.E.R. OnGUI HUD:
// - Top-left circular PDA Mini-Radar (PDAMinimap — zero RenderTexture / zero 2nd camera)
// - Bottom-left vitals: HP, Stamina, Accumulated Radiation, Bleeding warning, Artifact & Tail counts
// - Bottom-center quick-slots: Medkit (D-Pad Left / 1), Bandage (D-Pad Right / 2), Antirad (D-Pad Down / 3)
// - Bottom-right weapon info: Ammo, Condition, Jam warning, Flashlight state
// - Anomaly Detector ("Отклик") beep, Geiger counter crackle, radiation vignette/grain, pickup prompts

using UnityEngine;

namespace StalkerRemake
{
    public class StalkerHUD : MonoBehaviour
    {
        [Header("References")]
        public PlayerController360 player;
        public PlayerStatus playerStatus;
        public InventorySystem inventory;
        public BallisticsWeapon weapon;
        public AudioSource detectorAudio;

        private readonly PDAMinimap _pdaMinimap = new PDAMinimap();

        private Texture2D _whiteTex;
        private Texture2D _grainTex;
        private AudioClip _beepClip;
        private AudioClip _geigerClip;

        private float _nextBeepTime;
        private float _nextGeigerTime;
        private float _detectorSignal;

        private ArtifactItem _nearbyArtifact;
        private PickupItem _nearbyPickup;
        private int _artifactsCollected;
        private string _notificationText;
        private float _notificationTimer;

        private GUIStyle _labelStyle;
        private GUIStyle _smallStyle;
        private GUIStyle _warningStyle;
        private GUIStyle _radStyle;
        private GUIStyle _promptStyle;

        private void Awake()
        {
            if (player == null) player = GetComponent<PlayerController360>();
            if (playerStatus == null) playerStatus = GetComponent<PlayerStatus>();
            if (inventory == null) inventory = GetComponent<InventorySystem>();
            if (weapon == null) weapon = GetComponentInChildren<BallisticsWeapon>();

            _whiteTex = new Texture2D(1, 1, TextureFormat.ARGB32, false);
            _whiteTex.SetPixel(0, 0, Color.white);
            _whiteTex.Apply();

            _grainTex = CreateStaticGrainTexture(64);
            _pdaMinimap.Initialize();

            if (detectorAudio == null)
            {
                detectorAudio = gameObject.AddComponent<AudioSource>();
                detectorAudio.playOnAwake = false;
                detectorAudio.spatialBlend = 0.0f;
                detectorAudio.volume = 0.45f;
            }
        }

        private void Start()
        {
            SoundManager sm = SoundManager.Instance;
            _beepClip = sm.DetectorBeepClip;
            _geigerClip = sm.GeigerTickClip;
        }

        private void Update()
        {
            float dt = Time.deltaTime;
            if (dt <= 0.0f)
            {
                return;
            }

            if (_notificationTimer > 0.0f)
            {
                _notificationTimer -= dt;
            }

            UpdateAnomalyDetector();
            UpdateGeigerAudio();
            UpdateWorldPickups(dt);
        }

        public void RegisterArtifactCollected(string artifactName)
        {
            _artifactsCollected++;
            ShowNotification("ARTIFACT COLLECTED: " + artifactName);
        }

        public void ShowNotification(string message)
        {
            _notificationText = message;
            _notificationTimer = 2.8f;
        }

        private void UpdateAnomalyDetector()
        {
            float signal;
            float interval;
            if (AnomalyZone.QueryStrongestDetectorSignal(transform.position, out signal, out interval))
            {
                _detectorSignal = signal;
                if (Time.time >= _nextBeepTime)
                {
                    _nextBeepTime = Time.time + interval;
                    if (detectorAudio != null && _beepClip != null)
                    {
                        detectorAudio.pitch = 0.92f + signal * 0.35f;
                        detectorAudio.PlayOneShot(_beepClip);
                    }
                }
            }
            else
            {
                _detectorSignal = 0.0f;
            }
        }

        private void UpdateGeigerAudio()
        {
            if (playerStatus == null)
            {
                return;
            }

            // Crackle rapidly inside RadiationZone, and emit slower warning clicks when carrying accumulated dose
            float geigerLevel = Mathf.Max(playerStatus.ZoneRadiationIntensity, playerStatus.RadiationNormalized * 0.45f);
            if (geigerLevel <= 0.02f)
            {
                return;
            }

            if (Time.time >= _nextGeigerTime)
            {
                float baseInterval = Mathf.Lerp(0.45f, 0.032f, geigerLevel);
                _nextGeigerTime = Time.time + baseInterval * Random.Range(0.45f, 1.55f);

                if (detectorAudio != null && _geigerClip != null)
                {
                    detectorAudio.pitch = Random.Range(0.86f, 1.24f);
                    detectorAudio.PlayOneShot(_geigerClip, 0.30f + geigerLevel * 0.58f);
                }
            }
        }

        private void UpdateWorldPickups(float dt)
        {
            if (TraderBunker.IsMenuOpen || SettingsMenu.IsMenuOpen)
            {
                return;
            }

            bool autoArtifact;
            _nearbyArtifact = ArtifactItem.UpdateAllAndFindPickup(transform.position, dt, out autoArtifact);

            bool autoPickup;
            _nearbyPickup = PickupItem.FindNearestPickup(transform.position, dt, out autoPickup);

            bool interactPressed = Input.GetKeyDown(KeyCode.Return)
                || Input.GetKeyDown(KeyCode.V)
                || Input.GetKeyDown(KeyCode.JoystickButton0);

            if (_nearbyArtifact != null && (autoArtifact || interactPressed))
            {
                _nearbyArtifact.Collect(player, playerStatus, this);
                _nearbyArtifact = null;
                return;
            }

            if (_nearbyPickup != null && (autoPickup || interactPressed))
            {
                _nearbyPickup.Collect(inventory);
                _nearbyPickup = null;
            }
        }

        private void OnGUI()
        {
            EnsureStyles();

            float w = Screen.width;
            float h = Screen.height;

            float radVisual = playerStatus != null ? playerStatus.EffectiveRadiationVisual : 0.0f;
            float dmgFlash = playerStatus != null ? playerStatus.DamageFlashAlpha : 0.0f;
            float burnFlash = playerStatus != null ? playerStatus.BurnFlashAlpha : 0.0f;
            bool isBleeding = playerStatus != null && playerStatus.IsBleeding;
            bool isBurning = playerStatus != null && playerStatus.IsBurning;

            // 1. Radiation vignette + animated grain overlay
            if (radVisual > 0.02f)
            {
                DrawRadiationOverlay(w, h, radVisual);
            }

            // 1b. Thermal fire burn flash overlay (warm orange-red)
            if (burnFlash > 0.01f)
            {
                DrawRect(new Rect(0, 0, w, h), new Color(1.0f, 0.36f, 0.05f, burnFlash * 0.36f));
            }

            // 2. Hit flash / subtle bleeding red edge pulse
            float redAlpha = dmgFlash * 0.45f;
            if (isBleeding)
            {
                float pulse = 0.5f + 0.5f * Mathf.Sin(Time.time * 5.0f);
                redAlpha = Mathf.Max(redAlpha, playerStatus.bleedingLevel * (0.14f + 0.12f * pulse));
            }
            if (redAlpha > 0.01f)
            {
                DrawRect(new Rect(0, 0, w, h), new Color(0.75f, 0.04f, 0.02f, redAlpha));
            }

            // 3. Top-left: Circular PDA Mini-Radar (zero RenderTexture)
            _pdaMinimap.Draw(transform);

            // 4. Center crosshair (hidden while aiming down sights or inside menus)
            float cx = w * 0.5f;
            float cy = h * 0.5f;
            bool menuOpen = TraderBunker.IsMenuOpen || SettingsMenu.IsMenuOpen;
            if (!menuOpen && (weapon == null || !weapon.IsAiming))
            {
                float gap = (player != null && player.IsSprinting) ? 14.0f : 6.0f;
                Color crossCol = new Color(0.85f, 0.95f, 0.78f, 0.85f);
                DrawRect(new Rect(cx - gap - 8, cy - 1, 8, 2), crossCol);
                DrawRect(new Rect(cx + gap, cy - 1, 8, 2), crossCol);
                DrawRect(new Rect(cx - 1, cy - gap - 8, 2, 8), crossCol);
                DrawRect(new Rect(cx - 1, cy + gap, 2, 8), crossCol);
            }

            // 5. Bottom-left: Health, Stamina, Accumulated Radiation & Trophy Counters
            float panelW = 252.0f;
            float panelH = 128.0f;
            float pad = 20.0f;
            Rect leftPanel = new Rect(pad, h - panelH - pad, panelW, panelH);
            DrawRect(leftPanel, new Color(0.05f, 0.06f, 0.05f, 0.74f));

            float hpNorm = playerStatus != null ? playerStatus.HealthNormalized : 1.0f;
            float stamNorm = player != null ? player.StaminaNormalized : 1.0f;
            float radNorm = playerStatus != null ? playerStatus.RadiationNormalized : 0.0f;

            GUI.Label(new Rect(leftPanel.x + 10, leftPanel.y + 6, 120, 18), "HP", _smallStyle);
            DrawBar(new Rect(leftPanel.x + 10, leftPanel.y + 24, panelW - 20, 11), hpNorm, new Color(0.82f, 0.18f, 0.14f, 0.95f));

            GUI.Label(new Rect(leftPanel.x + 10, leftPanel.y + 39, 120, 18), "STAMINA", _smallStyle);
            DrawBar(new Rect(leftPanel.x + 10, leftPanel.y + 56, panelW - 20, 9), stamNorm, new Color(0.22f, 0.58f, 0.92f, 0.95f));

            GUI.Label(new Rect(leftPanel.x + 10, leftPanel.y + 69, 140, 18), "RAD DOSE", _smallStyle);
            DrawBar(new Rect(leftPanel.x + 10, leftPanel.y + 86, panelW - 20, 8), radNorm, new Color(0.86f, 0.92f, 0.15f, 0.95f));

            int tails = inventory != null ? inventory.dogTails : 0;
            int ru = inventory != null ? inventory.rubles : 0;
            int heldArts = inventory != null ? (inventory.medusaArtifacts + inventory.wrenchedArtifacts) : _artifactsCollected;
            GUI.Label(
                new Rect(leftPanel.x + 10, leftPanel.y + 101, panelW - 20, 20),
                string.Format("{0} RU  |  ART: {1}  |  TAILS: {2}", ru, heldArts, tails),
                _smallStyle
            );

            // 6. Bottom-center: Quick Consumables Bar (D-Pad Left/Right/Down or 1/2/3)
            if (inventory != null)
            {
                float qW = 318.0f;
                float qH = 44.0f;
                Rect qPanel = new Rect(cx - qW * 0.5f, h - qH - pad, qW, qH);
                DrawRect(qPanel, new Color(0.05f, 0.06f, 0.05f, 0.74f));

                string slot1 = string.Format("[1/<] MED: {0}", inventory.medkits);
                string slot2 = string.Format("[2/>] BND: {0}", inventory.bandages);
                string slot3 = string.Format("[3/v] RAD: {0}", inventory.antirads);

                GUI.Label(new Rect(qPanel.x + 10, qPanel.y + 12, 98, 22), slot1, _smallStyle);
                GUI.Label(new Rect(qPanel.x + 112, qPanel.y + 12, 98, 22), slot2, isBleeding ? _warningStyle : _smallStyle);
                GUI.Label(new Rect(qPanel.x + 214, qPanel.y + 12, 98, 22), slot3, radNorm > 0.15f ? _radStyle : _smallStyle);
            }

            // 7. Bottom-right: Weapon ammo, wear, jam & flashlight
            Rect rightPanel = new Rect(w - panelW - pad, h - 104.0f - pad, panelW, 104.0f);
            DrawRect(rightPanel, new Color(0.05f, 0.06f, 0.05f, 0.74f));

            if (weapon != null)
            {
                string ammoText = string.Format("5.45x39: {0} / {1}", weapon.ammoInMag, weapon.reserveAmmo);
                GUI.Label(new Rect(rightPanel.x + 10, rightPanel.y + 8, panelW - 20, 22), ammoText, _labelStyle);

                string condText = string.Format("COND: {0}%  |  LIGHT: {1}",
                    Mathf.RoundToInt(weapon.Condition * 100.0f),
                    (player != null && player.IsFlashlightOn) ? "ON" : "OFF");
                GUI.Label(new Rect(rightPanel.x + 10, rightPanel.y + 30, panelW - 20, 20), condText, _smallStyle);

                DrawBar(new Rect(rightPanel.x + 10, rightPanel.y + 52, panelW - 20, 8), weapon.Condition, new Color(0.88f, 0.68f, 0.16f, 0.95f));

                if (weapon.IsJammed)
                {
                    GUI.Label(new Rect(rightPanel.x + 10, rightPanel.y + 68, panelW - 20, 20), "JAMMED! Press Y / R", _warningStyle);
                }
                else if (weapon.IsReloading)
                {
                    GUI.Label(new Rect(rightPanel.x + 10, rightPanel.y + 68, panelW - 20, 20), "RELOADING...", _smallStyle);
                }
            }

            // 8. Top-center hazards: Anomaly, Radiation, Bleeding
            float topY = 18.0f;
            if (_detectorSignal > 0.01f)
            {
                Rect detRect = new Rect(cx - 115.0f, topY, 230.0f, 34.0f);
                DrawRect(detRect, new Color(0.08f, 0.05f, 0.02f, 0.78f));
                GUI.Label(new Rect(detRect.x + 10, detRect.y + 4, 210, 18), "ANOMALY DETECTED", _warningStyle);
                DrawBar(new Rect(detRect.x + 10, detRect.y + 22, 210, 6), _detectorSignal, new Color(1.0f, 0.55f, 0.1f, 0.95f));
                topY += 40.0f;
            }

            if (radVisual > 0.03f)
            {
                Rect radRect = new Rect(cx - 115.0f, topY, 230.0f, 34.0f);
                DrawRect(radRect, new Color(0.09f, 0.10f, 0.02f, 0.80f));
                string radLabel = (playerStatus != null && playerStatus.ZoneRadiationIntensity > 0.02f)
                    ? "RADIATION ZONE!"
                    : "RADIATION SICKNESS [3/v]";
                GUI.Label(new Rect(radRect.x + 10, radRect.y + 4, 210, 18), radLabel, _radStyle);
                DrawBar(new Rect(radRect.x + 10, radRect.y + 22, 210, 6), radVisual, new Color(0.85f, 0.92f, 0.15f, 0.95f));
                topY += 40.0f;
            }

            if (isBleeding)
            {
                Rect bleedRect = new Rect(cx - 115.0f, topY, 230.0f, 28.0f);
                DrawRect(bleedRect, new Color(0.16f, 0.03f, 0.03f, 0.82f));
                GUI.Label(new Rect(bleedRect.x + 10, bleedRect.y + 4, 210, 20), "BLEEDING! BANDAGE [2 / >]", _warningStyle);
                topY += 34.0f;
            }

            if (isBurning)
            {
                Rect fireRect = new Rect(cx - 115.0f, topY, 230.0f, 28.0f);
                DrawRect(fireRect, new Color(0.20f, 0.07f, 0.02f, 0.84f));
                GUI.Label(new Rect(fireRect.x + 10, fireRect.y + 4, 210, 20), "THERMAL HAZARD!", _warningStyle);
            }

            // 9. Trader / Pickup prompt or action notification banner
            if (!menuOpen)
            {
                float promptY = h - 110.0f;
                if (TraderBunker.IsPlayerNearTrader)
                {
                    Rect tRect = new Rect(cx - 165.0f, promptY, 330.0f, 30.0f);
                    DrawRect(tRect, new Color(0.05f, 0.09f, 0.05f, 0.86f));
                    GUI.Label(tRect, "[A / E] Поговорить с торговцем", _promptStyle);
                }
                else if (_nearbyArtifact != null)
                {
                    Rect pRect = new Rect(cx - 155.0f, promptY, 310.0f, 30.0f);
                    DrawRect(pRect, new Color(0.04f, 0.08f, 0.05f, 0.84f));
                    GUI.Label(pRect, "[A / Enter] Take Artifact: " + _nearbyArtifact.displayName, _promptStyle);
                }
                else if (_nearbyPickup != null)
                {
                    Rect pRect = new Rect(cx - 155.0f, promptY, 310.0f, 30.0f);
                    DrawRect(pRect, new Color(0.04f, 0.08f, 0.05f, 0.84f));
                    GUI.Label(pRect, string.Format("[A / Enter] Take: {0} (x{1})", _nearbyPickup.displayName, _nearbyPickup.quantity), _promptStyle);
                }
                else if (_notificationTimer > 0.0f && !string.IsNullOrEmpty(_notificationText))
                {
                    Rect bRect = new Rect(cx - 165.0f, promptY, 330.0f, 30.0f);
                    DrawRect(bRect, new Color(0.05f, 0.11f, 0.06f, 0.82f));
                    GUI.Label(bRect, _notificationText, _promptStyle);
                }
            }
        }

        private void DrawRadiationOverlay(float w, float h, float level)
        {
            Color prev = GUI.color;
            float alpha = Mathf.Clamp(level * 0.22f, 0.03f, 0.26f);
            GUI.color = new Color(0.82f, 0.92f, 0.55f, alpha);
            float ox = (Time.time * 13.7f) % 1.0f;
            float oy = (Time.time * 19.3f) % 1.0f;
            GUI.DrawTextureWithTexCoords(
                new Rect(0, 0, w, h),
                _grainTex,
                new Rect(ox, oy, w / 96.0f, h / 96.0f)
            );

            float edge = Mathf.Lerp(18.0f, 52.0f, level);
            Color vig = new Color(0.06f, 0.09f, 0.02f, level * 0.42f);
            DrawRect(new Rect(0, 0, w, edge), vig);
            DrawRect(new Rect(0, h - edge, w, edge), vig);
            DrawRect(new Rect(0, edge, edge, h - edge * 2.0f), vig);
            DrawRect(new Rect(w - edge, edge, edge, h - edge * 2.0f), vig);
            GUI.color = prev;
        }

        private void EnsureStyles()
        {
            if (_labelStyle == null)
            {
                _labelStyle = new GUIStyle(GUI.skin.label);
                _labelStyle.fontSize = 13;
                _labelStyle.normal.textColor = new Color(0.88f, 0.90f, 0.82f, 1.0f);
            }

            if (_smallStyle == null)
            {
                _smallStyle = new GUIStyle(_labelStyle);
                _smallStyle.fontSize = 12;
            }

            if (_warningStyle == null)
            {
                _warningStyle = new GUIStyle(_smallStyle);
                _warningStyle.fontStyle = FontStyle.Bold;
                _warningStyle.normal.textColor = new Color(1.0f, 0.35f, 0.18f, 1.0f);
            }

            if (_radStyle == null)
            {
                _radStyle = new GUIStyle(_smallStyle);
                _radStyle.fontStyle = FontStyle.Bold;
                _radStyle.normal.textColor = new Color(0.92f, 0.96f, 0.22f, 1.0f);
            }

            if (_promptStyle == null)
            {
                _promptStyle = new GUIStyle(_smallStyle);
                _promptStyle.alignment = TextAnchor.MiddleCenter;
                _promptStyle.fontStyle = FontStyle.Bold;
                _promptStyle.normal.textColor = new Color(0.75f, 1.0f, 0.65f, 1.0f);
            }
        }

        private void DrawBar(Rect rect, float fill, Color fillColor)
        {
            DrawRect(rect, new Color(0.18f, 0.18f, 0.18f, 0.85f));
            Rect inner = new Rect(rect.x, rect.y, rect.width * Mathf.Clamp01(fill), rect.height);
            DrawRect(inner, fillColor);
        }

        private void DrawRect(Rect rect, Color color)
        {
            Color prev = GUI.color;
            GUI.color = color;
            GUI.DrawTexture(rect, _whiteTex);
            GUI.color = prev;
        }

        private static Texture2D CreateStaticGrainTexture(int size)
        {
            Texture2D tex = new Texture2D(size, size, TextureFormat.ARGB32, false);
            tex.wrapMode = TextureWrapMode.Repeat;
            tex.filterMode = FilterMode.Point;
            Color32[] pixels = new Color32[size * size];
            System.Random rng = new System.Random(1986);

            for (int i = 0; i < pixels.Length; i++)
            {
                byte v = (byte)rng.Next(60, 255);
                byte a = (byte)(rng.NextDouble() > 0.68 ? rng.Next(90, 220) : 12);
                pixels[i] = new Color32(v, v, v, a);
            }

            tex.SetPixels32(pixels);
            tex.Apply();
            return tex;
        }
    }
}
