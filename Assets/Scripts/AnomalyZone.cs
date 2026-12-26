// Unity 5.3 / 5.4 (C# 4.0 / .NET 2.0 Subset) — Xbox 360 target (PowerPC, 512 MB RAM, 720p)
// S.T.A.L.K.E.R. "Springboard" ("Трамплин") gravitational anomaly:
// - Reacts to thrown bolts with discharge flash + radial impulse + temporary cooldown window
// - Pulls in and launches the player (and nearby rigidbodies) with damage & shockwave
// - Exposes zero-allocation detector proximity signal for anomaly detector beep cadence

using System.Collections.Generic;
using UnityEngine;

namespace StalkerRemake
{
    [RequireComponent(typeof(SphereCollider))]
    public class AnomalyZone : MonoBehaviour
    {
        public enum AnomalyState
        {
            Idle,
            Charging,
            Cooldown
        }

        // Static registry so any detector script can query nearby anomalies without Physics/FindObjectsOfType
        private static readonly List<AnomalyZone> _activeAnomalies = new List<AnomalyZone>();

        [Header("Zone Geometry")]
        public float triggerRadius = 2.6f;
        public float pullRadius = 4.2f;
        public float detectorRange = 14.0f;

        [Header("Springboard Physics")]
        public float chargeDuration = 0.55f;
        public float cooldownDuration = 3.5f;
        public float pullAcceleration = 14.0f;
        public float playerLaunchUpSpeed = 11.5f;
        public float playerLaunchOutSpeed = 7.0f;
        public float boltBlastForce = 18.0f;
        public float playerDamage = 45.0f;
        public string boltTag = "Bolt";

        [Header("Audio & Visual Effects")]
        public Light dischargeFlashLight;
        public Light ambientShimmerLight;
        public float flashPeakIntensity = 7.5f;
        public float flashDecaySpeed = 16.0f;
        public ParticleSystem idleParticles;
        public ParticleSystem dischargeParticles;
        public AudioSource anomalyAudio;
        public AudioClip humClip;
        public AudioClip chargeClip;
        public AudioClip dischargeClip;

        [Header("Detector Signal")]
        public float minBeepInterval = 0.08f;
        public float maxBeepInterval = 1.15f;

        private SphereCollider _trigger;
        private AnomalyState _state = AnomalyState.Idle;
        private float _stateTimer;
        private float _flashIntensity;

        // Tracked targets currently inside the anomaly volume (small fixed list, no per-frame alloc)
        private readonly List<PlayerController360> _playersInside = new List<PlayerController360>(2);
        private readonly List<Rigidbody> _bodiesInside = new List<Rigidbody>(8);

        public AnomalyState CurrentState
        {
            get { return _state; }
        }

        private void Awake()
        {
            _trigger = GetComponent<SphereCollider>();
            _trigger.isTrigger = true;
            _trigger.radius = Mathf.Max(triggerRadius, pullRadius);

            if (dischargeFlashLight != null)
            {
                dischargeFlashLight.intensity = 0.0f;
                dischargeFlashLight.enabled = false;
            }
        }

        private void Start()
        {
            if (anomalyAudio == null)
            {
                anomalyAudio = GetComponent<AudioSource>();
                if (anomalyAudio == null)
                {
                    anomalyAudio = gameObject.AddComponent<AudioSource>();
                }
                anomalyAudio.spatialBlend = 1.0f;
                anomalyAudio.minDistance = 1.5f;
                anomalyAudio.maxDistance = 22.0f;
            }

            SoundManager sm = SoundManager.Instance;
            if (humClip == null) humClip = sm.AnomalyHumClip;
            if (chargeClip == null) chargeClip = sm.AnomalyChargeClip;
            if (dischargeClip == null) dischargeClip = sm.AnomalyDischargeClip;

            if (humClip != null)
            {
                anomalyAudio.clip = humClip;
                anomalyAudio.loop = true;
                anomalyAudio.volume = 0.45f;
                anomalyAudio.Play();
            }
        }

        private void OnEnable()
        {
            if (!_activeAnomalies.Contains(this))
            {
                _activeAnomalies.Add(this);
            }
        }

        private void OnDisable()
        {
            _activeAnomalies.Remove(this);
            _playersInside.Clear();
            _bodiesInside.Clear();
        }

        private void Update()
        {
            float dt = Time.deltaTime;
            if (dt <= 0.0f)
            {
                return;
            }

            UpdateFlashLight(dt);
            UpdateAmbientShimmer();

            if (_state == AnomalyState.Charging)
            {
                ApplyPullToTargets(dt);
                _stateTimer -= dt;
                if (_stateTimer <= 0.0f)
                {
                    TriggerDischarge(null);
                }
            }
            else if (_state == AnomalyState.Cooldown)
            {
                _stateTimer -= dt;
                if (_stateTimer <= 0.0f)
                {
                    _state = AnomalyState.Idle;
                    if (idleParticles != null && !idleParticles.isPlaying)
                    {
                        idleParticles.Play();
                    }

                    // Immediately re-arm if a player is still standing inside when cooldown ends
                    if (_playersInside.Count > 0)
                    {
                        BeginCharge();
                    }
                }
            }
        }

        private void OnTriggerEnter(Collider other)
        {
            if (other == null)
            {
                return;
            }

            // Bolt immediately triggers a Springboard discharge & creates a safe cooldown window
            if (IsBolt(other))
            {
                if (_state != AnomalyState.Cooldown)
                {
                    TriggerDischarge(other.attachedRigidbody);
                }
                return;
            }

            PlayerController360 player = other.GetComponent<PlayerController360>();
            if (player != null)
            {
                if (!_playersInside.Contains(player))
                {
                    _playersInside.Add(player);
                }

                if (_state == AnomalyState.Idle)
                {
                    BeginCharge();
                }
                return;
            }

            Rigidbody rb = other.attachedRigidbody;
            if (rb != null && !rb.isKinematic)
            {
                if (!_bodiesInside.Contains(rb))
                {
                    _bodiesInside.Add(rb);
                }

                if (_state == AnomalyState.Idle)
                {
                    BeginCharge();
                }
            }
        }

        private void OnTriggerExit(Collider other)
        {
            if (other == null)
            {
                return;
            }

            PlayerController360 player = other.GetComponent<PlayerController360>();
            if (player != null)
            {
                _playersInside.Remove(player);
            }

            Rigidbody rb = other.attachedRigidbody;
            if (rb != null)
            {
                _bodiesInside.Remove(rb);
            }
        }

        private void BeginCharge()
        {
            _state = AnomalyState.Charging;
            _stateTimer = chargeDuration;

            if (anomalyAudio != null && chargeClip != null)
            {
                anomalyAudio.PlayOneShot(chargeClip);
            }
        }

        private void ApplyPullToTargets(float dt)
        {
            Vector3 center = transform.position;

            for (int i = _playersInside.Count - 1; i >= 0; i--)
            {
                PlayerController360 p = _playersInside[i];
                if (p == null)
                {
                    _playersInside.RemoveAt(i);
                    continue;
                }

                Vector3 toCenter = center - p.transform.position;
                toCenter.y = 0.0f;
                float dist = toCenter.magnitude;
                if (dist > 0.15f && dist <= pullRadius)
                {
                    float strength = 1.0f - (dist / pullRadius);
                    Vector3 accel = (toCenter / dist) * (pullAcceleration * (0.4f + 0.6f * strength));
                    p.ApplyExternalAcceleration(accel, dt);
                }
            }

            for (int i = _bodiesInside.Count - 1; i >= 0; i--)
            {
                Rigidbody rb = _bodiesInside[i];
                if (rb == null)
                {
                    _bodiesInside.RemoveAt(i);
                    continue;
                }

                Vector3 toCenter = center - rb.position;
                float dist = toCenter.magnitude;
                if (dist > 0.15f && dist <= pullRadius)
                {
                    rb.AddForce((toCenter / dist) * pullAcceleration, ForceMode.Acceleration);
                }
            }
        }

        private void TriggerDischarge(Rigidbody triggeringBolt)
        {
            _state = AnomalyState.Cooldown;
            _stateTimer = cooldownDuration;

            // Visual flash & particles
            _flashIntensity = flashPeakIntensity;
            if (dischargeFlashLight != null)
            {
                dischargeFlashLight.enabled = true;
                dischargeFlashLight.intensity = _flashIntensity;
            }

            if (dischargeParticles != null)
            {
                dischargeParticles.Play();
            }

            if (anomalyAudio != null && dischargeClip != null)
            {
                anomalyAudio.PlayOneShot(dischargeClip);
            }

            Vector3 center = transform.position;

            // Blast triggering bolt sharply away and upward
            if (triggeringBolt != null && !triggeringBolt.isKinematic)
            {
                Vector3 boltDir = (triggeringBolt.position - center);
                if (boltDir.sqrMagnitude < 0.01f)
                {
                    boltDir = Random.onUnitSphere;
                }
                boltDir.y = Mathf.Abs(boltDir.y) + 0.75f;
                triggeringBolt.AddForce(boltDir.normalized * boltBlastForce, ForceMode.Impulse);
            }

            // Launch any players caught inside the trigger radius
            for (int i = _playersInside.Count - 1; i >= 0; i--)
            {
                PlayerController360 p = _playersInside[i];
                if (p == null)
                {
                    _playersInside.RemoveAt(i);
                    continue;
                }

                Vector3 outward = p.transform.position - center;
                outward.y = 0.0f;
                if (outward.sqrMagnitude < 0.01f)
                {
                    outward = Vector3.forward;
                }
                else
                {
                    outward.Normalize();
                }

                Vector3 launchImpulse = outward * playerLaunchOutSpeed;
                launchImpulse.y = playerLaunchUpSpeed;
                p.ApplyExternalImpulse(launchImpulse, true);
                p.SendMessage("TakeDamage", playerDamage, SendMessageOptions.DontRequireReceiver);
            }

            // Launch physics props
            for (int i = _bodiesInside.Count - 1; i >= 0; i--)
            {
                Rigidbody rb = _bodiesInside[i];
                if (rb == null)
                {
                    _bodiesInside.RemoveAt(i);
                    continue;
                }

                rb.AddExplosionForce(boltBlastForce * 12.0f, center, pullRadius, 1.8f, ForceMode.Impulse);
            }
        }

        private void UpdateFlashLight(float dt)
        {
            if (dischargeFlashLight == null || !dischargeFlashLight.enabled)
            {
                return;
            }

            _flashIntensity = Mathf.MoveTowards(_flashIntensity, 0.0f, flashDecaySpeed * dt);
            dischargeFlashLight.intensity = _flashIntensity;

            if (_flashIntensity <= 0.01f)
            {
                dischargeFlashLight.intensity = 0.0f;
                dischargeFlashLight.enabled = false;
            }
        }

        private void UpdateAmbientShimmer()
        {
            if (ambientShimmerLight == null)
            {
                return;
            }

            if (_state == AnomalyState.Cooldown)
            {
                ambientShimmerLight.enabled = false;
                return;
            }

            ambientShimmerLight.enabled = true;
            float speed = (_state == AnomalyState.Charging) ? 18.0f : 4.2f;
            float baseInt = (_state == AnomalyState.Charging) ? 1.85f : 0.72f;
            float amp = (_state == AnomalyState.Charging) ? 0.65f : 0.28f;
            ambientShimmerLight.intensity = baseInt + Mathf.Sin(Time.time * speed + transform.position.x) * amp;
        }

        private bool IsBolt(Collider col)
        {
            if (string.IsNullOrEmpty(boltTag))
            {
                return false;
            }

            return col.CompareTag(boltTag);
        }

        /// <summary>
        /// Computes normalized anomaly detector signal [0..1] for a listener position.
        /// </summary>
        public float GetDetectorSignal(Vector3 listenerPosition)
        {
            if (_state == AnomalyState.Cooldown)
            {
                return 0.0f;
            }

            float dist = Vector3.Distance(transform.position, listenerPosition);
            if (dist >= detectorRange)
            {
                return 0.0f;
            }

            float normalized = 1.0f - Mathf.Clamp01((dist - triggerRadius * 0.5f) / Mathf.Max(0.1f, detectorRange - triggerRadius * 0.5f));
            return normalized;
        }

        /// <summary>
        /// Queries all active anomalies in the scene and returns strongest detector signal
        /// plus recommended beep interval in seconds (zero heap allocation).
        /// </summary>
        public static bool QueryStrongestDetectorSignal(Vector3 listenerPosition, out float signalStrength, out float beepInterval)
        {
            signalStrength = 0.0f;
            beepInterval = 0.0f;
            AnomalyZone strongest = null;

            for (int i = 0; i < _activeAnomalies.Count; i++)
            {
                AnomalyZone zone = _activeAnomalies[i];
                if (zone == null)
                {
                    continue;
                }

                float s = zone.GetDetectorSignal(listenerPosition);
                if (s > signalStrength)
                {
                    signalStrength = s;
                    strongest = zone;
                }
            }

            if (strongest == null || signalStrength <= 0.01f)
            {
                return false;
            }

            beepInterval = Mathf.Lerp(strongest.maxBeepInterval, strongest.minBeepInterval, signalStrength * signalStrength);
            return true;
        }

        private void OnDrawGizmosSelected()
        {
            Gizmos.color = new Color(1.0f, 0.2f, 0.1f, 0.6f);
            Gizmos.DrawWireSphere(transform.position, triggerRadius);

            Gizmos.color = new Color(1.0f, 0.7f, 0.1f, 0.4f);
            Gizmos.DrawWireSphere(transform.position, pullRadius);

            Gizmos.color = new Color(0.2f, 0.9f, 0.3f, 0.25f);
            Gizmos.DrawWireSphere(transform.position, detectorRange);
        }
    }
}
