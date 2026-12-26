// Unity 5.3 / 5.4 (C# 4.0) — Xbox 360 target
// Pooled S.T.A.L.K.E.R. Bolt thrower (zero per-throw GC allocation).
// Triggered by Right Stick Click (R3) on Xbox 360 or G key on PC (LT is reserved for ADS aiming).

using UnityEngine;

namespace StalkerRemake
{
    public class BoltThrower : MonoBehaviour
    {
        [Header("References")]
        public Transform throwOrigin;
        public Material boltMaterial;

        [Header("Input (Xbox 360)")]
        public KeyCode throwButton = KeyCode.JoystickButton9; // Right Stick Click (R3)

        [Header("Throw Physics")]
        public float throwSpeed = 16.5f;
        public float upwardBoost = 2.2f;
        public float throwCooldown = 0.65f;
        public string boltTag = "Bolt";

        private const int PoolSize = 10;
        private readonly Rigidbody[] _boltPool = new Rigidbody[PoolSize];
        private int _nextIndex;
        private float _nextThrowTime;

        private void Awake()
        {
            if (throwOrigin == null)
            {
                Camera mainCam = Camera.main;
                throwOrigin = mainCam != null ? mainCam.transform : transform;
            }

            CreateBoltPool();
        }

        private void Update()
        {
            if (TraderBunker.IsMenuOpen || SettingsMenu.IsMenuOpen)
            {
                return;
            }

            bool pressed = Input.GetKeyDown(throwButton) || Input.GetKeyDown(KeyCode.G);
            if (pressed && Time.time >= _nextThrowTime)
            {
                ThrowBolt();
            }
        }

        private void CreateBoltPool()
        {
            for (int i = 0; i < PoolSize; i++)
            {
                GameObject boltObj = GameObject.CreatePrimitive(PrimitiveType.Cylinder);
                boltObj.name = "Bolt_" + i;
                boltObj.transform.localScale = new Vector3(0.045f, 0.09f, 0.045f);

                TryAssignTag(boltObj, boltTag);

                if (boltMaterial != null)
                {
                    Renderer rend = boltObj.GetComponent<Renderer>();
                    if (rend != null)
                    {
                        rend.sharedMaterial = boltMaterial;
                    }
                }

                Rigidbody rb = boltObj.AddComponent<Rigidbody>();
                rb.mass = 0.25f;
                rb.collisionDetectionMode = CollisionDetectionMode.ContinuousDynamic;
                boltObj.AddComponent<BoltImpactAudio>();
                boltObj.SetActive(false);

                _boltPool[i] = rb;
            }
        }

        private void ThrowBolt()
        {
            _nextThrowTime = Time.time + throwCooldown;

            Rigidbody rb = _boltPool[_nextIndex];
            _nextIndex = (_nextIndex + 1) % PoolSize;

            if (rb == null)
            {
                return;
            }

            Vector3 spawnPos = throwOrigin.position + throwOrigin.forward * 0.55f - throwOrigin.up * 0.1f;
            rb.gameObject.SetActive(true);
            rb.transform.position = spawnPos;
            rb.transform.rotation = Random.rotation;
            rb.velocity = throwOrigin.forward * throwSpeed + Vector3.up * upwardBoost;
            rb.angularVelocity = Random.insideUnitSphere * 14.0f;
        }

        private static void TryAssignTag(GameObject obj, string tagName)
        {
            if (string.IsNullOrEmpty(tagName))
            {
                return;
            }

            try
            {
                obj.tag = tagName;
            }
            catch
            {
                // Tag will be created automatically by StalkerProjectSetup
            }
        }
    }

    /// <summary>
    /// Plays metallic or earthen impact sound when a thrown bolt hits world geometry.
    /// Uses SoundManager's pre-allocated 3D AudioSource pool (zero GC).
    /// </summary>
    public class BoltImpactAudio : MonoBehaviour
    {
        private float _nextImpactTime;

        private void OnCollisionEnter(Collision collision)
        {
            if (Time.time < _nextImpactTime)
            {
                return;
            }

            float impactSpeed = collision.relativeVelocity.magnitude;
            if (impactSpeed < 1.2f)
            {
                return;
            }

            _nextImpactTime = Time.time + 0.14f;

            string hitName = collision.collider != null ? collision.collider.name : "";
            bool isMetal = hitName.IndexOf("Metal", System.StringComparison.OrdinalIgnoreCase) >= 0
                        || hitName.IndexOf("Barrel", System.StringComparison.OrdinalIgnoreCase) >= 0
                        || hitName.IndexOf("Concrete", System.StringComparison.OrdinalIgnoreCase) >= 0;

            SoundManager sm = SoundManager.Instance;
            AudioClip clip = isMetal ? sm.BoltMetalClip : sm.BoltGroundClip;
            float vol = Mathf.Clamp(impactSpeed * 0.08f, 0.2f, 0.75f);
            sm.Play3D(clip, transform.position, vol, Random.Range(0.92f, 1.12f), 18.0f);
        }
    }
}
