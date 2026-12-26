// Unity 5.3 / 5.4 (C# 4.0) — Xbox 360 target (720p, zero per-frame object allocations)
// Sidorovich's Bunker Trader interaction zone & PDA-style console barter/repair menu:
// - Trigger prompt near Bunker_Sidorovich blast door: [A / E] Поговорить с торговцем
// - Console controls: D-Pad Up/Down (or Arrow Up/Down / W/S), A / Enter to confirm, B / Esc to close
// - Sell blind dog tails (+250 RU) & artifacts (+800 RU)
// - Buy 5.45x39 ammo (150 RU), Medkit AI-2 (200 RU), Bandage (80 RU), Antirad (250 RU), Weapon Repair (300 RU)

using UnityEngine;

namespace StalkerRemake
{
    public class TraderBunker : MonoBehaviour
    {
        private static bool _isMenuOpen;
        private static bool _isPlayerNearTrader;

        [Header("References")]
        public Transform playerTransform;
        public InventorySystem inventory;
        public BallisticsWeapon weapon;

        [Header("Interaction")]
        public float interactRadius = 3.4f;
        public string dpadYAxis = "DPadY";

        [Header("Prices (RU)")]
        public int priceSellDogTail = 250;
        public int priceSellArtifact = 800;
        public int priceBuyAmmo = 150;
        public int ammoPackAmount = 30;
        public int priceBuyMedkit = 200;
        public int priceBuyBandage = 80;
        public int priceBuyAntirad = 250;
        public int priceRepairWeapon = 300;

        private const int OptionCount = 7;
        private readonly string[] _optionLabels = new string[OptionCount];

        private int _selectedIndex;
        private float _prevDpadY;
        private string _statusMessage = "Выбирай, сталкер. Хлам не тащи.";
        private float _statusTimer;

        private Texture2D _whiteTex;
        private GUIStyle _titleStyle;
        private GUIStyle _rowStyle;
        private GUIStyle _selectedRowStyle;
        private GUIStyle _infoStyle;
        private GUIStyle _statusStyle;

        public static bool IsMenuOpen { get { return _isMenuOpen; } }
        public static bool IsPlayerNearTrader { get { return _isPlayerNearTrader; } }

        private void Awake()
        {
            _isMenuOpen = false;
            _isPlayerNearTrader = false;

            _whiteTex = new Texture2D(1, 1, TextureFormat.ARGB32, false);
            _whiteTex.SetPixel(0, 0, Color.white);
            _whiteTex.Apply();

            _optionLabels[0] = "Продать хвост слепого пса            +250 RU";
            _optionLabels[1] = "Продать артефакт (Медуза / Выверт)   +800 RU";
            _optionLabels[2] = "Купить патроны 5.45x39 (30 шт.)      -150 RU";
            _optionLabels[3] = "Купить аптечку AI-2                  -200 RU";
            _optionLabels[4] = "Купить бинт                           -80 RU";
            _optionLabels[5] = "Купить антирад                       -250 RU";
            _optionLabels[6] = "Чистка / ремонт автомата до 100%     -300 RU";
        }

        private void Start()
        {
            if (playerTransform == null)
            {
                PlayerController360 pc = FindObjectOfType<PlayerController360>();
                if (pc != null)
                {
                    playerTransform = pc.transform;
                }
            }

            if (playerTransform != null)
            {
                if (inventory == null) inventory = playerTransform.GetComponent<InventorySystem>();
                if (weapon == null) weapon = playerTransform.GetComponentInChildren<BallisticsWeapon>();
            }
        }

        private void OnDisable()
        {
            _isMenuOpen = false;
            _isPlayerNearTrader = false;
        }

        private void Update()
        {
            if (playerTransform == null)
            {
                return;
            }

            if (_statusTimer > 0.0f)
            {
                _statusTimer -= Time.deltaTime;
            }

            float dist = Vector3.Distance(transform.position, playerTransform.position);
            _isPlayerNearTrader = (dist <= interactRadius);

            if (!_isMenuOpen)
            {
                if (!SettingsMenu.IsMenuOpen && _isPlayerNearTrader && (Input.GetKeyDown(KeyCode.E) || Input.GetKeyDown(KeyCode.Return) || Input.GetKeyDown(KeyCode.JoystickButton0)))
                {
                    OpenMenu();
                }
                return;
            }

            // Close menu if player somehow moved away or pressed B / Esc
            if (!_isPlayerNearTrader || Input.GetKeyDown(KeyCode.Escape) || Input.GetKeyDown(KeyCode.JoystickButton1))
            {
                CloseMenu();
                return;
            }

            // Console navigation: D-Pad Up/Down or Arrow Up/Down or W/S
            float dpadY = SafeGetAxis(dpadYAxis);
            bool upPressed = (dpadY > 0.5f && _prevDpadY <= 0.5f)
                || Input.GetKeyDown(KeyCode.UpArrow)
                || Input.GetKeyDown(KeyCode.W);
            bool downPressed = (dpadY < -0.5f && _prevDpadY >= -0.5f)
                || Input.GetKeyDown(KeyCode.DownArrow)
                || Input.GetKeyDown(KeyCode.S);
            _prevDpadY = dpadY;

            if (upPressed)
            {
                _selectedIndex = (_selectedIndex - 1 + OptionCount) % OptionCount;
                PlayUiTick(1.12f);
            }
            else if (downPressed)
            {
                _selectedIndex = (_selectedIndex + 1) % OptionCount;
                PlayUiTick(0.95f);
            }

            if (Input.GetKeyDown(KeyCode.Return) || Input.GetKeyDown(KeyCode.Space) || Input.GetKeyDown(KeyCode.JoystickButton0))
            {
                ExecuteSelectedOption();
            }
        }

        private void OpenMenu()
        {
            _isMenuOpen = true;
            _selectedIndex = 0;
            _statusMessage = "Ну, здорово, Меченый. Что принес?";
            _statusTimer = 4.0f;
            PlayUiTick(1.2f);
        }

        private void CloseMenu()
        {
            _isMenuOpen = false;
            PlayUiTick(0.85f);
        }

        private void ExecuteSelectedOption()
        {
            if (inventory == null)
            {
                return;
            }

            switch (_selectedIndex)
            {
                case 0: // Sell blind dog tail
                    if (inventory.dogTails > 0)
                    {
                        inventory.dogTails--;
                        inventory.rubles += priceSellDogTail;
                        SetStatus("Хвост продан (+250 RU).");
                        PlayTradeSuccess();
                    }
                    else
                    {
                        SetStatus("Нет хвостов слепых псов на продажу.");
                        PlayUiTick(0.65f);
                    }
                    break;

                case 1: // Sell artifact (Medusa or Wrenched)
                    if (inventory.medusaArtifacts > 0)
                    {
                        inventory.medusaArtifacts--;
                        inventory.rubles += priceSellArtifact;
                        SetStatus("Артефакт «Медуза» продан (+800 RU).");
                        PlayTradeSuccess();
                    }
                    else if (inventory.wrenchedArtifacts > 0)
                    {
                        inventory.wrenchedArtifacts--;
                        inventory.rubles += priceSellArtifact;
                        SetStatus("Артефакт «Выверт» продан (+800 RU).");
                        PlayTradeSuccess();
                    }
                    else
                    {
                        SetStatus("Нет артефактов для продажи.");
                        PlayUiTick(0.65f);
                    }
                    break;

                case 2: // Buy 5.45x39 ammo
                    if (TrySpend(priceBuyAmmo))
                    {
                        if (weapon != null)
                        {
                            weapon.reserveAmmo += ammoPackAmount;
                        }
                        SetStatus("Куплено: 5.45x39 (30 шт.).");
                        PlayTradeSuccess();
                    }
                    break;

                case 3: // Buy Medkit AI-2
                    if (TrySpend(priceBuyMedkit))
                    {
                        inventory.medkits++;
                        SetStatus("Куплена аптечка AI-2.");
                        PlayTradeSuccess();
                    }
                    break;

                case 4: // Buy Bandage
                    if (TrySpend(priceBuyBandage))
                    {
                        inventory.bandages++;
                        SetStatus("Куплен бинт.");
                        PlayTradeSuccess();
                    }
                    break;

                case 5: // Buy Antirad
                    if (TrySpend(priceBuyAntirad))
                    {
                        inventory.antirads++;
                        SetStatus("Куплен антирад.");
                        PlayTradeSuccess();
                    }
                    break;

                case 6: // Clean & repair weapon to 100%
                    if (weapon == null)
                    {
                        SetStatus("Оружие не найдено.");
                        PlayUiTick(0.65f);
                    }
                    else if (weapon.Condition >= 0.995f && !weapon.IsJammed)
                    {
                        SetStatus("Ствол и так в идеальном состоянии.");
                        PlayUiTick(0.75f);
                    }
                    else if (TrySpend(priceRepairWeapon))
                    {
                        weapon.RepairFull();
                        SetStatus("Автомат вычищен и отремонтирован (100%).");
                        PlayTradeSuccess();
                    }
                    break;
            }
        }

        private bool TrySpend(int cost)
        {
            if (inventory.rubles < cost)
            {
                SetStatus("Недостаточно рублей!");
                PlayUiTick(0.6f);
                return false;
            }

            inventory.rubles -= cost;
            return true;
        }

        private void SetStatus(string text)
        {
            _statusMessage = text;
            _statusTimer = 3.5f;
        }

        private void PlayTradeSuccess()
        {
            SoundManager sm = SoundManager.Instance;
            sm.Play2D(sm.TradeCashClip, 0.72f, 1.0f);
        }

        private void PlayUiTick(float pitch)
        {
            SoundManager sm = SoundManager.Instance;
            sm.Play2D(sm.FlashlightClickClip, 0.45f, pitch);
        }

        private void OnGUI()
        {
            if (!_isMenuOpen)
            {
                return;
            }

            EnsureStyles();

            float w = Screen.width;
            float h = Screen.height;
            float boxW = 540.0f;
            float boxH = 390.0f;
            float x = (w - boxW) * 0.5f;
            float y = (h - boxH) * 0.5f;

            // Dim background + PDA panel frame
            DrawRect(new Rect(0, 0, w, h), new Color(0.0f, 0.0f, 0.0f, 0.52f));
            DrawRect(new Rect(x - 3, y - 3, boxW + 6, boxH + 6), new Color(0.42f, 0.46f, 0.34f, 0.92f));
            DrawRect(new Rect(x, y, boxW, boxH), new Color(0.06f, 0.08f, 0.06f, 0.94f));

            // Header bar
            DrawRect(new Rect(x, y, boxW, 38.0f), new Color(0.11f, 0.15f, 0.10f, 0.96f));
            GUI.Label(new Rect(x + 14, y + 8, boxW - 28, 24), "КПК // БУНКЕР ТОРГОВЦА (КОРДОН)", _titleStyle);

            // Balance & trophy summary strip
            int ru = inventory != null ? inventory.rubles : 0;
            int tails = inventory != null ? inventory.dogTails : 0;
            int arts = inventory != null ? (inventory.medusaArtifacts + inventory.wrenchedArtifacts) : 0;
            int condPct = weapon != null ? Mathf.RoundToInt(weapon.Condition * 100.0f) : 100;

            string summary = string.Format(
                "БАЛАНС: {0} RU   |   Хвосты: {1}   |   Артефакты: {2}   |   АК-74: {3}%",
                ru, tails, arts, condPct
            );
            GUI.Label(new Rect(x + 14, y + 46, boxW - 28, 22), summary, _infoStyle);
            DrawRect(new Rect(x + 12, y + 72, boxW - 24, 1.0f), new Color(0.32f, 0.38f, 0.28f, 0.8f));

            // Trade / Repair option rows
            float rowY = y + 84.0f;
            float rowH = 32.0f;
            for (int i = 0; i < OptionCount; i++)
            {
                Rect r = new Rect(x + 14, rowY + i * (rowH + 4.0f), boxW - 28, rowH);
                bool selected = (i == _selectedIndex);
                if (selected)
                {
                    DrawRect(r, new Color(0.22f, 0.34f, 0.18f, 0.88f));
                }
                else
                {
                    DrawRect(r, new Color(0.09f, 0.11f, 0.09f, 0.65f));
                }

                string prefix = selected ? "> " : "  ";
                GUI.Label(new Rect(r.x + 10, r.y + 6, r.width - 20, 22), prefix + _optionLabels[i], selected ? _selectedRowStyle : _rowStyle);
            }

            // Status / Trader voice line + footer controls hint
            Rect statusRect = new Rect(x + 14, y + boxH - 54.0f, boxW - 28, 22.0f);
            GUI.Label(statusRect, _statusMessage, _statusStyle);

            DrawRect(new Rect(x, y + boxH - 28.0f, boxW, 28.0f), new Color(0.09f, 0.12f, 0.08f, 0.95f));
            GUI.Label(
                new Rect(x + 14, y + boxH - 24.0f, boxW - 28, 22),
                "[D-Pad / Стрелки] Выбор   |   [A / Enter] Купить-Продать   |   [B / Esc] Выход",
                _infoStyle
            );
        }

        private void EnsureStyles()
        {
            if (_titleStyle == null)
            {
                _titleStyle = new GUIStyle(GUI.skin.label);
                _titleStyle.fontSize = 15;
                _titleStyle.fontStyle = FontStyle.Bold;
                _titleStyle.normal.textColor = new Color(0.88f, 0.95f, 0.72f, 1.0f);
            }

            if (_rowStyle == null)
            {
                _rowStyle = new GUIStyle(GUI.skin.label);
                _rowStyle.fontSize = 13;
                _rowStyle.normal.textColor = new Color(0.82f, 0.86f, 0.78f, 1.0f);
            }

            if (_selectedRowStyle == null)
            {
                _selectedRowStyle = new GUIStyle(_rowStyle);
                _selectedRowStyle.fontStyle = FontStyle.Bold;
                _selectedRowStyle.normal.textColor = new Color(1.0f, 0.96f, 0.62f, 1.0f);
            }

            if (_infoStyle == null)
            {
                _infoStyle = new GUIStyle(GUI.skin.label);
                _infoStyle.fontSize = 12;
                _infoStyle.normal.textColor = new Color(0.70f, 0.78f, 0.65f, 1.0f);
            }

            if (_statusStyle == null)
            {
                _statusStyle = new GUIStyle(_infoStyle);
                _statusStyle.fontStyle = FontStyle.Bold;
                _statusStyle.normal.textColor = new Color(0.95f, 0.80f, 0.35f, 1.0f);
            }
        }

        private void DrawRect(Rect rect, Color color)
        {
            Color prev = GUI.color;
            GUI.color = color;
            GUI.DrawTexture(rect, _whiteTex);
            GUI.color = prev;
        }

        private static float SafeGetAxis(string axisName)
        {
            if (string.IsNullOrEmpty(axisName))
            {
                return 0.0f;
            }
            try
            {
                return Input.GetAxis(axisName);
            }
            catch
            {
                return 0.0f;
            }
        }

        private void OnDrawGizmosSelected()
        {
            Gizmos.color = new Color(0.4f, 0.95f, 0.45f, 0.5f);
            Gizmos.DrawWireSphere(transform.position, interactRadius);
        }
    }
}
