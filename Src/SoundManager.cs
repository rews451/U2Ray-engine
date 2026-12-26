// Unity 5.3 / 5.4 (C# 4.0) — Xbox 360 target (512 MB RAM, zero per-frame GC allocations)
// Centralized procedural SoundManager with pre-allocated 3D AudioSource pool
// (replaces AudioSource.PlayClipAtPoint to avoid GameObject/GC churn on Xbox 360).

using UnityEngine;

namespace StalkerRemake
{
    public class SoundManager : MonoBehaviour
    {
        private static SoundManager _instance;

        [Header("Ambient Wind")]
        public bool playAmbientWind = true;
        [Range(0.0f, 1.0f)]
        public float windVolume = 0.28f;

        // Shared procedural clips (synthesized once at startup)
        public AudioClip GunshotClip { get; private set; }
        public AudioClip DryFireClip { get; private set; }
        public AudioClip ReloadClip { get; private set; }
        public AudioClip UnjamClip { get; private set; }
        public AudioClip FlashlightClickClip { get; private set; }
        public AudioClip BoltGroundClip { get; private set; }
        public AudioClip BoltMetalClip { get; private set; }
        public AudioClip AnomalyHumClip { get; private set; }
        public AudioClip AnomalyChargeClip { get; private set; }
        public AudioClip AnomalyDischargeClip { get; private set; }
        public AudioClip GeigerTickClip { get; private set; }
        public AudioClip DetectorBeepClip { get; private set; }
        public AudioClip WindLoopClip { get; private set; }
        public AudioClip CampfireLoopClip { get; private set; }
        public AudioClip ArtifactPickupClip { get; private set; }
        public AudioClip MutantBarkClip { get; private set; }
        public AudioClip MutantHurtClip { get; private set; }
        public AudioClip ItemUseClip { get; private set; }
        public AudioClip FireBurnClip { get; private set; }
        public AudioClip BanditShotClip { get; private set; }
        public AudioClip BanditAlertClip { get; private set; }
        public AudioClip TradeCashClip { get; private set; }

        private const int PoolSize = 12;
        private readonly AudioSource[] _pool3D = new AudioSource[PoolSize];
        private int _poolCursor;
        private AudioSource _ui2DSource;
        private AudioSource _windSource;
        private bool _initialized;

        public static SoundManager Instance
        {
            get
            {
                if (_instance == null)
                {
                    _instance = FindObjectOfType<SoundManager>();
                    if (_instance == null)
                    {
                        GameObject go = new GameObject("SoundManager");
                        _instance = go.AddComponent<SoundManager>();
                    }
                }
                return _instance;
            }
        }

        private void Awake()
        {
            if (_instance != null && _instance != this)
            {
                Destroy(gameObject);
                return;
            }

            _instance = this;
            Initialize();
        }

        public void Initialize()
        {
            if (_initialized)
            {
                return;
            }

            _initialized = true;

            GunshotClip = AudioSynthesizer.CreateGunshotClip();
            DryFireClip = AudioSynthesizer.CreateDryFireClip();
            ReloadClip = AudioSynthesizer.CreateReloadClip(false);
            UnjamClip = AudioSynthesizer.CreateReloadClip(true);
            FlashlightClickClip = AudioSynthesizer.CreateFlashlightClickClip();
            BoltGroundClip = AudioSynthesizer.CreateBoltImpactClip(false);
            BoltMetalClip = AudioSynthesizer.CreateBoltImpactClip(true);
            AnomalyHumClip = AudioSynthesizer.CreateAnomalyHumLoop();
            AnomalyChargeClip = AudioSynthesizer.CreateAnomalyChargeClip();
            AnomalyDischargeClip = AudioSynthesizer.CreateAnomalyDischargeClip();
            GeigerTickClip = AudioSynthesizer.CreateGeigerTickClip();
            DetectorBeepClip = AudioSynthesizer.CreateDetectorBeepClip();
            WindLoopClip = AudioSynthesizer.CreateWindLoopClip();
            CampfireLoopClip = AudioSynthesizer.CreateCampfireLoopClip();
            ArtifactPickupClip = AudioSynthesizer.CreateArtifactPickupClip();
            MutantBarkClip = AudioSynthesizer.CreateMutantVocalClip(false);
            MutantHurtClip = AudioSynthesizer.CreateMutantVocalClip(true);
            ItemUseClip = AudioSynthesizer.CreateItemUseClip();
            FireBurnClip = AudioSynthesizer.CreateFireBurnClip();
            BanditShotClip = AudioSynthesizer.CreateBanditShotClip();
            BanditAlertClip = AudioSynthesizer.CreateBanditAlertClip();
            TradeCashClip = AudioSynthesizer.CreateTradeCashClip();

            _ui2DSource = gameObject.AddComponent<AudioSource>();
            _ui2DSource.playOnAwake = false;
            _ui2DSource.spatialBlend = 0.0f;

            // Pre-allocate 3D spatial AudioSources
            for (int i = 0; i < PoolSize; i++)
            {
                GameObject srcObj = new GameObject("SFX3D_" + i);
                srcObj.transform.SetParent(transform, false);
                AudioSource src = srcObj.AddComponent<AudioSource>();
                src.playOnAwake = false;
                src.spatialBlend = 1.0f;
                src.rolloffMode = AudioRolloffMode.Linear;
                src.minDistance = 1.5f;
                src.maxDistance = 32.0f;
                _pool3D[i] = src;
            }

            if (playAmbientWind)
            {
                _windSource = gameObject.AddComponent<AudioSource>();
                _windSource.clip = WindLoopClip;
                _windSource.loop = true;
                _windSource.spatialBlend = 0.0f;
                _windSource.volume = windVolume;
                _windSource.Play();
            }
        }

        public void Play2D(AudioClip clip, float volume, float pitch)
        {
            if (clip == null || _ui2DSource == null)
            {
                return;
            }

            _ui2DSource.pitch = pitch;
            _ui2DSource.PlayOneShot(clip, volume);
        }

        public void Play3D(AudioClip clip, Vector3 worldPos, float volume, float pitch, float maxDist)
        {
            if (clip == null)
            {
                return;
            }

            AudioSource src = _pool3D[_poolCursor];
            _poolCursor = (_poolCursor + 1) % PoolSize;
            if (src == null)
            {
                return;
            }

            src.transform.position = worldPos;
            src.maxDistance = maxDist;
            src.pitch = pitch;
            src.PlayOneShot(clip, volume);
        }
    }
}
