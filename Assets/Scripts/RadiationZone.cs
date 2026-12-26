// Unity 5.3 / 5.4 (C# 4.0) — Xbox 360 target (zero per-frame GC allocation)
// S.T.A.L.K.E.R. radiation pocket:
// - Smooth distance-based radiation intensity [0..1]
// - Drives Geiger counter crackle, gradual health drain, and HUD radiation grain/vignette

using System.Collections.Generic;
using UnityEngine;

namespace StalkerRemake
{
    [RequireComponent(typeof(SphereCollider))]
    public class RadiationZone : MonoBehaviour
    {
        private static readonly List<RadiationZone> _activeZones = new List<RadiationZone>();

        [Header("Radiation Parameters")]
        public float outerRadius = 9.0f;
        public float coreRadius = 2.5f;
        [Range(0.1f, 1.0f)]
        public float peakIntensity = 0.85f;
        public float maxDamagePerSecond = 8.5f;

        private SphereCollider _trigger;

        private void Awake()
        {
            _trigger = GetComponent<SphereCollider>();
            _trigger.isTrigger = true;
            _trigger.radius = outerRadius;
        }

        private void OnEnable()
        {
            if (!_activeZones.Contains(this))
            {
                _activeZones.Add(this);
            }
        }

        private void OnDisable()
        {
            _activeZones.Remove(this);
        }

        public float EvaluateIntensity(Vector3 worldPosition)
        {
            float dist = Vector3.Distance(transform.position, worldPosition);
            if (dist >= outerRadius)
            {
                return 0.0f;
            }

            if (dist <= coreRadius)
            {
                return peakIntensity;
            }

            float t = 1.0f - ((dist - coreRadius) / Mathf.Max(0.1f, outerRadius - coreRadius));
            return t * t * peakIntensity;
        }

        /// <summary>
        /// Zero-allocation query across all active radiation zones in the scene.
        /// Returns normalized intensity [0..1] and damage per second at listenerPosition.
        /// </summary>
        public static float QueryRadiation(Vector3 listenerPosition, out float damagePerSecond)
        {
            float strongest = 0.0f;
            damagePerSecond = 0.0f;

            for (int i = 0; i < _activeZones.Count; i++)
            {
                RadiationZone zone = _activeZones[i];
                if (zone == null)
                {
                    continue;
                }

                float intensity = zone.EvaluateIntensity(listenerPosition);
                if (intensity > strongest)
                {
                    strongest = intensity;
                    damagePerSecond = intensity * zone.maxDamagePerSecond;
                }
            }

            return strongest;
        }

        private void OnDrawGizmosSelected()
        {
            Gizmos.color = new Color(0.75f, 0.95f, 0.15f, 0.35f);
            Gizmos.DrawWireSphere(transform.position, outerRadius);

            Gizmos.color = new Color(0.95f, 0.85f, 0.1f, 0.7f);
            Gizmos.DrawWireSphere(transform.position, coreRadius);
        }
    }
}
