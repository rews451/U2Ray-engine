// Unity 5.3 / 5.4 (C# 4.0) — Xbox 360 target (zero per-frame GC allocations)
// Atmospheric S.T.A.L.K.E.R. campfire:
// - Flickering warm Point Light + looping spatial wood crackle
// - Thermal fire damage zone hurting players (PlayerStatus) and mutants (MutantAI) inside the flames

using System.Collections.Generic;
using UnityEngine;

namespace StalkerRemake
{
    public class CampfireFlicker : MonoBehaviour
    {
        public Light fireLight;
        public AudioSource fireAudio;

        [Header("Flicker Settings")]
        public float baseIntensity = 3.2f;
        public float flickerAmplitude = 0.75f;
        public float flickerSpeed = 9.5f;
        public float positionJitter = 0.045f;
        public Color warmColorA = new Color(1.0f, 0.56f, 0.22f);
        public Color warmColorB = new Color(1.0f, 0.72f, 0.36f);

        [Header("Thermal Fire Damage")]
        public float burnRadius = 1.05f;
        public float fireDamagePerSecond = 28.0f;
        public float burnSoundInterval = 0.42f;

        private readonly List<PlayerStatus> _playersInFire = new List<PlayerStatus>(2);
        private readonly List<MutantAI> _mutantsInFire = new List<MutantAI>(4);

        private Vector3 _baseLightLocalPos;
        private float _noiseSeed;
        private float _nextBurnSoundTime;

        private void Awake()
        {
            _noiseSeed = Random.Range(0.0f, 100.0f);
            if (fireLight != null)
            {
                _baseLightLocalPos = fireLight.transform.localPosition;
            }

            SphereCollider trigger = GetComponent<SphereCollider>();
            if (trigger == null)
            {
                trigger = gameObject.AddComponent<SphereCollider>();
            }
            trigger.isTrigger = true;
            trigger.radius = burnRadius;
            trigger.center = new Vector3(0.0f, 0.45f, 0.0f);
        }

        private void Start()
        {
            if (fireAudio == null)
            {
                fireAudio = GetComponent<AudioSource>();
            }

            if (fireAudio != null && fireAudio.clip == null)
            {
                fireAudio.clip = SoundManager.Instance.CampfireLoopClip;
                fireAudio.loop = true;
                fireAudio.spatialBlend = 1.0f;
                fireAudio.minDistance = 1.5f;
                fireAudio.maxDistance = 18.0f;
                fireAudio.volume = 0.55f;
                fireAudio.Play();
            }
        }

        private void OnDisable()
        {
            _playersInFire.Clear();
            _mutantsInFire.Clear();
        }

        private void Update()
        {
            float dt = Time.deltaTime;
            if (dt <= 0.0f)
            {
                return;
            }

            UpdateLightFlicker();
            ApplyThermalDamage(dt);
        }

        private void UpdateLightFlicker()
        {
            if (fireLight == null)
            {
                return;
            }

            float t = Time.time * flickerSpeed + _noiseSeed;
            float n1 = Mathf.PerlinNoise(t * 0.45f, _noiseSeed);
            float n2 = Mathf.PerlinNoise(t * 1.15f, _noiseSeed + 17.3f);
            float blend = n1 * 0.65f + n2 * 0.35f;

            fireLight.intensity = baseIntensity + (blend - 0.5f) * 2.0f * flickerAmplitude;
            fireLight.color = Color.Lerp(warmColorA, warmColorB, blend);

            Vector3 offset = new Vector3(
                (n1 - 0.5f) * positionJitter,
                (n2 - 0.5f) * positionJitter * 1.4f,
                (n2 - 0.5f) * positionJitter
            );
            fireLight.transform.localPosition = _baseLightLocalPos + offset;
        }

        private void ApplyThermalDamage(float dt)
        {
            bool burnedSomeone = false;
            float dmg = fireDamagePerSecond * dt;

            for (int i = _playersInFire.Count - 1; i >= 0; i--)
            {
                PlayerStatus p = _playersInFire[i];
                if (p == null)
                {
                    _playersInFire.RemoveAt(i);
                    continue;
                }

                // Double-check horizontal distance in case player respawned away from fire
                Vector3 diff = p.transform.position - transform.position;
                diff.y = 0.0f;
                if (diff.sqrMagnitude > (burnRadius + 0.55f) * (burnRadius + 0.55f))
                {
                    _playersInFire.RemoveAt(i);
                    continue;
                }

                p.TakeBurnDamage(dmg);
                burnedSomeone = true;
            }

            for (int i = _mutantsInFire.Count - 1; i >= 0; i--)
            {
                MutantAI m = _mutantsInFire[i];
                if (m == null || m.CurrentState == MutantAI.AIState.Dead)
                {
                    _mutantsInFire.RemoveAt(i);
                    continue;
                }

                m.TakeDamage(dmg);
                burnedSomeone = true;
            }

            if (burnedSomeone && Time.time >= _nextBurnSoundTime)
            {
                _nextBurnSoundTime = Time.time + burnSoundInterval;
                SoundManager sm = SoundManager.Instance;
                sm.Play3D(sm.FireBurnClip, transform.position + Vector3.up * 0.4f, 0.72f, Random.Range(0.92f, 1.12f), 16.0f);
            }
        }

        private void OnTriggerEnter(Collider other)
        {
            if (other == null)
            {
                return;
            }

            PlayerStatus p = other.GetComponent<PlayerStatus>();
            if (p != null && !_playersInFire.Contains(p))
            {
                _playersInFire.Add(p);
                return;
            }

            MutantAI m = other.GetComponent<MutantAI>();
            if (m != null && m.CurrentState != MutantAI.AIState.Dead && !_mutantsInFire.Contains(m))
            {
                _mutantsInFire.Add(m);
            }
        }

        private void OnTriggerExit(Collider other)
        {
            if (other == null)
            {
                return;
            }

            PlayerStatus p = other.GetComponent<PlayerStatus>();
            if (p != null)
            {
                _playersInFire.Remove(p);
            }

            MutantAI m = other.GetComponent<MutantAI>();
            if (m != null)
            {
                _mutantsInFire.Remove(m);
            }
        }

        private void OnDrawGizmosSelected()
        {
            Gizmos.color = new Color(1.0f, 0.42f, 0.08f, 0.55f);
            Gizmos.DrawWireSphere(transform.position + Vector3.up * 0.45f, burnRadius);
        }
    }
}
