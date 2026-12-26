// Unity 5.3 / 5.4 (C# 4.0) — Cross-platform Windows & Xbox 360 Quick Save/Load via PlayerPrefs
// - Quick Save: F5 or Xbox 360 Back/Select (JoystickButton6)
// - Quick Load: F9 or Xbox 360 Start (JoystickButton7)
// - Persists player position/rotation, vitals (HP, radiation, bleeding), inventory (RU, meds,
//   dog tails, artifacts), and AK-74 ammo/condition/jam state. Zero per-frame GC allocations.

using UnityEngine;

namespace StalkerRemake
{
    public class SaveSystem : MonoBehaviour
    {
        private const string Prefix = "StalkerRemake_QS_";
        private const string SettingsPrefix = "StalkerRemake_Cfg_";
        private const string KeyHasSave = Prefix + "HasSave";

        [Header("References")]
        public PlayerController360 playerController;
        public PlayerStatus playerStatus;
        public InventorySystem inventory;
        public BallisticsWeapon weapon;
        public StalkerHUD hud;

        [Header("Input")]
        public KeyCode saveKeyPC = KeyCode.F5;
        public KeyCode loadKeyPC = KeyCode.F9;
        public KeyCode saveButton360 = KeyCode.JoystickButton6; // Back / Select (tap = Save, Back + A = Load)
        public KeyCode loadComboButton360 = KeyCode.JoystickButton0; // A while holding Back

        private bool _backComboUsed;

        private void Awake()
        {
            if (playerController == null) playerController = GetComponent<PlayerController360>();
            if (playerStatus == null) playerStatus = GetComponent<PlayerStatus>();
            if (inventory == null) inventory = GetComponent<InventorySystem>();
            if (weapon == null) weapon = GetComponentInChildren<BallisticsWeapon>();
            if (hud == null) hud = GetComponent<StalkerHUD>();
        }

        private void Update()
        {
            if (TraderBunker.IsMenuOpen || SettingsMenu.IsMenuOpen)
            {
                return;
            }

            if (Input.GetKeyDown(saveKeyPC))
            {
                QuickSave();
                return;
            }

            if (Input.GetKeyDown(loadKeyPC))
            {
                QuickLoad();
                return;
            }

            // Xbox 360: hold Back + press A = Quick Load; tap Back alone = Quick Save (leaves Start free for Pause/Settings)
            if (Input.GetKey(saveButton360))
            {
                if (Input.GetKeyDown(loadComboButton360))
                {
                    _backComboUsed = true;
                    QuickLoad();
                }
            }
            else if (Input.GetKeyUp(saveButton360))
            {
                if (!_backComboUsed)
                {
                    QuickSave();
                }
                _backComboUsed = false;
            }
        }

        public static void SaveControlSettings(PlayerController360 controller)
        {
            if (controller == null)
            {
                return;
            }

            PlayerPrefs.SetFloat(SettingsPrefix + "MouseSens", controller.mouseSensitivity);
            PlayerPrefs.SetFloat(SettingsPrefix + "GamepadSens", controller.gamepadSensitivity);
            PlayerPrefs.SetInt(SettingsPrefix + "InvertMouseY", controller.invertMouseY ? 1 : 0);
            PlayerPrefs.SetInt(SettingsPrefix + "InvertStickY", controller.invertLookY ? 1 : 0);
            PlayerPrefs.Save();
        }

        public static void LoadControlSettings(PlayerController360 controller)
        {
            if (controller == null)
            {
                return;
            }

            if (PlayerPrefs.HasKey(SettingsPrefix + "MouseSens"))
            {
                controller.SetMouseSensitivity(PlayerPrefs.GetFloat(SettingsPrefix + "MouseSens", 2.0f));
            }
            if (PlayerPrefs.HasKey(SettingsPrefix + "GamepadSens"))
            {
                controller.SetGamepadSensitivity(PlayerPrefs.GetFloat(SettingsPrefix + "GamepadSens", 1.5f));
            }
            if (PlayerPrefs.HasKey(SettingsPrefix + "InvertMouseY"))
            {
                controller.invertMouseY = PlayerPrefs.GetInt(SettingsPrefix + "InvertMouseY", 0) == 1;
            }
            if (PlayerPrefs.HasKey(SettingsPrefix + "InvertStickY"))
            {
                controller.invertLookY = PlayerPrefs.GetInt(SettingsPrefix + "InvertStickY", 0) == 1;
            }
        }

        public void QuickSave()
        {
            Vector3 pos = transform.position;
            PlayerPrefs.SetInt(KeyHasSave, 1);
            PlayerPrefs.SetFloat(Prefix + "PosX", pos.x);
            PlayerPrefs.SetFloat(Prefix + "PosY", pos.y);
            PlayerPrefs.SetFloat(Prefix + "PosZ", pos.z);

            if (playerController != null)
            {
                PlayerPrefs.SetFloat(Prefix + "Yaw", playerController.Yaw);
                PlayerPrefs.SetFloat(Prefix + "Pitch", playerController.Pitch);
            }
            else
            {
                PlayerPrefs.SetFloat(Prefix + "Yaw", transform.eulerAngles.y);
                PlayerPrefs.SetFloat(Prefix + "Pitch", 0.0f);
            }

            if (playerStatus != null)
            {
                PlayerPrefs.SetFloat(Prefix + "Health", playerStatus.currentHealth);
                PlayerPrefs.SetFloat(Prefix + "Rad", playerStatus.accumulatedRadiation);
                PlayerPrefs.SetFloat(Prefix + "Bleed", playerStatus.bleedingLevel);
            }

            if (inventory != null)
            {
                PlayerPrefs.SetInt(Prefix + "Rubles", inventory.rubles);
                PlayerPrefs.SetInt(Prefix + "Medkits", inventory.medkits);
                PlayerPrefs.SetInt(Prefix + "Bandages", inventory.bandages);
                PlayerPrefs.SetInt(Prefix + "Antirads", inventory.antirads);
                PlayerPrefs.SetInt(Prefix + "DogTails", inventory.dogTails);
                PlayerPrefs.SetInt(Prefix + "Medusa", inventory.medusaArtifacts);
                PlayerPrefs.SetInt(Prefix + "Wrenched", inventory.wrenchedArtifacts);
            }

            if (weapon != null)
            {
                PlayerPrefs.SetInt(Prefix + "AmmoMag", weapon.ammoInMag);
                PlayerPrefs.SetInt(Prefix + "AmmoRes", weapon.reserveAmmo);
                PlayerPrefs.SetFloat(Prefix + "WeaponCond", weapon.condition);
                PlayerPrefs.SetInt(Prefix + "WeaponJam", weapon.IsJammed ? 1 : 0);
            }

            PlayerPrefs.Save();
            SoundManager.Instance.Play2D(SoundManager.Instance.FlashlightClickClip, 0.55f, 1.25f);

            if (hud != null)
            {
                hud.ShowNotification("ИГРА СОХРАНЕНА");
            }
        }

        public void QuickLoad()
        {
            if (PlayerPrefs.GetInt(KeyHasSave, 0) != 1)
            {
                SoundManager.Instance.Play2D(SoundManager.Instance.DryFireClip, 0.50f, 0.85f);
                if (hud != null)
                {
                    hud.ShowNotification("НЕТ СОХРАНЕНИЯ");
                }
                return;
            }

            Vector3 savedPos = new Vector3(
                PlayerPrefs.GetFloat(Prefix + "PosX", transform.position.x),
                PlayerPrefs.GetFloat(Prefix + "PosY", transform.position.y),
                PlayerPrefs.GetFloat(Prefix + "PosZ", transform.position.z)
            );
            float savedYaw = PlayerPrefs.GetFloat(Prefix + "Yaw", 0.0f);
            float savedPitch = PlayerPrefs.GetFloat(Prefix + "Pitch", 0.0f);

            if (playerController != null)
            {
                playerController.SetPose(savedPos, savedYaw, savedPitch);
            }
            else
            {
                transform.position = savedPos;
                transform.rotation = Quaternion.Euler(0.0f, savedYaw, 0.0f);
            }

            if (playerStatus != null)
            {
                playerStatus.currentHealth = Mathf.Clamp(
                    PlayerPrefs.GetFloat(Prefix + "Health", playerStatus.maxHealth),
                    1.0f,
                    playerStatus.maxHealth
                );
                playerStatus.accumulatedRadiation = Mathf.Max(0.0f, PlayerPrefs.GetFloat(Prefix + "Rad", 0.0f));
                playerStatus.bleedingLevel = Mathf.Clamp01(PlayerPrefs.GetFloat(Prefix + "Bleed", 0.0f));
            }

            if (inventory != null)
            {
                inventory.rubles = PlayerPrefs.GetInt(Prefix + "Rubles", inventory.rubles);
                inventory.medkits = PlayerPrefs.GetInt(Prefix + "Medkits", inventory.medkits);
                inventory.bandages = PlayerPrefs.GetInt(Prefix + "Bandages", inventory.bandages);
                inventory.antirads = PlayerPrefs.GetInt(Prefix + "Antirads", inventory.antirads);
                inventory.dogTails = PlayerPrefs.GetInt(Prefix + "DogTails", inventory.dogTails);
                inventory.medusaArtifacts = PlayerPrefs.GetInt(Prefix + "Medusa", inventory.medusaArtifacts);
                inventory.wrenchedArtifacts = PlayerPrefs.GetInt(Prefix + "Wrenched", inventory.wrenchedArtifacts);
            }

            if (weapon != null)
            {
                weapon.RestoreState(
                    PlayerPrefs.GetInt(Prefix + "AmmoMag", weapon.magazineSize),
                    PlayerPrefs.GetInt(Prefix + "AmmoRes", weapon.reserveAmmo),
                    PlayerPrefs.GetFloat(Prefix + "WeaponCond", 1.0f),
                    PlayerPrefs.GetInt(Prefix + "WeaponJam", 0) == 1
                );
            }

            SoundManager.Instance.Play2D(SoundManager.Instance.TradeCashClip, 0.60f, 1.05f);

            if (hud != null)
            {
                hud.ShowNotification("ЗАГРУЖЕНО");
            }
        }
    }
}
