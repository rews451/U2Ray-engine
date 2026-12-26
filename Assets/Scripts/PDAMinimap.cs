// Unity 5.3 / 5.4 (C# 4.0) — Xbox 360 target (zero second camera / zero RenderTexture / zero Update GC)
// S.T.A.L.K.E.R. PDA circular mini-radar rendered directly in OnGUI via 2D player-yaw rotation matrix:
// - Shows player at center + rotating North marker ("N")
// - Shows living Blind Dogs (when close or making noise/alerted) as red/amber blips
// - Shows revealed Artifacts as glowing green/cyan blips

using UnityEngine;

namespace StalkerRemake
{
    public class PDAMinimap
    {
        public float radarRange = 28.0f;
        public float screenSize = 138.0f;
        public float marginLeft = 20.0f;
        public float marginTop = 20.0f;

        private const int MaxBlips = 24;
        private readonly Vector3[] _mutantPositions = new Vector3[MaxBlips];
        private readonly bool[] _mutantAlerted = new bool[MaxBlips];
        private readonly Vector3[] _banditPositions = new Vector3[MaxBlips];
        private readonly bool[] _banditAlerted = new bool[MaxBlips];
        private readonly Vector3[] _artifactPositions = new Vector3[MaxBlips];

        private Texture2D _discTexture;
        private Texture2D _blipTexture;
        private GUIStyle _northStyle;
        private GUIStyle _countStyle;

        public void Initialize()
        {
            if (_discTexture == null)
            {
                _discTexture = CreateRadarDiscTexture(128);
            }
            if (_blipTexture == null)
            {
                _blipTexture = CreateCircleBlipTexture(8);
            }
        }

        public void Draw(Transform playerTransform)
        {
            if (playerTransform == null)
            {
                return;
            }

            Initialize();
            EnsureStyles();

            float radius = screenSize * 0.5f;
            float cx = marginLeft + radius;
            float cy = marginTop + radius;

            // 1. Circular PDA radar background disc
            Color prev = GUI.color;
            GUI.color = Color.white;
            GUI.DrawTexture(new Rect(marginLeft, marginTop, screenSize, screenSize), _discTexture);

            Vector3 playerPos = playerTransform.position;
            float yawRad = playerTransform.eulerAngles.y * Mathf.Deg2Rad;
            float cosYaw = Mathf.Cos(yawRad);
            float sinYaw = Mathf.Sin(yawRad);
            float usableRadius = radius - 10.0f;

            // 2. Rotating North ("N") indicator on rim
            float northRx = -sinYaw;
            float northRy = cosYaw;
            float nx = cx + northRx * (radius - 9.0f);
            float ny = cy - northRy * (radius - 9.0f);
            GUI.Label(new Rect(nx - 8.0f, ny - 8.0f, 16.0f, 16.0f), "N", _northStyle);

            // 3. Revealed Artifacts (bright green-cyan blips)
            int artCount = ArtifactItem.FillRevealedPositions(_artifactPositions, MaxBlips);
            for (int i = 0; i < artCount; i++)
            {
                DrawWorldBlip(
                    _artifactPositions[i],
                    playerPos,
                    cosYaw,
                    sinYaw,
                    cx,
                    cy,
                    usableRadius,
                    7.0f,
                    new Color(0.35f, 1.0f, 0.72f, 0.95f)
                );
            }

            // 4. Living Blind Dogs (shown when close or alerted/noisy)
            int dogCount = MutantAI.FillRadarBlips(playerPos, radarRange, _mutantPositions, _mutantAlerted, MaxBlips);
            for (int i = 0; i < dogCount; i++)
            {
                Color blipColor = _mutantAlerted[i]
                    ? new Color(1.0f, 0.22f, 0.16f, 0.98f)
                    : new Color(1.0f, 0.72f, 0.18f, 0.90f);
                DrawWorldBlip(
                    _mutantPositions[i],
                    playerPos,
                    cosYaw,
                    sinYaw,
                    cx,
                    cy,
                    usableRadius,
                    6.5f,
                    blipColor
                );
            }

            // 4b. Hostile Bandits (bright red blips when close or firing/alerted)
            int banditCount = BanditAI.FillRadarBlips(playerPos, radarRange, _banditPositions, _banditAlerted, MaxBlips);
            for (int i = 0; i < banditCount; i++)
            {
                Color bColor = _banditAlerted[i]
                    ? new Color(1.0f, 0.12f, 0.10f, 1.0f)
                    : new Color(0.92f, 0.28f, 0.22f, 0.92f);
                DrawWorldBlip(
                    _banditPositions[i],
                    playerPos,
                    cosYaw,
                    sinYaw,
                    cx,
                    cy,
                    usableRadius,
                    _banditAlerted[i] ? 7.5f : 6.5f,
                    bColor
                );
            }

            // 5. Player center blip + forward heading pip
            GUI.color = new Color(0.92f, 0.98f, 0.85f, 1.0f);
            GUI.DrawTexture(new Rect(cx - 3.5f, cy - 3.5f, 7.0f, 7.0f), _blipTexture);
            GUI.color = new Color(0.70f, 1.0f, 0.55f, 0.95f);
            GUI.DrawTexture(new Rect(cx - 1.5f, cy - 9.5f, 3.0f, 4.0f), _blipTexture);

            // 6. Compact contact counter badge on bottom-right rim (mutants + bandits)
            GUI.color = Color.white;
            GUI.Label(
                new Rect(marginLeft + screenSize - 28.0f, marginTop + screenSize - 20.0f, 26.0f, 18.0f),
                (dogCount + banditCount).ToString(),
                _countStyle
            );

            GUI.color = prev;
        }

        private void DrawWorldBlip(
            Vector3 worldPos,
            Vector3 playerPos,
            float cosYaw,
            float sinYaw,
            float cx,
            float cy,
            float usableRadius,
            float dotSize,
            Color color)
        {
            float dx = worldPos.x - playerPos.x;
            float dz = worldPos.z - playerPos.z;

            // Rotate world delta into player-facing frame (forward = +Y up on radar)
            float localX = dx * cosYaw - dz * sinYaw;
            float localZ = dx * sinYaw + dz * cosYaw;

            float normX = localX / radarRange;
            float normZ = localZ / radarRange;
            float mag = Mathf.Sqrt(normX * normX + normZ * normZ);
            if (mag > 1.0f)
            {
                return;
            }

            float px = cx + normX * usableRadius;
            float py = cy - normZ * usableRadius;

            GUI.color = color;
            GUI.DrawTexture(new Rect(px - dotSize * 0.5f, py - dotSize * 0.5f, dotSize, dotSize), _blipTexture);
        }

        private void EnsureStyles()
        {
            if (_northStyle == null)
            {
                _northStyle = new GUIStyle(GUI.skin.label);
                _northStyle.alignment = TextAnchor.MiddleCenter;
                _northStyle.fontSize = 10;
                _northStyle.fontStyle = FontStyle.Bold;
                _northStyle.normal.textColor = new Color(0.85f, 0.92f, 0.72f, 0.95f);
            }

            if (_countStyle == null)
            {
                _countStyle = new GUIStyle(GUI.skin.label);
                _countStyle.alignment = TextAnchor.MiddleCenter;
                _countStyle.fontSize = 11;
                _countStyle.fontStyle = FontStyle.Bold;
                _countStyle.normal.textColor = new Color(1.0f, 0.82f, 0.35f, 0.95f);
            }
        }

        private static Texture2D CreateRadarDiscTexture(int size)
        {
            Texture2D tex = new Texture2D(size, size, TextureFormat.ARGB32, false);
            tex.wrapMode = TextureWrapMode.Clamp;
            Color32[] pixels = new Color32[size * size];

            float half = size * 0.5f;
            float outerR = half - 1.0f;
            float bezelInner = outerR - 3.0f;
            float midRing = outerR * 0.52f;

            for (int y = 0; y < size; y++)
            {
                for (int x = 0; x < size; x++)
                {
                    float dx = (x + 0.5f) - half;
                    float dy = (y + 0.5f) - half;
                    float r = Mathf.Sqrt(dx * dx + dy * dy);

                    Color32 c = new Color32(0, 0, 0, 0);
                    if (r <= outerR)
                    {
                        if (r >= bezelInner)
                        {
                            // Olive-bronze PDA bezel ring
                            c = new Color32(105, 114, 88, 235);
                        }
                        else
                        {
                            // Dark tactical glass fill
                            c = new Color32(14, 22, 16, 198);

                            // Subtle range ring & cross axes
                            if (Mathf.Abs(r - midRing) < 0.85f || Mathf.Abs(dx) < 0.65f || Mathf.Abs(dy) < 0.65f)
                            {
                                c = new Color32(48, 72, 52, 210);
                            }
                        }
                    }

                    pixels[y * size + x] = c;
                }
            }

            tex.SetPixels32(pixels);
            tex.Apply();
            return tex;
        }

        private static Texture2D CreateCircleBlipTexture(int size)
        {
            Texture2D tex = new Texture2D(size, size, TextureFormat.ARGB32, false);
            tex.wrapMode = TextureWrapMode.Clamp;
            Color32[] pixels = new Color32[size * size];
            float half = size * 0.5f;
            float maxR = half - 0.5f;

            for (int y = 0; y < size; y++)
            {
                for (int x = 0; x < size; x++)
                {
                    float dx = (x + 0.5f) - half;
                    float dy = (y + 0.5f) - half;
                    float r = Mathf.Sqrt(dx * dx + dy * dy);
                    byte a = (r <= maxR) ? (byte)255 : (byte)0;
                    pixels[y * size + x] = new Color32(255, 255, 255, a);
                }
            }

            tex.SetPixels32(pixels);
            tex.Apply();
            return tex;
        }
    }
}
