// Unity 5.3 / 5.4 (C# 4.0) — Xbox 360 & PC Pause / Controls Settings Menu (zero per-frame GC)
// Opened via Esc / Tab (PC) or Start (JoystickButton7 on Xbox 360) when Trader menu is closed.
// Controls: D-Pad / Arrows (Up/Down to select, Left/Right to adjust, A/Enter to toggle, B/Esc/Start to close).
// Persists Mouse Sensitivity, Gamepad Sensitivity, Invert Mouse Y, and Invert Stick Y via SaveSystem (PlayerPrefs).

using UnityEngine;

namespace StalkerRemake
{
    public class SettingsMenu : MonoBehaviour
    {
        private static bool _isMenuOpen;

        [Header("References")]
        public PlayerController360 playerController;
        public StalkerHUD hud;

        [Header("Input")]
        public string dpadXAxis = "DPadX";
        public string dpadYAxis = "DPadY";

        private const int RowCount = 5;
        private int _selectedRow;
        private float _prevDpadX;
        private float _prevDpadY;
        private float _nextRepeatTime;

        private Texture2D _whiteTex;
        private GUIStyle _titleStyle;
        private GUIStyle _rowStyle;
        private GUIStyle _selectedRowStyle;
        private GUIStyle _valueStyle;
        private GUIStyle _hintStyle;

        public static bool IsMenuOpen { get { return _isMenuOpen; } }

        private void Awake()
        {
            _isMenuOpen = false;
            if (playerController == null) playerController = GetComponent<PlayerController360>();
            if (hud == null) hud = GetComponent<StalkerHUD>();

            _whiteTex = new Texture2D(1, 1, TextureFormat.ARGB32, false);
            _whiteTex.SetPixel(0, 0, Color.white);
            _whiteTex.Apply();
        }

        private void Start()
        {
            if (playerController != null)
            {
                SaveSystem.LoadControlSettings(playerController);
            }
        }

        private void OnDisable()
        {
            _isMenuOpen = false;
        }

        private void Update()
        {
            // Never overlap with Sidorovich's trader menu
            if (TraderBunker.IsMenuOpen)
            {
                _isMenuOpen = false;
                return;
            }

            bool togglePressed = Input.GetKeyDown(KeyCode.Escape)
                || Input.GetKeyDown(KeyCode.Tab)
                || Input.GetKeyDown(KeyCode.JoystickButton7); // Start

            if (!_isMenuOpen)
            {
                if (togglePressed)
                {
                    OpenMenu();
                }
                return;
            }

            if (togglePressed || Input.GetKeyDown(KeyCode.JoystickButton1)) // B
            {
                CloseAndSave();
                return;
            }

            float dpadX = SafeGetAxis(dpadXAxis);
            float dpadY = SafeGetAxis(dpadYAxis);

            bool upPressed = (dpadY > 0.5f && _prevDpadY <= 0.5f)
                || Input.GetKeyDown(KeyCode.UpArrow)
                || Input.GetKeyDown(KeyCode.W);
            bool downPressed = (dpadY < -0.5f && _prevDpadY >= -0.5f)
                || Input.GetKeyDown(KeyCode.DownArrow)
                || Input.GetKeyDown(KeyCode.S);

            bool leftEdge = (dpadX < -0.5f && _prevDpadX >= -0.5f)
                || Input.GetKeyDown(KeyCode.LeftArrow)
                || Input.GetKeyDown(KeyCode.A);
            bool rightEdge = (dpadX > 0.5f && _prevDpadX <= 0.5f)
                || Input.GetKeyDown(KeyCode.RightArrow)
                || Input.GetKeyDown(KeyCode.D);

            // Allow smooth hold-repeat for sensitivity sliders
            bool leftHeld = (dpadX < -0.5f || Input.GetKey(KeyCode.LeftArrow) || Input.GetKey(KeyCode.A)) && Time.time >= _nextRepeatTime;
            bool rightHeld = (dpadX > 0.5f || Input.GetKey(KeyCode.RightArrow) || Input.GetKey(KeyCode.D)) && Time.time >= _nextRepeatTime;

            _prevDpadX = dpadX;
            _prevDpadY = dpadY;

            if (upPressed)
            {
                _selectedRow = (_selectedRow - 1 + RowCount) % RowCount;
                PlayTick(1.12f);
            }
            else if (downPressed)
            {
                _selectedRow = (_selectedRow + 1) % RowCount;
                PlayTick(0.95f);
            }

            bool confirmPressed = Input.GetKeyDown(KeyCode.Return)
                || Input.GetKeyDown(KeyCode.Space)
                || Input.GetKeyDown(KeyCode.JoystickButton0); // A

            if (leftEdge)
            {
                AdjustCurrentRow(-1);
                _nextRepeatTime = Time.time + 0.28f;
            }
            else if (rightEdge)
            {
                AdjustCurrentRow(1);
                _nextRepeatTime = Time.time + 0.28f;
            }
            else if (leftHeld && _selectedRow <= 1)
            {
                AdjustCurrentRow(-1);
                _nextRepeatTime = Time.time + 0.09f;
            }
            else if (rightHeld && _selectedRow <= 1)
            {
                AdjustCurrentRow(1);
                _nextRepeatTime = Time.time + 0.09f;
            }
            else if (confirmPressed)
            {
                if (_selectedRow == 2 || _selectedRow == 3)
                {
                    AdjustCurrentRow(1);
                }
                else if (_selectedRow == 4)
                {
                    CloseAndSave();
                }
            }
        }

        private void OpenMenu()
        {
            _isMenuOpen = true;
            _selectedRow = 0;
            PlayTick(1.18f);
        }

        private void CloseAndSave()
        {
            _isMenuOpen = false;
            if (playerController != null)
            {
                SaveSystem.SaveControlSettings(playerController);
            }
            PlayTick(0.85f);
        }

        private void AdjustCurrentRow(int dir)
        {
            if (playerController == null)
            {
                return;
            }

            switch (_selectedRow)
            {
                case 0: // Mouse Sensitivity (0.5 - 5.0)
                    playerController.SetMouseSensitivity(playerController.mouseSensitivity + dir * 0.25f);
                    PlayTick(dir > 0 ? 1.1f : 0.9f);
                    break;
                case 1: // Gamepad Sensitivity (0.5 - 5.0)
                    playerController.SetGamepadSensitivity(playerController.gamepadSensitivity + dir * 0.25f);
                    PlayTick(dir > 0 ? 1.1f : 0.9f);
                    break;
                case 2: // Invert Mouse Y
                    playerController.invertMouseY = !playerController.invertMouseY;
                    PlayTick(1.05f);
                    break;
                case 3: // Invert Right Stick Y
                    playerController.invertLookY = !playerController.invertLookY;
                    PlayTick(1.05f);
                    break;
            }
        }

        private void OnGUI()
        {
            if (!_isMenuOpen || playerController == null)
            {
                return;
            }

            EnsureStyles();

            float w = Screen.width;
            float h = Screen.height;
            float boxW = 500.0f;
            float boxH = 326.0f;
            float x = (w - boxW) * 0.5f;
            float y = (h - boxH) * 0.5f;

            DrawRect(new Rect(0, 0, w, h), new Color(0.0f, 0.0f, 0.0f, 0.56f));
            DrawRect(new Rect(x - 3, y - 3, boxW + 6, boxH + 6), new Color(0.42f, 0.46f, 0.34f, 0.92f));
            DrawRect(new Rect(x, y, boxW, boxH), new Color(0.06f, 0.08f, 0.06f, 0.94f));

            // Header
            DrawRect(new Rect(x, y, boxW, 38.0f), new Color(0.11f, 0.15f, 0.10f, 0.96f));
            GUI.Label(new Rect(x + 14, y + 8, boxW - 28, 24), "ПАУЗА // НАСТРОЙКИ УПРАВЛЕНИЯ", _titleStyle);

            float rowY = y + 54.0f;
            float rowH = 38.0f;
            float rowStep = 44.0f;

            // Row 0: Mouse Sensitivity
            DrawSliderRow(x, rowY + rowStep * 0, boxW, rowH, 0, "Чувствительность мыши", playerController.mouseSensitivity, 0.5f, 5.0f);

            // Row 1: Gamepad Sensitivity
            DrawSliderRow(x, rowY + rowStep * 1, boxW, rowH, 1, "Чувствительность геймпада", playerController.gamepadSensitivity, 0.5f, 5.0f);

            // Row 2: Invert Mouse Y
            DrawToggleRow(x, rowY + rowStep * 2, boxW, rowH, 2, "Инверсия мыши Y", playerController.invertMouseY);

            // Row 3: Invert Stick Y
            DrawToggleRow(x, rowY + rowStep * 3, boxW, rowH, 3, "Инверсия стика Y", playerController.invertLookY);

            // Row 4: Resume
            DrawActionRow(x, rowY + rowStep * 4, boxW, rowH, 4, "Продолжить игру (сохранить настройки)");

            // Footer hints
            DrawRect(new Rect(x, y + boxH - 28.0f, boxW, 28.0f), new Color(0.09f, 0.12f, 0.08f, 0.95f));
            GUI.Label(
                new Rect(x + 12, y + boxH - 24.0f, boxW - 24, 22),
                "[D-Pad / Стрелки] Изменить   |   [F5 / Back] Сохранить   |   [Esc / Start] Закрыть",
                _hintStyle
            );
        }

        private void DrawSliderRow(float boxX, float y, float boxW, float h, int idx, string label, float val, float minVal, float maxVal)
        {
            bool sel = (_selectedRow == idx);
            Rect r = new Rect(boxX + 14, y, boxW - 28, h);
            DrawRect(r, sel ? new Color(0.22f, 0.34f, 0.18f, 0.88f) : new Color(0.09f, 0.11f, 0.09f, 0.65f));

            GUI.Label(new Rect(r.x + 10, r.y + 8, 235, 22), (sel ? "> " : "  ") + label, sel ? _selectedRowStyle : _rowStyle);

            // Slider bar
            float barX = r.x + 250.0f;
            float barW = 148.0f;
            float norm = Mathf.Clamp01((val - minVal) / (maxVal - minVal));
            DrawRect(new Rect(barX, r.y + 14, barW, 10), new Color(0.18f, 0.20f, 0.18f, 0.95f));
            DrawRect(new Rect(barX, r.y + 14, barW * norm, 10), sel ? new Color(0.95f, 0.86f, 0.32f, 0.95f) : new Color(0.55f, 0.78f, 0.45f, 0.95f));

            GUI.Label(new Rect(r.x + r.width - 66, r.y + 8, 56, 22), val.ToString("F2"), _valueStyle);
        }

        private void DrawToggleRow(float boxX, float y, float boxW, float h, int idx, string label, bool enabled)
        {
            bool sel = (_selectedRow == idx);
            Rect r = new Rect(boxX + 14, y, boxW - 28, h);
            DrawRect(r, sel ? new Color(0.22f, 0.34f, 0.18f, 0.88f) : new Color(0.09f, 0.11f, 0.09f, 0.65f));

            GUI.Label(new Rect(r.x + 10, r.y + 8, 280, 22), (sel ? "> " : "  ") + label, sel ? _selectedRowStyle : _rowStyle);
            GUI.Label(new Rect(r.x + r.width - 110, r.y + 8, 96, 22), enabled ? "< ВКЛ >" : "< ВЫКЛ >", _valueStyle);
        }

        private void DrawActionRow(float boxX, float y, float boxW, float h, int idx, string label)
        {
            bool sel = (_selectedRow == idx);
            Rect r = new Rect(boxX + 14, y, boxW - 28, h);
            DrawRect(r, sel ? new Color(0.24f, 0.38f, 0.20f, 0.92f) : new Color(0.10f, 0.13f, 0.10f, 0.72f));
            GUI.Label(new Rect(r.x + 10, r.y + 8, r.width - 20, 22), (sel ? "> " : "  ") + label, sel ? _selectedRowStyle : _rowStyle);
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

            if (_valueStyle == null)
            {
                _valueStyle = new GUIStyle(_selectedRowStyle);
                _valueStyle.alignment = TextAnchor.MiddleRight;
            }

            if (_hintStyle == null)
            {
                _hintStyle = new GUIStyle(GUI.skin.label);
                _hintStyle.fontSize = 11;
                _hintStyle.normal.textColor = new Color(0.70f, 0.78f, 0.65f, 1.0f);
            }
        }

        private void DrawRect(Rect rect, Color color)
        {
            Color prev = GUI.color;
            GUI.color = color;
            GUI.DrawTexture(rect, _whiteTex);
            GUI.color = prev;
        }

        private void PlayTick(float pitch)
        {
            SoundManager.Instance.Play2D(SoundManager.Instance.FlashlightClickClip, 0.42f, pitch);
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
    }
}
