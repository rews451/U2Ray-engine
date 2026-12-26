// Unity 5.3 / 5.4 (C# 4.0) — Xbox 360 target (512 MB RAM, zero per-frame GC allocations)
// Lightweight human Bandit AI with cover tactics (no NavMesh required):
// - Staggered AI brain update every 0.25s
// - States: Guard -> Alert -> MoveToCover -> CombatFire (short bursts + pooled tracer) -> Reload -> Dead
// - Reacts to gunshots and active player flashlight
// - Headshot damage multiplier via BanditHeadHitbox + pre-allocated loot drop on death
// - Zero-alloc radar blip export for PDAMinimap

using System.Collections.Generic;
using UnityEngine;

namespace StalkerRemake
{
    [RequireComponent(typeof(CharacterController))]
    public class BanditAI : MonoBehaviour
    {
        public enum BanditState
        {
            Guard,
            Alert,
            MoveToCover,
            CombatFire,
            Reload,
            Dead
        }

        private static readonly List<BanditAI> _activeBandits = new List<BanditAI>(16);

        [Header("References")]
        public PlayerController360 playerTarget;
        public Transform muzzlePoint;
        public Transform[] coverPoints;
        public PickupItem preallocatedLootDrop;
        public Light muzzleFlashLight;

        [Header("Sensing & Timing")]
        public float aiTickInterval = 0.25f;
        public float sightRange = 24.0f;
        public float flashlightBonusRange = 10.0f;
        public float loseTargetRange = 42.0f;
        public float hearingRadiusMultiplier = 1.0f;
        public LayerMask obstacleMask = ~0;

        [Header("Movement & Cover")]
        public float runSpeed = 3.9f;
        public float turnSpeed = 8.0f;
        public float gravity = -18.0f;
        public float preferredCombatRange = 16.0f;

        [Header("Weapon & Bursts")]
        public int magCapacity = 15;
        public int burstMinRounds = 3;
        public int burstMaxRounds = 4;
        public float shotInterval = 0.14f;
        public float burstPauseMin = 0.9f;
        public float burstPauseMax = 1.65f;
        public float reloadDuration = 2.1f;
        public float bulletDamage = 11.0f;
        public float spreadDegrees = 3.8f;

        [Header("Health & Radar")]
        public float maxHealth = 90.0f;
        public float headshotMultiplier = 2.5f;
        public float radarPassiveRange = 16.0f;
        public float radarNoiseMemory = 5.0f;

        private CharacterController _controller;
        private PlayerStatus _playerStatus;
        private Renderer[] _renderers;
        private Color[] _baseColors;
        private LineRenderer _tracerLine;

        private BanditState _state = BanditState.Guard;
        private Vector3 _guardPos;
        private Vector3 _moveGoal;
        private Vector3 _steerDir;
        private Vector3 _lastKnownPlayerPos;
        private float _verticalVelocity;
        private float _health;
        private int _ammoInMag;
        private int _burstShotsLeft;
        private float _nextAiTick;
        private float _nextShotTime;
        private float _reloadEndTime;
        private float _tracerHideTime;
        private float _muzzleHideTime;
        private float _hitFlashTimer;
        private float _lastNoiseTime = -99.0f;
        private float _guardYawBase;
        private bool _hasAlerted;

        public BanditState CurrentState { get { return _state; } }

        private void Awake()
        {
            _controller = GetComponent<CharacterController>();
            _guardPos = transform.position;
            _guardYawBase = transform.eulerAngles.y;
            _moveGoal = _guardPos;
            _health = maxHealth;
            _ammoInMag = magCapacity;

            _renderers = GetComponentsInChildren<Renderer>();
            _baseColors = new Color[_renderers.Length];
            for (int i = 0; i < _renderers.Length; i++)
            {
                if (_renderers[i] != null && _renderers[i].material != null)
                {
                    _baseColors[i] = _renderers[i].material.color;
                }
            }

            CreateTracerRenderer();
            if (muzzleFlashLight != null)
            {
                muzzleFlashLight.enabled = false;
            }
        }

        private void OnEnable()
        {
            if (!_activeBandits.Contains(this))
            {
                _activeBandits.Add(this);
            }
        }

        private void OnDisable()
        {
            _activeBandits.Remove(this);
        }

        private void Start()
        {
            if (playerTarget == null)
            {
                playerTarget = FindObjectOfType<PlayerController360>();
            }
            if (playerTarget != null)
            {
                _playerStatus = playerTarget.GetComponent<PlayerStatus>();
            }

            EnsureLootPreallocated();
            // Stagger AI ticks across bandits to keep Xbox 360 frame time flat
            _nextAiTick = Time.time + Random.Range(0.0f, aiTickInterval);
        }

        private void Update()
        {
            float dt = Time.deltaTime;
            if (dt <= 0.0f)
            {
                return;
            }

            UpdateHitFlash(dt);
            UpdateTracerAndFlash();

            if (_state == BanditState.Dead)
            {
                return;
            }

            // Pause hostile combat while player is in Trader or Pause/Settings menu
            if (TraderBunker.IsMenuOpen || SettingsMenu.IsMenuOpen)
            {
                return;
            }

            if (Time.time >= _nextAiTick)
            {
                _nextAiTick = Time.time + aiTickInterval;
                RunBrainTick();
            }

            if (_state == BanditState.CombatFire)
            {
                UpdateBurstShooting();
            }
            else if (_state == BanditState.Reload && Time.time >= _reloadEndTime)
            {
                _ammoInMag = magCapacity;
                _state = BanditState.CombatFire;
                _burstShotsLeft = Random.Range(burstMinRounds, burstMaxRounds + 1);
                _nextShotTime = Time.time + 0.35f;
            }

            MoveCharacter(dt);
        }

        private void RunBrainTick()
        {
            if (playerTarget == null)
            {
                return;
            }

            Vector3 playerPos = playerTarget.transform.position;
            float dist = Vector3.Distance(transform.position, playerPos);
            float effectiveSight = sightRange + (playerTarget.IsFlashlightOn ? flashlightBonusRange : 0.0f);
            bool canSee = (dist <= effectiveSight) && HasLineOfSight(playerPos);

            if (canSee)
            {
                _lastKnownPlayerPos = playerPos;
            }

            if (_state == BanditState.Guard)
            {
                if (canSee)
                {
                    EnterAlertAndSeekCover(playerPos);
                }
                else
                {
                    // Gentle watch sweep on guard post
                    float sweep = Mathf.Sin(Time.time * 0.7f + _guardYawBase) * 35.0f;
                    Quaternion look = Quaternion.Euler(0.0f, _guardYawBase + sweep, 0.0f);
                    _steerDir = look * Vector3.forward;
                }
                return;
            }

            if (_state == BanditState.Alert)
            {
                if (canSee)
                {
                    EnterCoverOrFight(playerPos);
                }
                else
                {
                    // Face last heard direction and advance cautiously if far
                    Vector3 toLast = _lastKnownPlayerPos - transform.position;
                    toLast.y = 0.0f;
                    if (toLast.sqrMagnitude > 36.0f)
                    {
                        _moveGoal = _lastKnownPlayerPos;
                        ComputeSteerToward(_moveGoal);
                    }
                    else
                    {
                        _steerDir = toLast.sqrMagnitude > 0.01f ? toLast.normalized : transform.forward;
                    }
                }
                return;
            }

            if (_state == BanditState.MoveToCover)
            {
                Vector3 toGoal = _moveGoal - transform.position;
                toGoal.y = 0.0f;
                if (toGoal.sqrMagnitude < 1.35f)
                {
                    _steerDir = Vector3.zero;
                    _state = BanditState.CombatFire;
                    _burstShotsLeft = Random.Range(burstMinRounds, burstMaxRounds + 1);
                    _nextShotTime = Time.time + 0.35f;
                }
                else
                {
                    ComputeSteerToward(_moveGoal);
                }
                return;
            }

            if (_state == BanditState.CombatFire || _state == BanditState.Reload)
            {
                if (dist > loseTargetRange)
                {
                    _state = BanditState.Guard;
                    _hasAlerted = false;
                    return;
                }

                // Face player while firing or reloading
                Vector3 face = (canSee ? playerPos : _lastKnownPlayerPos) - transform.position;
                face.y = 0.0f;
                if (face.sqrMagnitude > 0.01f)
                {
                    _steerDir = face.normalized;
                }

                // If line of sight is blocked and not reloading, reposition toward cover or flank
                if (!canSee && _state == BanditState.CombatFire && dist > preferredCombatRange * 0.8f)
                {
                    _moveGoal = _lastKnownPlayerPos;
                    _state = BanditState.MoveToCover;
                    ComputeSteerToward(_moveGoal);
                }
            }
        }

        private void EnterAlertAndSeekCover(Vector3 threatPos)
        {
            _lastKnownPlayerPos = threatPos;
            _lastNoiseTime = Time.time;

            if (!_hasAlerted)
            {
                _hasAlerted = true;
                SoundManager sm = SoundManager.Instance;
                sm.Play3D(sm.BanditAlertClip, transform.position + Vector3.up * 1.5f, 0.72f, Random.Range(0.94f, 1.08f), 32.0f);
            }

            EnterCoverOrFight(threatPos);
        }

        private void EnterCoverOrFight(Vector3 threatPos)
        {
            Vector3 chosenCover;
            if (TryFindBestCover(threatPos, out chosenCover))
            {
                _moveGoal = chosenCover;
                _state = BanditState.MoveToCover;
                ComputeSteerToward(_moveGoal);
            }
            else
            {
                _state = BanditState.CombatFire;
                _burstShotsLeft = Random.Range(burstMinRounds, burstMaxRounds + 1);
                _nextShotTime = Time.time + 0.45f;
            }
        }

        private bool TryFindBestCover(Vector3 threatPos, out Vector3 bestCoverPos)
        {
            bestCoverPos = transform.position;
            if (coverPoints == null || coverPoints.Length == 0)
            {
                return false;
            }

            float bestScore = float.MaxValue;
            bool found = false;

            for (int i = 0; i < coverPoints.Length; i++)
            {
                Transform cp = coverPoints[i];
                if (cp == null)
                {
                    continue;
                }

                Vector3 coverPos = cp.position;
                float distToSelf = Vector3.Distance(transform.position, coverPos);
                float distToThreat = Vector3.Distance(coverPos, threatPos);
                if (distToSelf < 1.2f || distToThreat < 5.0f || distToSelf > 18.0f)
                {
                    continue;
                }

                // Prefer nearby cover at good firing distance
                float score = distToSelf + Mathf.Abs(distToThreat - preferredCombatRange) * 0.45f;
                if (score < bestScore)
                {
                    bestScore = score;
                    bestCoverPos = coverPos;
                    found = true;
                }
            }

            return found;
        }

        private void UpdateBurstShooting()
        {
            if (playerTarget == null || Time.time < _nextShotTime)
            {
                return;
            }

            if (_ammoInMag <= 0)
            {
                _state = BanditState.Reload;
                _reloadEndTime = Time.time + reloadDuration;
                SoundManager sm = SoundManager.Instance;
                sm.Play3D(sm.ReloadClip, transform.position + Vector3.up * 1.4f, 0.50f, 1.0f, 20.0f);
                return;
            }

            if (!HasLineOfSight(playerTarget.transform.position))
            {
                _nextShotTime = Time.time + 0.25f;
                return;
            }

            FireSingleRound();
            _ammoInMag--;
            _burstShotsLeft--;

            if (_burstShotsLeft <= 0)
            {
                _burstShotsLeft = Random.Range(burstMinRounds, burstMaxRounds + 1);
                _nextShotTime = Time.time + Random.Range(burstPauseMin, burstPauseMax);
            }
            else
            {
                _nextShotTime = Time.time + shotInterval;
            }
        }

        private void FireSingleRound()
        {
            Vector3 origin = (muzzlePoint != null) ? muzzlePoint.position : (transform.position + Vector3.up * 1.45f + transform.forward * 0.4f);
            Vector3 targetPoint = playerTarget.transform.position + Vector3.up * 1.25f;
            Vector3 baseDir = (targetPoint - origin).normalized;

            Quaternion spreadRot = Quaternion.Euler(
                Random.Range(-spreadDegrees, spreadDegrees),
                Random.Range(-spreadDegrees, spreadDegrees),
                0.0f
            );
            Vector3 shotDir = spreadRot * baseDir;

            Vector3 endPoint = origin + shotDir * 48.0f;
            RaycastHit hit;
            if (Physics.Raycast(origin, shotDir, out hit, 48.0f, obstacleMask, QueryTriggerInteraction.Ignore))
            {
                endPoint = hit.point;
                if (hit.collider != null && playerTarget != null && hit.collider.transform == playerTarget.transform)
                {
                    if (_playerStatus != null)
                    {
                        _playerStatus.TakeDamage(bulletDamage);
                    }
                    else
                    {
                        playerTarget.SendMessage("TakeDamage", bulletDamage, SendMessageOptions.DontRequireReceiver);
                    }
                }
            }

            // Show pooled tracer line & muzzle light pulse
            if (_tracerLine != null)
            {
                _tracerLine.SetPosition(0, origin);
                _tracerLine.SetPosition(1, endPoint);
                _tracerLine.enabled = true;
                _tracerHideTime = Time.time + 0.055f;
            }

            if (muzzleFlashLight != null)
            {
                muzzleFlashLight.enabled = true;
                _muzzleHideTime = Time.time + 0.05f;
            }

            _lastNoiseTime = Time.time;
            SoundManager sm = SoundManager.Instance;
            sm.Play3D(sm.BanditShotClip, origin, 0.78f, Random.Range(0.94f, 1.07f), 42.0f);
        }

        private void ComputeSteerToward(Vector3 goal)
        {
            Vector3 desired = goal - transform.position;
            desired.y = 0.0f;
            if (desired.sqrMagnitude < 0.02f)
            {
                _steerDir = Vector3.zero;
                return;
            }
            desired.Normalize();

            // Lightweight single-ray obstacle sidestep
            Vector3 probe = transform.position + Vector3.up * 0.9f;
            RaycastHit hit;
            if (Physics.Raycast(probe, desired, out hit, 1.5f, obstacleMask, QueryTriggerInteraction.Ignore))
            {
                Vector3 side = Vector3.Cross(Vector3.up, hit.normal).normalized;
                desired = (desired * 0.35f + side * 0.85f).normalized;
            }

            _steerDir = desired;
        }

        private void MoveCharacter(float dt)
        {
            if (_steerDir.sqrMagnitude > 0.001f)
            {
                Quaternion targetRot = Quaternion.LookRotation(_steerDir, Vector3.up);
                transform.rotation = Quaternion.Slerp(transform.rotation, targetRot, 1.0f - Mathf.Exp(-turnSpeed * dt));
            }

            float speed = (_state == BanditState.MoveToCover || _state == BanditState.Alert) ? runSpeed : 0.0f;
            if (_state == BanditState.Alert)
            {
                Vector3 toLast = _lastKnownPlayerPos - transform.position;
                toLast.y = 0.0f;
                if (toLast.sqrMagnitude <= 36.0f)
                {
                    speed = 0.0f;
                }
            }

            if (_controller.isGrounded && _verticalVelocity < 0.0f)
            {
                _verticalVelocity = -2.0f;
            }
            _verticalVelocity += gravity * dt;

            Vector3 vel = _steerDir * speed;
            vel.y = _verticalVelocity;
            _controller.Move(vel * dt);
        }

        /// <summary>
        /// Standard body damage entry point called by BallisticsWeapon.cs.
        /// </summary>
        public void TakeDamage(float damage)
        {
            ApplyDamageInternal(damage, false);
        }

        /// <summary>
        /// Called by BanditHeadHitbox for headshot multiplier damage.
        /// </summary>
        public void TakeHeadshotDamage(float baseDamage)
        {
            ApplyDamageInternal(baseDamage * headshotMultiplier, true);
        }

        private void ApplyDamageInternal(float damage, bool isHeadshot)
        {
            if (_state == BanditState.Dead || damage <= 0.0f)
            {
                return;
            }

            _health -= damage;
            _hitFlashTimer = 0.14f;
            SetFlashColor(isHeadshot ? new Color(1.0f, 0.85f, 0.15f) : new Color(0.95f, 0.18f, 0.12f));

            if (_health <= 0.0f)
            {
                Die();
                return;
            }

            if (playerTarget != null)
            {
                EnterAlertAndSeekCover(playerTarget.transform.position);
            }
        }

        public void OnHearGunshot(Vector3 origin, float hearingRadius)
        {
            if (_state == BanditState.Dead || _state == BanditState.CombatFire || _state == BanditState.MoveToCover)
            {
                return;
            }

            if (Vector3.Distance(transform.position, origin) <= hearingRadius * hearingRadiusMultiplier)
            {
                EnterAlertAndSeekCover(origin);
            }
        }

        private void Die()
        {
            _state = BanditState.Dead;
            _steerDir = Vector3.zero;
            if (_tracerLine != null) _tracerLine.enabled = false;
            if (muzzleFlashLight != null) muzzleFlashLight.enabled = false;
            if (_controller != null) _controller.enabled = false;

            BanditHeadHitbox headBox = GetComponentInChildren<BanditHeadHitbox>();
            if (headBox != null)
            {
                Collider col = headBox.GetComponent<Collider>();
                if (col != null) col.enabled = false;
            }

            // Simple fallen body pose
            transform.Rotate(85.0f, 0.0f, 0.0f);
            transform.position = new Vector3(transform.position.x, 0.25f, transform.position.z);

            // Enable pre-allocated loot drop with zero runtime Instantiate
            if (preallocatedLootDrop != null)
            {
                preallocatedLootDrop.transform.SetParent(null, true);
                preallocatedLootDrop.transform.position = new Vector3(transform.position.x + 0.45f, 0.20f, transform.position.z);
                preallocatedLootDrop.transform.rotation = Quaternion.identity;
                preallocatedLootDrop.gameObject.SetActive(true);
            }
        }

        private void EnsureLootPreallocated()
        {
            if (preallocatedLootDrop != null)
            {
                preallocatedLootDrop.gameObject.SetActive(false);
                return;
            }

            GameObject loot = GameObject.CreatePrimitive(PrimitiveType.Cube);
            loot.name = name + "_Loot";
            Object.Destroy(loot.GetComponent<Collider>());
            loot.transform.SetParent(transform, false);

            PickupItem pickup = loot.AddComponent<PickupItem>();
            float r = Random.value;
            if (r < 0.50f)
            {
                pickup.kind = PickupItem.PickupKind.Ammo545;
                pickup.displayName = "5.45x39 Ammo";
                pickup.quantity = 30;
                loot.transform.localScale = new Vector3(0.36f, 0.20f, 0.24f);
            }
            else if (r < 0.80f)
            {
                pickup.kind = PickupItem.PickupKind.Bandage;
                pickup.displayName = "Bandage";
                pickup.quantity = 1;
                loot.transform.localScale = new Vector3(0.20f, 0.10f, 0.16f);
            }
            else
            {
                pickup.kind = PickupItem.PickupKind.Medkit;
                pickup.displayName = "Medkit AI-2";
                pickup.quantity = 1;
                loot.transform.localScale = new Vector3(0.24f, 0.12f, 0.20f);
            }

            pickup.gentleSpin = true;
            loot.SetActive(false);
            preallocatedLootDrop = pickup;
        }

        private void CreateTracerRenderer()
        {
            GameObject tracerObj = new GameObject("TracerLine");
            tracerObj.transform.SetParent(transform, false);
            _tracerLine = tracerObj.AddComponent<LineRenderer>();
            _tracerLine.SetVertexCount(2);
            _tracerLine.SetWidth(0.03f, 0.015f);
            Shader sh = Shader.Find("Particles/Additive");
            if (sh == null) sh = Shader.Find("Sprites/Default");
            if (sh != null)
            {
                _tracerLine.material = new Material(sh);
            }
            _tracerLine.SetColors(new Color(1.0f, 0.82f, 0.32f, 0.95f), new Color(1.0f, 0.45f, 0.10f, 0.15f));
            _tracerLine.enabled = false;
        }

        private void UpdateTracerAndFlash()
        {
            if (_tracerLine != null && _tracerLine.enabled && Time.time >= _tracerHideTime)
            {
                _tracerLine.enabled = false;
            }
            if (muzzleFlashLight != null && muzzleFlashLight.enabled && Time.time >= _muzzleHideTime)
            {
                muzzleFlashLight.enabled = false;
            }
        }

        private bool HasLineOfSight(Vector3 targetPos)
        {
            Vector3 eye = transform.position + Vector3.up * 1.55f;
            Vector3 targetCenter = targetPos + Vector3.up * 1.15f;
            Vector3 diff = targetCenter - eye;
            float dist = diff.magnitude;
            if (dist < 0.2f)
            {
                return true;
            }

            RaycastHit hit;
            if (Physics.Raycast(eye, diff / dist, out hit, dist, obstacleMask, QueryTriggerInteraction.Ignore))
            {
                return playerTarget != null && hit.collider.transform == playerTarget.transform;
            }
            return true;
        }

        private void UpdateHitFlash(float dt)
        {
            if (_hitFlashTimer <= 0.0f)
            {
                return;
            }

            _hitFlashTimer -= dt;
            if (_hitFlashTimer <= 0.0f)
            {
                for (int i = 0; i < _renderers.Length; i++)
                {
                    if (_renderers[i] != null && _renderers[i].material != null)
                    {
                        _renderers[i].material.color = _baseColors[i];
                    }
                }
            }
        }

        private void SetFlashColor(Color col)
        {
            for (int i = 0; i < _renderers.Length; i++)
            {
                if (_renderers[i] != null && _renderers[i].material != null)
                {
                    _renderers[i].material.color = col;
                }
            }
        }

        public static void NotifyGunshot(Vector3 origin, float hearingRadius)
        {
            for (int i = 0; i < _activeBandits.Count; i++)
            {
                BanditAI b = _activeBandits[i];
                if (b != null)
                {
                    b.OnHearGunshot(origin, hearingRadius);
                }
            }
        }

        /// <summary>
        /// Zero-alloc radar blip query for hostile bandits (shown when close or firing/alerted).
        /// </summary>
        public static int FillRadarBlips(
            Vector3 playerPos,
            float maxRange,
            Vector3[] outPositions,
            bool[] outFiringOrAlert,
            int maxCount)
        {
            int written = 0;
            float maxRangeSqr = maxRange * maxRange;
            float now = Time.time;

            for (int i = 0; i < _activeBandits.Count && written < maxCount; i++)
            {
                BanditAI b = _activeBandits[i];
                if (b == null || b._state == BanditState.Dead)
                {
                    continue;
                }

                Vector3 diff = b.transform.position - playerPos;
                diff.y = 0.0f;
                float sqrDist = diff.sqrMagnitude;
                if (sqrDist > maxRangeSqr)
                {
                    continue;
                }

                bool alerted = (b._state != BanditState.Guard);
                bool recentlyFired = (now - b._lastNoiseTime) <= b.radarNoiseMemory;
                bool closeEnough = sqrDist <= (b.radarPassiveRange * b.radarPassiveRange);

                if (alerted || recentlyFired || closeEnough)
                {
                    outPositions[written] = b.transform.position;
                    outFiringOrAlert[written] = alerted || recentlyFired;
                    written++;
                }
            }

            return written;
        }
    }

    /// <summary>
    /// Attached to a bandit's head collider to apply headshot damage multiplier
    /// automatically when struck by BallisticsWeapon.cs.
    /// </summary>
    public class BanditHeadHitbox : MonoBehaviour
    {
        public BanditAI owner;

        public void TakeDamage(float damage)
        {
            if (owner != null)
            {
                owner.TakeHeadshotDamage(damage);
            }
        }
    }
}
