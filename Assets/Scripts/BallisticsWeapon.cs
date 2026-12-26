// Unity 5.3 / 5.4 (C# 4.0 / .NET 2.0 Subset) — Xbox 360 target (PowerPC, 512 MB RAM, 720p)
// X-Ray inspired ballistic weapon controller:
// - Allocation-free pooled physical bullet simulation (gravity, drag, distance damage falloff)
// - Procedural viewmodel & camera recoil with spring recovery
// - Weapon wear / condition degradation with jam/misfire probability and reload/unjam loop

using UnityEngine;

namespace StalkerRemake
{
    public class BallisticsWeapon : MonoBehaviour
    {
        private struct ActiveBullet
        {
            public bool active;
            public Vector3 position;
            public Vector3 velocity;
            public float traveledDistance;
            public float baseDamage;
            public float lifetime;
        }

        [Header("References")]
        public PlayerController360 playerController;
        public Camera mainCamera;
        public Camera viewmodelCamera;
        public Transform muzzlePoint;
        public Transform weaponViewmodel;
        public Transform boltCarrier;
        public Transform magazinePivot;
        public GameObject muzzleFlashCross;
        public Light muzzleFlashLight;
        public ParticleSystem muzzleFlash;
        public AudioSource weaponAudio;
        public AudioClip fireClip;
        public AudioClip dryFireClip;
        public AudioClip reloadClip;
        public AudioClip unjamClip;

        [Header("Input (Xbox 360)")]
        public string fireTriggerAxis = "RightTrigger";       // RT (0..1)
        public string aimTriggerAxis = "LeftTrigger";         // LT (ADS)
        public KeyCode reloadButton = KeyCode.JoystickButton3; // Y (X is Flashlight)
        public bool fullAuto = true;

        [Header("Iron Sights (ADS)")]
        public Vector3 adsViewmodelPosition = new Vector3(0.0f, -0.070f, 0.34f);
        public Vector3 adsViewmodelRotation = Vector3.zero;
        public float adsTransitionSpeed = 9.5f;
        public float hipFov = 65.0f;
        public float adsFov = 48.0f;
        public float vmHipFov = 58.0f;
        public float vmAdsFov = 45.0f;
        [Range(0.2f, 1.0f)]
        public float adsSpreadRecoilMultiplier = 0.60f; // 40% reduction in spread & recoil

        [Header("Ballistics (X-Ray Style)")]
        public float muzzleVelocity = 290.0f;  // Scaled m/s for readable Zone firefights (e.g. AK-74 / PM)
        public float gravityScale = 1.0f;
        public float airDrag = 0.08f;
        public float baseDamage = 34.0f;
        public float effectiveRange = 65.0f;
        public float maxRange = 220.0f;
        [Range(0.1f, 1.0f)]
        public float minDamageMultiplier = 0.25f;
        public float impactImpulse = 4.5f;
        public float maxBulletLifetime = 3.0f;
        public float baseSpreadDegrees = 0.75f;
        public float gunshotHearingRadius = 32.0f;
        public LayerMask hitMask = ~0;

        [Header("Fire Rate & Ammo")]
        public float roundsPerMinute = 600.0f;
        public int magazineSize = 30;
        public int ammoInMag = 30;
        public int reserveAmmo = 120;
        public float reloadDuration = 2.4f;
        public float unjamDuration = 1.6f;

        [Header("Procedural Recoil")]
        public float cameraPitchKick = 1.45f;
        public float cameraYawKick = 0.55f;
        public float cameraRecoilRecovery = 9.0f;
        public Vector3 viewmodelKickPosition = new Vector3(0.0f, 0.008f, -0.045f);
        public Vector3 viewmodelKickRotation = new Vector3(-6.5f, 1.4f, 1.8f);
        public float viewmodelRecoilSnappiness = 18.0f;
        public float viewmodelRecoilReturn = 11.0f;

        [Header("Viewmodel Animation (Flash, Bolt, Sway, Reload)")]
        public float muzzleFlashDuration = 0.04f;
        public float boltBlowbackDistance = 0.085f;
        public float boltReturnSpeed = 24.0f;
        public float swayAmount = 0.0045f;
        public float swayMaxOffset = 0.032f;
        public float swaySmooth = 9.0f;
        public float breathingSpeed = 1.6f;
        public float breathingAmplitude = 0.004f;
        public float walkBobSpeed = 9.5f;
        public float walkBobAmplitude = 0.011f;

        [Header("Condition & Misfire")]
        [Range(0.0f, 1.0f)]
        public float condition = 1.0f;
        public float wearPerShot = 0.0025f;
        [Range(0.1f, 0.95f)]
        public float jamConditionThreshold = 0.75f;
        [Range(0.0f, 0.5f)]
        public float maxJamProbability = 0.22f;

        // Pre-allocated bullet pool to avoid per-shot GC allocations on Xbox 360
        private const int MaxActiveBullets = 64;
        private readonly ActiveBullet[] _bullets = new ActiveBullet[MaxActiveBullets];

        private Vector3 _baseViewmodelPos;
        private Quaternion _baseViewmodelRot;
        private Vector3 _baseBoltLocalPos;
        private Vector3 _baseMagLocalPos;
        private Vector3 _targetKickPos;
        private Vector3 _currentKickPos;
        private Vector3 _targetKickRot;
        private Vector3 _currentKickRot;
        private Vector3 _currentSwayPos;
        private Vector3 _currentSwayRot;
        private float _boltOffsetZ;
        private float _muzzleFlashEndTime;
        private float _bobTimer;
        private float _sprintBlend;
        private float _adsBlend;

        private float _nextFireTime;
        private bool _wasTriggerHeld;
        private bool _isJammed;
        private bool _isReloading;
        private float _actionStartTime;
        private float _actionEndTime;
        private bool _isUnjamming;

        public bool IsJammed { get { return _isJammed; } }
        public bool IsReloading { get { return _isReloading; } }
        public bool IsAiming { get { return _adsBlend > 0.5f; } }
        public float AdsBlend { get { return _adsBlend; } }
        public float Condition { get { return condition; } }

        /// <summary>
        /// Cleans and repairs the weapon to 100% condition (called by TraderBunker).
        /// </summary>
        public void RepairFull()
        {
            condition = 1.0f;
            _isJammed = false;
        }

        /// <summary>
        /// Restores ammo, condition, and jam state (called by SaveSystem).
        /// </summary>
        public void RestoreState(int mag, int reserve, float cond, bool jammed)
        {
            ammoInMag = Mathf.Clamp(mag, 0, magazineSize);
            reserveAmmo = Mathf.Max(0, reserve);
            condition = Mathf.Clamp01(cond);
            _isJammed = jammed;
            _isReloading = false;
            _isUnjamming = false;
            if (magazinePivot != null)
            {
                magazinePivot.localPosition = _baseMagLocalPos;
            }
        }

        private void Awake()
        {
            if (weaponViewmodel == null)
            {
                weaponViewmodel = transform;
            }

            _baseViewmodelPos = weaponViewmodel.localPosition;
            _baseViewmodelRot = weaponViewmodel.localRotation;

            if (boltCarrier != null)
            {
                _baseBoltLocalPos = boltCarrier.localPosition;
            }
            if (magazinePivot != null)
            {
                _baseMagLocalPos = magazinePivot.localPosition;
            }
            if (muzzleFlashCross != null)
            {
                muzzleFlashCross.SetActive(false);
            }
            if (muzzleFlashLight != null)
            {
                muzzleFlashLight.enabled = false;
            }
        }

        private void Start()
        {
            if (mainCamera == null)
            {
                mainCamera = Camera.main;
            }
            if (viewmodelCamera == null && mainCamera != null)
            {
                Camera[] cams = mainCamera.GetComponentsInChildren<Camera>();
                for (int i = 0; i < cams.Length; i++)
                {
                    if (cams[i] != mainCamera)
                    {
                        viewmodelCamera = cams[i];
                        break;
                    }
                }
            }

            if (weaponAudio == null)
            {
                weaponAudio = gameObject.AddComponent<AudioSource>();
                weaponAudio.playOnAwake = false;
                weaponAudio.spatialBlend = 0.0f;
                weaponAudio.volume = 0.75f;
            }

            SoundManager sm = SoundManager.Instance;
            if (fireClip == null) fireClip = sm.GunshotClip;
            if (dryFireClip == null) dryFireClip = sm.DryFireClip;
            if (reloadClip == null) reloadClip = sm.ReloadClip;
            if (unjamClip == null) unjamClip = sm.UnjamClip;
        }

        private void Update()
        {
            float dt = Time.deltaTime;
            if (dt <= 0.0f)
            {
                return;
            }

            UpdateMuzzleFlash();
            UpdateReloadOrUnjam();
            UpdateAdsState(dt);
            UpdateProceduralViewmodel(dt);
            if (!TraderBunker.IsMenuOpen && !SettingsMenu.IsMenuOpen)
            {
                HandleWeaponInput();
            }
        }

        private void FixedUpdate()
        {
            StepBullets(Time.fixedDeltaTime);
        }

        private void HandleWeaponInput()
        {
            bool reloadPressed = Input.GetKeyDown(reloadButton) || Input.GetKeyDown(KeyCode.R);
            if (reloadPressed && !_isReloading)
            {
                if (_isJammed)
                {
                    StartUnjam();
                    return;
                }

                if (ammoInMag < magazineSize && reserveAmmo > 0)
                {
                    StartReload();
                    return;
                }
            }

            if (_isReloading)
            {
                return;
            }

            bool triggerHeld = IsFireTriggerPressed();
            bool wantsFire = fullAuto ? triggerHeld : (triggerHeld && !_wasTriggerHeld);
            _wasTriggerHeld = triggerHeld;

            if (wantsFire && Time.time >= _nextFireTime)
            {
                TryFire();
            }
        }

        private void TryFire()
        {
            float shotInterval = 60.0f / Mathf.Max(1.0f, roundsPerMinute);
            _nextFireTime = Time.time + shotInterval;

            if (_isJammed || ammoInMag <= 0)
            {
                PlayClip(dryFireClip);
                return;
            }

            // Roll misfire probability based on weapon wear (X-Ray style jam curve)
            if (condition < jamConditionThreshold)
            {
                float wearRatio = 1.0f - (condition / Mathf.Max(0.01f, jamConditionThreshold));
                float jamChance = wearRatio * wearRatio * maxJamProbability;
                if (Random.value < jamChance)
                {
                    _isJammed = true;
                    PlayClip(dryFireClip);
                    return;
                }
            }

            ammoInMag--;
            condition = Mathf.Max(0.0f, condition - wearPerShot);

            SpawnBullet();
            ApplyRecoil();
            TriggerMuzzleFlashAndBolt();
            PlayClip(fireClip);
            MutantAI.NotifyGunshot(transform.position, gunshotHearingRadius);
            BanditAI.NotifyGunshot(transform.position, gunshotHearingRadius);

            if (muzzleFlash != null)
            {
                muzzleFlash.Play();
            }
        }

        private void SpawnBullet()
        {
            int slot = FindFreeBulletSlot();
            if (slot < 0)
            {
                return;
            }

            Transform origin = muzzlePoint != null ? muzzlePoint : transform;

            // Spread worsens slightly as condition drops; ADS reduces spread by 40%
            float wearSpreadFactor = 1.0f + (1.0f - condition) * 1.25f;
            float adsFactor = Mathf.Lerp(1.0f, adsSpreadRecoilMultiplier, _adsBlend);
            float spread = baseSpreadDegrees * wearSpreadFactor * adsFactor;
            Quaternion spreadRot = Quaternion.Euler(
                Random.Range(-spread, spread),
                Random.Range(-spread, spread),
                0.0f
            );

            Vector3 dir = spreadRot * origin.forward;

            _bullets[slot].active = true;
            _bullets[slot].position = origin.position;
            _bullets[slot].velocity = dir * muzzleVelocity;
            _bullets[slot].traveledDistance = 0.0f;
            _bullets[slot].baseDamage = baseDamage;
            _bullets[slot].lifetime = 0.0f;
        }

        private void StepBullets(float dt)
        {
            Vector3 grav = Physics.gravity * gravityScale;

            for (int i = 0; i < MaxActiveBullets; i++)
            {
                if (!_bullets[i].active)
                {
                    continue;
                }

                ActiveBullet b = _bullets[i];
                b.lifetime += dt;
                if (b.lifetime >= maxBulletLifetime || b.traveledDistance >= maxRange)
                {
                    b.active = false;
                    _bullets[i] = b;
                    continue;
                }

                // Semi-implicit Euler integration with gravity + linear air drag
                b.velocity += grav * dt;
                b.velocity *= Mathf.Max(0.0f, 1.0f - airDrag * dt);

                Vector3 prevPos = b.position;
                Vector3 nextPos = prevPos + b.velocity * dt;
                Vector3 segment = nextPos - prevPos;
                float segDist = segment.magnitude;

                RaycastHit hit;
                if (segDist > 0.0001f && Physics.Raycast(prevPos, segment / segDist, out hit, segDist, hitMask, QueryTriggerInteraction.Ignore))
                {
                    float totalDist = b.traveledDistance + hit.distance;
                    float finalDamage = ComputeFalloffDamage(b.baseDamage, totalDist);
                    HandleBulletImpact(hit, b.velocity.normalized, finalDamage);

                    b.active = false;
                    _bullets[i] = b;
                    continue;
                }

                b.position = nextPos;
                b.traveledDistance += segDist;
                _bullets[i] = b;
            }
        }

        private float ComputeFalloffDamage(float rawDamage, float distance)
        {
            if (distance <= effectiveRange)
            {
                return rawDamage;
            }

            float t = Mathf.Clamp01((distance - effectiveRange) / Mathf.Max(1.0f, maxRange - effectiveRange));
            float mult = Mathf.Lerp(1.0f, minDamageMultiplier, t);
            return rawDamage * mult;
        }

        private void HandleBulletImpact(RaycastHit hit, Vector3 direction, float damage)
        {
            if (hit.collider == null)
            {
                return;
            }

            hit.collider.SendMessage("TakeDamage", damage, SendMessageOptions.DontRequireReceiver);

            Rigidbody rb = hit.rigidbody;
            if (rb != null && !rb.isKinematic)
            {
                rb.AddForceAtPosition(direction * impactImpulse, hit.point, ForceMode.Impulse);
            }
        }

        private void ApplyRecoil()
        {
            float adsFactor = Mathf.Lerp(1.0f, adsSpreadRecoilMultiplier, _adsBlend);
            float yawDir = Random.Range(-cameraYawKick, cameraYawKick) * adsFactor;

            if (playerController != null)
            {
                playerController.AddCameraRecoil(cameraPitchKick * adsFactor, yawDir, cameraRecoilRecovery);
            }

            _targetKickPos += viewmodelKickPosition * adsFactor;
            _targetKickRot += new Vector3(
                viewmodelKickRotation.x * adsFactor,
                Random.Range(-viewmodelKickRotation.y, viewmodelKickRotation.y) * adsFactor,
                Random.Range(-viewmodelKickRotation.z, viewmodelKickRotation.z) * adsFactor
            );
        }

        private void TriggerMuzzleFlashAndBolt()
        {
            _boltOffsetZ = -boltBlowbackDistance;
            _muzzleFlashEndTime = Time.time + muzzleFlashDuration;

            if (muzzleFlashCross != null)
            {
                muzzleFlashCross.SetActive(true);
                muzzleFlashCross.transform.localRotation = Quaternion.Euler(0.0f, 0.0f, Random.Range(0.0f, 180.0f));
                float s = Random.Range(0.85f, 1.25f);
                muzzleFlashCross.transform.localScale = new Vector3(s, s, s);
            }

            if (muzzleFlashLight != null)
            {
                muzzleFlashLight.enabled = true;
            }
        }

        private void UpdateMuzzleFlash()
        {
            if (Time.time < _muzzleFlashEndTime)
            {
                return;
            }

            if (muzzleFlashCross != null && muzzleFlashCross.activeSelf)
            {
                muzzleFlashCross.SetActive(false);
            }
            if (muzzleFlashLight != null && muzzleFlashLight.enabled)
            {
                muzzleFlashLight.enabled = false;
            }
        }

        private void UpdateAdsState(float dt)
        {
            bool wantsAds = !_isReloading
                && !TraderBunker.IsMenuOpen
                && !SettingsMenu.IsMenuOpen
                && IsAimTriggerPressed();

            _adsBlend = Mathf.MoveTowards(_adsBlend, wantsAds ? 1.0f : 0.0f, dt * adsTransitionSpeed);

            if (mainCamera != null)
            {
                mainCamera.fieldOfView = Mathf.Lerp(hipFov, adsFov, _adsBlend);
            }
            if (viewmodelCamera != null)
            {
                viewmodelCamera.fieldOfView = Mathf.Lerp(vmHipFov, vmAdsFov, _adsBlend);
            }
        }

        private void UpdateProceduralViewmodel(float dt)
        {
            // 1. Recoil spring recovery
            float returnLerp = 1.0f - Mathf.Exp(-viewmodelRecoilReturn * dt);
            float snapLerp = 1.0f - Mathf.Exp(-viewmodelRecoilSnappiness * dt);

            _targetKickPos = Vector3.Lerp(_targetKickPos, Vector3.zero, returnLerp);
            _targetKickRot = Vector3.Lerp(_targetKickRot, Vector3.zero, returnLerp);
            _currentKickPos = Vector3.Lerp(_currentKickPos, _targetKickPos, snapLerp);
            _currentKickRot = Vector3.Lerp(_currentKickRot, _targetKickRot, snapLerp);

            // 2. Weapon sway from camera look inertia + idle breathing + walk/sprint bob (dampened in ADS)
            float swayDamp = Mathf.Lerp(1.0f, 0.30f, _adsBlend);
            Vector2 lookDelta = (playerController != null && !TraderBunker.IsMenuOpen && !SettingsMenu.IsMenuOpen)
                ? playerController.FrameLookDelta
                : Vector2.zero;

            Vector3 targetSwayPos = new Vector3(
                Mathf.Clamp(-lookDelta.x * swayAmount, -swayMaxOffset, swayMaxOffset),
                Mathf.Clamp(lookDelta.y * swayAmount, -swayMaxOffset, swayMaxOffset),
                0.0f
            ) * swayDamp;
            Vector3 targetSwayRot = new Vector3(
                Mathf.Clamp(lookDelta.y * 0.45f, -5.0f, 5.0f),
                Mathf.Clamp(-lookDelta.x * 0.65f, -6.5f, 6.5f),
                Mathf.Clamp(-lookDelta.x * 0.55f, -5.0f, 5.0f)
            ) * swayDamp;

            float swayLerp = 1.0f - Mathf.Exp(-swaySmooth * dt);
            _currentSwayPos = Vector3.Lerp(_currentSwayPos, targetSwayPos, swayLerp);
            _currentSwayRot = Vector3.Lerp(_currentSwayRot, targetSwayRot, swayLerp);

            // Idle figure-8 breathing
            float breathT = Time.time * breathingSpeed;
            Vector3 breathOffset = new Vector3(
                Mathf.Cos(breathT * 0.5f) * breathingAmplitude * 0.6f,
                Mathf.Sin(breathT) * breathingAmplitude,
                0.0f
            ) * swayDamp;

            // Walk/sprint bob + sprint low-ready cant
            bool isMoving = playerController != null && playerController.IsGrounded && playerController.CurrentMoveInput.sqrMagnitude > 0.04f;
            bool isSprinting = playerController != null && playerController.IsSprinting;
            _sprintBlend = Mathf.MoveTowards(_sprintBlend, (isSprinting && _adsBlend < 0.1f) ? 1.0f : 0.0f, dt * 6.0f);

            Vector3 bobOffset = Vector3.zero;
            if (isMoving)
            {
                float spd = isSprinting ? walkBobSpeed * 1.45f : walkBobSpeed;
                _bobTimer += dt * spd;
                float amp = (isSprinting ? walkBobAmplitude * 1.55f : walkBobAmplitude) * swayDamp;
                bobOffset.x = Mathf.Cos(_bobTimer * 0.5f) * amp;
                bobOffset.y = Mathf.Abs(Mathf.Sin(_bobTimer)) * -amp;
            }
            else
            {
                _bobTimer = 0.0f;
            }

            Vector3 sprintPos = new Vector3(-0.045f, -0.055f, -0.02f) * _sprintBlend;
            Vector3 sprintRot = new Vector3(14.0f, -24.0f, 8.0f) * _sprintBlend;

            // 3. Reload / Unjam procedural weapon dip + magazine drop/insert animation
            Vector3 reloadPos = Vector3.zero;
            Vector3 reloadRot = Vector3.zero;
            float magDropOffset = 0.0f;
            float unjamBoltPull = 0.0f;

            if (_isReloading)
            {
                float dur = Mathf.Max(0.1f, _actionEndTime - _actionStartTime);
                float progress = Mathf.Clamp01((Time.time - _actionStartTime) / dur);
                float dipEnvelope = Mathf.Sin(progress * Mathf.PI);

                reloadPos = new Vector3(-0.04f, -0.10f, -0.03f) * dipEnvelope;
                reloadRot = new Vector3(22.0f, -14.0f, 24.0f) * dipEnvelope;

                if (_isUnjamming)
                {
                    // Rack bolt carrier back sharply mid-unjam
                    if (progress > 0.35f && progress < 0.72f)
                    {
                        float bt = (progress - 0.35f) / 0.37f;
                        unjamBoltPull = -boltBlowbackDistance * Mathf.Sin(bt * Mathf.PI);
                    }
                }
                else
                {
                    // Drop magazine out of magwell (0.16..0.86)
                    if (progress > 0.16f && progress < 0.86f)
                    {
                        float mt = (progress - 0.16f) / 0.70f;
                        magDropOffset = -0.24f * Mathf.Sin(mt * Mathf.PI);
                    }
                }
            }

            // 4. Bolt carrier blowback recovery & ADS Lerp
            _boltOffsetZ = Mathf.Lerp(_boltOffsetZ, 0.0f, 1.0f - Mathf.Exp(-boltReturnSpeed * dt));
            if (boltCarrier != null)
            {
                boltCarrier.localPosition = _baseBoltLocalPos + new Vector3(0.0f, 0.0f, _boltOffsetZ + unjamBoltPull);
            }
            if (magazinePivot != null)
            {
                magazinePivot.localPosition = _baseMagLocalPos + new Vector3(0.0f, magDropOffset, 0.0f);
            }

            if (weaponViewmodel != null)
            {
                Vector3 anchorPos = Vector3.Lerp(_baseViewmodelPos, adsViewmodelPosition, _adsBlend);
                Quaternion anchorRot = Quaternion.Slerp(_baseViewmodelRot, Quaternion.Euler(adsViewmodelRotation), _adsBlend);

                weaponViewmodel.localPosition = anchorPos + _currentKickPos + _currentSwayPos + breathOffset + bobOffset + sprintPos + reloadPos;
                weaponViewmodel.localRotation = anchorRot * Quaternion.Euler(_currentKickRot + _currentSwayRot + sprintRot + reloadRot);
            }
        }

        private void StartReload()
        {
            _isReloading = true;
            _isUnjamming = false;
            _actionStartTime = Time.time;
            _actionEndTime = Time.time + reloadDuration;
            PlayClip(reloadClip);
        }

        private void StartUnjam()
        {
            _isReloading = true;
            _isUnjamming = true;
            _actionStartTime = Time.time;
            _actionEndTime = Time.time + unjamDuration;
            PlayClip(unjamClip != null ? unjamClip : reloadClip);
        }

        private void UpdateReloadOrUnjam()
        {
            if (!_isReloading || Time.time < _actionEndTime)
            {
                return;
            }

            if (_isUnjamming)
            {
                _isJammed = false;
            }
            else
            {
                int needed = magazineSize - ammoInMag;
                int loaded = Mathf.Min(needed, reserveAmmo);
                ammoInMag += loaded;
                reserveAmmo -= loaded;
            }

            _isReloading = false;
            _isUnjamming = false;
        }

        private int FindFreeBulletSlot()
        {
            for (int i = 0; i < MaxActiveBullets; i++)
            {
                if (!_bullets[i].active)
                {
                    return i;
                }
            }
            return -1;
        }

        private bool IsFireTriggerPressed()
        {
            #if UNITY_EDITOR || UNITY_STANDALONE
            if (Input.GetMouseButton(0))
            {
                return true;
            }
            #endif

            if (!string.IsNullOrEmpty(fireTriggerAxis))
            {
                try
                {
                    // Xbox 360 Right Trigger usually maps to > 0.25 on dedicated trigger axis
                    if (Input.GetAxis(fireTriggerAxis) > 0.25f)
                    {
                        return true;
                    }
                }
                catch
                {
                    // Ignore missing axis during early prototyping
                }
            }

            return false;
        }

        private bool IsAimTriggerPressed()
        {
            #if UNITY_EDITOR || UNITY_STANDALONE
            if (Input.GetMouseButton(1))
            {
                return true;
            }
            #endif

            if (!string.IsNullOrEmpty(aimTriggerAxis))
            {
                try
                {
                    if (Input.GetAxis(aimTriggerAxis) > 0.25f)
                    {
                        return true;
                    }
                }
                catch
                {
                    // Ignore missing axis during early prototyping
                }
            }

            return false;
        }

        private void PlayClip(AudioClip clip)
        {
            if (weaponAudio != null && clip != null)
            {
                weaponAudio.PlayOneShot(clip);
            }
        }
    }
}
