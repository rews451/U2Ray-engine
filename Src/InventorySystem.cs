// Unity 5.3 / 5.4 (C# 4.0) — Xbox 360 target (512 MB RAM, zero combat GC allocations)
// Fixed-slot consumable & loot inventory:
// - Medkit  (D-Pad Left  / Key 1): +50 HP, slight bleeding reduction
// - Bandage (D-Pad Right / Key 2): stops bleeding + +15 HP
// - Antirad (D-Pad Down  / Key 3): clears 75 accumulated radiation
// - 5.45x39 ammo adds directly to BallisticsWeapon.reserveAmmo
// - Blind Dog Tail trophy count

using UnityEngine;

namespace StalkerRemake
{
    public class InventorySystem : MonoBehaviour
    {
        [Header("References")]
        public PlayerStatus playerStatus;
        public BallisticsWeapon weapon;
        public StalkerHUD hud;

        [Header("Input (Xbox 360 D-Pad)")]
        public string dpadXAxis = "DPadX";
        public string dpadYAxis = "DPadY";

        [Header("Fixed Consumable Slots & Economy")]
        public int rubles = 350;
        public int medkits = 2;
        public int bandages = 2;
        public int antirads = 1;
        public int dogTails = 0;
        public int medusaArtifacts = 0;
        public int wrenchedArtifacts = 0;

        [Header("Consumable Effects")]
        public float medkitHeal = 50.0f;
        public float bandageHeal = 15.0f;
        public float antiradClear = 75.0f;
        public float useCooldown = 0.55f;

        private float _nextUseTime;
        private float _prevDpadX;
        private float _prevDpadY;

        private void Awake()
        {
            if (playerStatus == null) playerStatus = GetComponent<PlayerStatus>();
            if (weapon == null) weapon = GetComponentInChildren<BallisticsWeapon>();
            if (hud == null) hud = GetComponent<StalkerHUD>();
        }

        private void Update()
        {
            if (TraderBunker.IsMenuOpen || SettingsMenu.IsMenuOpen)
            {
                return;
            }

            float dpadX = SafeGetAxis(dpadXAxis);
            float dpadY = SafeGetAxis(dpadYAxis);

            bool dpadLeftPressed = (dpadX < -0.5f) && (_prevDpadX >= -0.5f);
            bool dpadRightPressed = (dpadX > 0.5f) && (_prevDpadX <= 0.5f);
            bool dpadDownPressed = (dpadY < -0.5f) && (_prevDpadY >= -0.5f);

            _prevDpadX = dpadX;
            _prevDpadY = dpadY;

            if (Time.time < _nextUseTime)
            {
                return;
            }

            if (dpadLeftPressed || Input.GetKeyDown(KeyCode.Alpha1))
            {
                UseMedkit();
            }
            else if (dpadRightPressed || Input.GetKeyDown(KeyCode.Alpha2))
            {
                UseBandage();
            }
            else if (dpadDownPressed || Input.GetKeyDown(KeyCode.Alpha3))
            {
                UseAntirad();
            }
        }

        public bool UseMedkit()
        {
            if (medkits <= 0 || playerStatus == null)
            {
                NotifyHud("NO MEDKITS LEFT");
                return false;
            }

            if (playerStatus.currentHealth >= playerStatus.maxHealth - 0.5f && !playerStatus.IsBleeding)
            {
                NotifyHud("HEALTH IS ALREADY FULL");
                return false;
            }

            medkits--;
            _nextUseTime = Time.time + useCooldown;
            playerStatus.Heal(medkitHeal);
            playerStatus.bleedingLevel = Mathf.Max(0.0f, playerStatus.bleedingLevel - 0.35f);
            PlayConsumeSound(1.0f);
            NotifyHud("USED MEDKIT (+50 HP)");
            return true;
        }

        public bool UseBandage()
        {
            if (bandages <= 0 || playerStatus == null)
            {
                NotifyHud("NO BANDAGES LEFT");
                return false;
            }

            if (!playerStatus.IsBleeding && playerStatus.currentHealth >= playerStatus.maxHealth - 0.5f)
            {
                NotifyHud("NO BLEEDING TO STOP");
                return false;
            }

            bandages--;
            _nextUseTime = Time.time + useCooldown;
            playerStatus.StopBleeding(bandageHeal);
            PlayConsumeSound(1.15f);
            NotifyHud("USED BANDAGE (BLEEDING STOPPED)");
            return true;
        }

        public bool UseAntirad()
        {
            if (antirads <= 0 || playerStatus == null)
            {
                NotifyHud("NO ANTIRAD LEFT");
                return false;
            }

            if (playerStatus.accumulatedRadiation <= 0.5f)
            {
                NotifyHud("NO RADIATION DOSE");
                return false;
            }

            antirads--;
            _nextUseTime = Time.time + useCooldown;
            playerStatus.ReduceRadiation(antiradClear);
            PlayConsumeSound(0.88f);
            NotifyHud("USED ANTIRAD (-75 RAD)");
            return true;
        }

        public void AddItem(PickupItem.PickupKind kind, int amount)
        {
            if (amount <= 0)
            {
                return;
            }

            switch (kind)
            {
                case PickupItem.PickupKind.Medkit:
                    medkits += amount;
                    NotifyHud("PICKED UP: MEDKIT");
                    break;
                case PickupItem.PickupKind.Bandage:
                    bandages += amount;
                    NotifyHud("PICKED UP: BANDAGE");
                    break;
                case PickupItem.PickupKind.Antirad:
                    antirads += amount;
                    NotifyHud("PICKED UP: ANTIRAD");
                    break;
                case PickupItem.PickupKind.Ammo545:
                    if (weapon != null)
                    {
                        weapon.reserveAmmo += amount;
                    }
                    NotifyHud("PICKED UP: 5.45x39 AMMO");
                    break;
                case PickupItem.PickupKind.BlindDogTail:
                    dogTails += amount;
                    NotifyHud("LOOTED: BLIND DOG TAIL");
                    break;
            }

            PlayConsumeSound(1.25f);
        }

        public void AddArtifact(ArtifactItem.ArtifactKind kind)
        {
            if (kind == ArtifactItem.ArtifactKind.Medusa)
            {
                medusaArtifacts++;
            }
            else
            {
                wrenchedArtifacts++;
            }
        }

        private void PlayConsumeSound(float pitch)
        {
            SoundManager sm = SoundManager.Instance;
            sm.Play2D(sm.ItemUseClip, 0.65f, pitch);
        }

        private void NotifyHud(string message)
        {
            if (hud != null)
            {
                hud.ShowNotification(message);
            }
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
