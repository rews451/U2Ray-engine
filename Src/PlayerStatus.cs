// Unity 5.3 / 5.4 (C# 4.0) — Xbox 360 target (zero per-frame GC allocation)
// Player vitals model inspired by X-Ray Engine:
// - Health + damage hit flash + respawn
// - Accumulated radiation dose (0..100) from RadiationZone that keeps draining HP
//   until treated with Antirad or Medusa artifact
// - Bleeding (0..1) caused by mutant bites, draining HP until stopped by Bandage

using UnityEngine;

namespace StalkerRemake
{
    public class PlayerStatus : MonoBehaviour
    {
        [Header("Health")]
        public float maxHealth = 100.0f;
        public float currentHealth = 100.0f;

        [Header("Accumulated Radiation")]
        public float maxRadiation = 100.0f;
        public float accumulatedRadiation = 0.0f;
        public float radAccumulationPerSec = 18.0f;
        public float accumulatedRadMaxDps = 4.5f;
        public float naturalRadDecayPerSec = 0.35f;

        [Header("Bleeding")]
        [Range(0.0f, 1.0f)]
        public float bleedingLevel = 0.0f;
        public float maxBleedDps = 6.0f;
        public float naturalBleedDecayPerSec = 0.015f;

        private float _damageFlashAlpha;
        private float _burnFlashAlpha;
        private float _zoneRadiationIntensity;
        private Vector3 _spawnPosition;

        public float HealthNormalized
        {
            get { return maxHealth > 0.0f ? Mathf.Clamp01(currentHealth / maxHealth) : 0.0f; }
        }

        public float RadiationNormalized
        {
            get { return maxRadiation > 0.0f ? Mathf.Clamp01(accumulatedRadiation / maxRadiation) : 0.0f; }
        }

        public float ZoneRadiationIntensity
        {
            get { return _zoneRadiationIntensity; }
        }

        public float EffectiveRadiationVisual
        {
            get { return Mathf.Max(_zoneRadiationIntensity, RadiationNormalized * 0.75f); }
        }

        public float DamageFlashAlpha
        {
            get { return _damageFlashAlpha; }
        }

        public float BurnFlashAlpha
        {
            get { return _burnFlashAlpha; }
        }

        public bool IsBurning
        {
            get { return _burnFlashAlpha > 0.08f; }
        }

        public bool IsBleeding
        {
            get { return bleedingLevel > 0.02f; }
        }

        private void Awake()
        {
            _spawnPosition = transform.position;
            currentHealth = Mathf.Clamp(currentHealth, 1.0f, maxHealth);
        }

        private void Update()
        {
            float dt = Time.deltaTime;
            if (dt <= 0.0f)
            {
                return;
            }

            if (_damageFlashAlpha > 0.0f)
            {
                _damageFlashAlpha = Mathf.Max(0.0f, _damageFlashAlpha - dt * 1.8f);
            }

            if (_burnFlashAlpha > 0.0f)
            {
                _burnFlashAlpha = Mathf.Max(0.0f, _burnFlashAlpha - dt * 2.2f);
            }

            // 1. Sample surrounding RadiationZones
            float acuteZoneDps;
            _zoneRadiationIntensity = RadiationZone.QueryRadiation(transform.position, out acuteZoneDps);
            if (_zoneRadiationIntensity > 0.01f)
            {
                accumulatedRadiation = Mathf.Min(
                    maxRadiation,
                    accumulatedRadiation + _zoneRadiationIntensity * radAccumulationPerSec * dt
                );
                ApplyDirectDrain(acuteZoneDps * dt);
            }
            else if (accumulatedRadiation > 0.0f)
            {
                accumulatedRadiation = Mathf.Max(0.0f, accumulatedRadiation - naturalRadDecayPerSec * dt);
            }

            // 2. Accumulated radiation dose slowly eats health until cured
            if (accumulatedRadiation > 2.0f)
            {
                float radFrac = RadiationNormalized;
                ApplyDirectDrain(radFrac * accumulatedRadMaxDps * dt);
            }

            // 3. Bleeding drain from mutant bites
            if (bleedingLevel > 0.01f)
            {
                ApplyDirectDrain(bleedingLevel * maxBleedDps * dt);
                bleedingLevel = Mathf.Max(0.0f, bleedingLevel - naturalBleedDecayPerSec * dt);
            }
        }

        /// <summary>
        /// Standard damage entry point (called via SendMessage from AnomalyZone / projectiles).
        /// </summary>
        public void TakeDamage(float amount)
        {
            if (amount <= 0.0f)
            {
                return;
            }

            currentHealth = Mathf.Max(0.0f, currentHealth - amount);
            _damageFlashAlpha = Mathf.Clamp01(_damageFlashAlpha + 0.55f);

            if (currentHealth <= 0.0f)
            {
                Respawn();
            }
        }

        /// <summary>
        /// Mutant bite damage with probability of inflicting bleeding.
        /// </summary>
        public void TakeBiteDamage(float amount, float bleedChance, float bleedSeverity)
        {
            TakeDamage(amount);
            if (currentHealth > 0.0f && Random.value <= bleedChance)
            {
                bleedingLevel = Mathf.Clamp01(bleedingLevel + bleedSeverity);
            }
        }

        /// <summary>
        /// Continuous thermal burn damage (e.g. standing in a campfire).
        /// </summary>
        public void TakeBurnDamage(float amount)
        {
            if (amount <= 0.0f)
            {
                return;
            }

            _burnFlashAlpha = Mathf.Clamp01(_burnFlashAlpha + 0.35f);
            ApplyDirectDrain(amount);
        }

        public void Heal(float amount)
        {
            if (amount <= 0.0f)
            {
                return;
            }

            currentHealth = Mathf.Min(maxHealth, currentHealth + amount);
        }

        public void StopBleeding(float healBonus)
        {
            bleedingLevel = 0.0f;
            if (healBonus > 0.0f)
            {
                Heal(healBonus);
            }
        }

        public void ReduceRadiation(float amount)
        {
            if (amount <= 0.0f)
            {
                return;
            }

            accumulatedRadiation = Mathf.Max(0.0f, accumulatedRadiation - amount);
        }

        public void Respawn()
        {
            currentHealth = maxHealth;
            accumulatedRadiation = 0.0f;
            bleedingLevel = 0.0f;
            _zoneRadiationIntensity = 0.0f;
            _damageFlashAlpha = 0.0f;
            _burnFlashAlpha = 0.0f;
            transform.position = _spawnPosition;
        }

        private void ApplyDirectDrain(float drain)
        {
            if (drain <= 0.0f)
            {
                return;
            }

            currentHealth = Mathf.Max(0.0f, currentHealth - drain);
            if (currentHealth <= 0.0f)
            {
                Respawn();
            }
        }
    }
}
