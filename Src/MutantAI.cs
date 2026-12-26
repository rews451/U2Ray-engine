// Unity 5.3 / 5.4 (C# 4.0) — Xbox 360 target (PowerPC / 512 MB RAM)
// Lightweight S.T.A.L.K.E.R. Blind Dog ("Слепой пёс") AI:
// - CharacterController-driven (no NavMesh bake required, zero per-frame pathfinding)
// - Throttled AI brain update every 0.25s
// - Patrols territory, reacts to gunshots & active flashlight, chases/attacks player,
//   and takes damage from BallisticsWeapon.cs

using System.Collections.Generic;
using UnityEngine;

namespace StalkerRemake
{
    [RequireComponent(typeof(CharacterController))]
    public class MutantAI : MonoBehaviour
    {
        public enum AIState
        {
            Patrol,
            Investigate,
            Chase,
            Attack,
            Dead
        }

        private static readonly List<MutantAI> _activeMutants = new List<MutantAI>();

        [Header("Target & Sensing")]
        public PlayerController360 playerTarget;
        public float aiTickInterval = 0.25f;
        public float sightRange = 14.0f;
        public float flashlightBonusRange = 9.0f;
        public float loseTargetRange = 28.0f;
        public float hearingMultiplier = 1.0f;
        public LayerMask obstacleMask = ~0;

        [Header("Movement")]
        public float patrolRadius = 8.0f;
        public float patrolSpeed = 2.2f;
        public float investigateSpeed = 3.6f;
        public float chaseSpeed = 5.4f;
        public float turnSpeed = 7.5f;
        public float gravity = -18.0f;

        [Header("Combat & Health")]
        public float maxHealth = 75.0f;
        public float attackRange = 1.85f;
        public float attackDamage = 18.0f;
        public float attackCooldown = 1.15f;
        [Range(0.0f, 1.0f)]
        public float biteBleedChance = 0.65f;
        [Range(0.1f, 1.0f)]
        public float biteBleedSeverity = 0.45f;

        [Header("Loot & Radar")]
        public PickupItem tailLootDrop;
        public float radarPassiveRange = 12.0f;
        public float radarNoiseMemory = 4.5f;

        private CharacterController _controller;
        private PlayerStatus _playerStatus;
        private Renderer[] _renderers;
        private Color[] _baseColors;

        private AIState _state = AIState.Patrol;
        private Vector3 _homePosition;
        private Vector3 _moveGoal;
        private Vector3 _steerDirection;
        private float _verticalVelocity;
        private float _health;
        private float _nextAiTick;
        private float _nextAttackTime;
        private float _nextVocalTime;
        private float _lastNoiseTime = -99.0f;
        private float _hitFlashTimer;
        private float _investigateTimer;
        private float _strafeSign = 1.0f;

        public AIState CurrentState { get { return _state; } }

        private void Awake()
        {
            _controller = GetComponent<CharacterController>();
            _homePosition = transform.position;
            _moveGoal = _homePosition;
            _health = maxHealth;
            _strafeSign = (Random.value > 0.5f) ? 1.0f : -1.0f;

            _renderers = GetComponentsInChildren<Renderer>();
            _baseColors = new Color[_renderers.Length];
            for (int i = 0; i < _renderers.Length; i++)
            {
                if (_renderers[i] != null && _renderers[i].material != null)
                {
                    _baseColors[i] = _renderers[i].material.color;
                }
            }
        }

        private void OnEnable()
        {
            if (!_activeMutants.Contains(this))
            {
                _activeMutants.Add(this);
            }
        }

        private void OnDisable()
        {
            _activeMutants.Remove(this);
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

            EnsureTailLootPreallocated();
            PickNextPatrolPoint();
            // Stagger AI ticks across mutants so they never spike the same Xbox 360 frame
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

            if (_state == AIState.Dead || TraderBunker.IsMenuOpen || SettingsMenu.IsMenuOpen)
            {
                return;
            }

            if (Time.time >= _nextAiTick)
            {
                _nextAiTick = Time.time + aiTickInterval;
                RunBrainTick();
            }

            MoveCharacter(dt);
        }

        private void RunBrainTick()
        {
            if (playerTarget != null)
            {
                Vector3 toPlayer = playerTarget.transform.position - transform.position;
                float distToPlayer = toPlayer.magnitude;

                float effectiveSight = sightRange + (playerTarget.IsFlashlightOn ? flashlightBonusRange : 0.0f);

                if (_state == AIState.Patrol || _state == AIState.Investigate)
                {
                    if (distToPlayer <= effectiveSight && HasLineOfSight(playerTarget.transform.position))
                    {
                        _state = AIState.Chase;
                        PlayVocal(false);
                    }
                }
                else if (_state == AIState.Chase || _state == AIState.Attack)
                {
                    if (distToPlayer > loseTargetRange)
                    {
                        _state = AIState.Patrol;
                        PickNextPatrolPoint();
                    }
                    else if (distToPlayer <= attackRange)
                    {
                        _state = AIState.Attack;
                        TryAttackPlayer();
                    }
                    else
                    {
                        _state = AIState.Chase;
                        _moveGoal = playerTarget.transform.position;
                    }
                }
            }

            if (_state == AIState.Patrol)
            {
                Vector3 toGoal = _moveGoal - transform.position;
                toGoal.y = 0.0f;
                if (toGoal.sqrMagnitude < 1.5f)
                {
                    PickNextPatrolPoint();
                }
            }
            else if (_state == AIState.Investigate)
            {
                _investigateTimer -= aiTickInterval;
                Vector3 toGoal = _moveGoal - transform.position;
                toGoal.y = 0.0f;
                if (toGoal.sqrMagnitude < 2.2f || _investigateTimer <= 0.0f)
                {
                    _state = AIState.Patrol;
                    PickNextPatrolPoint();
                }
            }

            ComputeSteerDirection();
        }

        private void ComputeSteerDirection()
        {
            if (_state == AIState.Attack && playerTarget != null)
            {
                Vector3 face = playerTarget.transform.position - transform.position;
                face.y = 0.0f;
                _steerDirection = face.sqrMagnitude > 0.001f ? face.normalized : transform.forward;
                return;
            }

            Vector3 desired = _moveGoal - transform.position;
            desired.y = 0.0f;
            if (desired.sqrMagnitude < 0.01f)
            {
                _steerDirection = Vector3.zero;
                return;
            }

            desired.Normalize();

            // Subtle blind-dog flanking weave while chasing
            if (_state == AIState.Chase)
            {
                Vector3 side = new Vector3(-desired.z, 0.0f, desired.x) * (_strafeSign * 0.25f);
                desired = (desired + side).normalized;
            }

            // Lightweight single-ray obstacle avoidance (executed only once per 0.25s)
            Vector3 probeOrigin = transform.position + Vector3.up * 0.45f;
            RaycastHit hit;
            if (Physics.Raycast(probeOrigin, desired, out hit, 1.7f, obstacleMask, QueryTriggerInteraction.Ignore))
            {
                if (playerTarget == null || hit.collider.transform != playerTarget.transform)
                {
                    Vector3 avoid = Vector3.Cross(Vector3.up, hit.normal).normalized * _strafeSign;
                    desired = (desired * 0.35f + avoid * 0.85f).normalized;
                }
            }

            _steerDirection = desired;
        }

        private void MoveCharacter(float dt)
        {
            if (_steerDirection.sqrMagnitude > 0.001f)
            {
                Quaternion targetRot = Quaternion.LookRotation(_steerDirection, Vector3.up);
                transform.rotation = Quaternion.Slerp(transform.rotation, targetRot, 1.0f - Mathf.Exp(-turnSpeed * dt));
            }

            float speed = 0.0f;
            if (_state == AIState.Patrol) speed = patrolSpeed;
            else if (_state == AIState.Investigate) speed = investigateSpeed;
            else if (_state == AIState.Chase) speed = chaseSpeed;

            if (_controller.isGrounded && _verticalVelocity < 0.0f)
            {
                _verticalVelocity = -2.0f;
            }
            _verticalVelocity += gravity * dt;

            Vector3 vel = _steerDirection * speed;
            vel.y = _verticalVelocity;
            _controller.Move(vel * dt);
        }

        private void TryAttackPlayer()
        {
            if (playerTarget == null || Time.time < _nextAttackTime)
            {
                return;
            }

            _nextAttackTime = Time.time + attackCooldown;
            _strafeSign = -_strafeSign;
            PlayVocal(false);

            if (_playerStatus != null)
            {
                _playerStatus.TakeBiteDamage(attackDamage, biteBleedChance, biteBleedSeverity);
            }
            else
            {
                playerTarget.SendMessage("TakeDamage", attackDamage, SendMessageOptions.DontRequireReceiver);
            }
        }

        public void TakeDamage(float damage)
        {
            if (_state == AIState.Dead || damage <= 0.0f)
            {
                return;
            }

            _health -= damage;
            _hitFlashTimer = 0.14f;
            SetFlashColor(new Color(0.95f, 0.18f, 0.12f));
            PlayVocal(true);

            if (_health <= 0.0f)
            {
                Die();
                return;
            }

            // Immediately aggro onto player when shot
            if (playerTarget != null)
            {
                _state = AIState.Chase;
                _moveGoal = playerTarget.transform.position;
            }
        }

        public void OnHearSound(Vector3 soundOrigin, float soundRadius)
        {
            if (_state == AIState.Dead || _state == AIState.Chase || _state == AIState.Attack)
            {
                return;
            }

            float effectiveRadius = soundRadius * hearingMultiplier;
            if (Vector3.Distance(transform.position, soundOrigin) <= effectiveRadius)
            {
                _state = AIState.Investigate;
                _moveGoal = soundOrigin;
                _investigateTimer = 6.5f;
                PlayVocal(false);
            }
        }

        private void Die()
        {
            _state = AIState.Dead;
            _steerDirection = Vector3.zero;
            if (_controller != null)
            {
                _controller.enabled = false;
            }

            // Tip over on side as simple prototype death pose
            transform.Rotate(0.0f, 0.0f, 90.0f);
            transform.position = new Vector3(transform.position.x, Mathf.Max(0.25f, transform.position.y - 0.25f), transform.position.z);

            // Activate pre-allocated Blind Dog Tail loot drop with zero runtime Instantiate
            if (tailLootDrop != null)
            {
                tailLootDrop.transform.SetParent(null, true);
                tailLootDrop.transform.position = new Vector3(transform.position.x, 0.22f, transform.position.z);
                tailLootDrop.transform.rotation = Quaternion.identity;
                tailLootDrop.gameObject.SetActive(true);
            }
        }

        private void EnsureTailLootPreallocated()
        {
            if (tailLootDrop != null)
            {
                tailLootDrop.gameObject.SetActive(false);
                return;
            }

            GameObject tailObj = GameObject.CreatePrimitive(PrimitiveType.Capsule);
            tailObj.name = name + "_TailLoot";
            Object.Destroy(tailObj.GetComponent<Collider>());
            tailObj.transform.SetParent(transform, false);
            tailObj.transform.localScale = new Vector3(0.14f, 0.22f, 0.14f);

            Renderer rend = tailObj.GetComponent<Renderer>();
            if (rend != null && _renderers != null && _renderers.Length > 0 && _renderers[0] != null)
            {
                rend.sharedMaterial = _renderers[0].sharedMaterial;
            }

            PickupItem pickup = tailObj.AddComponent<PickupItem>();
            pickup.kind = PickupItem.PickupKind.BlindDogTail;
            pickup.displayName = "Blind Dog Tail";
            pickup.quantity = 1;
            pickup.gentleSpin = true;

            tailObj.SetActive(false);
            tailLootDrop = pickup;
        }

        private void PickNextPatrolPoint()
        {
            Vector2 rnd = Random.insideUnitCircle * patrolRadius;
            _moveGoal = new Vector3(_homePosition.x + rnd.x, _homePosition.y, _homePosition.z + rnd.y);
        }

        private bool HasLineOfSight(Vector3 targetPos)
        {
            Vector3 eye = transform.position + Vector3.up * 0.55f;
            Vector3 targetCenter = targetPos + Vector3.up * 0.9f;
            Vector3 diff = targetCenter - eye;
            float dist = diff.magnitude;
            if (dist < 0.1f)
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

        private void PlayVocal(bool hurt)
        {
            if (!hurt && Time.time < _nextVocalTime)
            {
                return;
            }

            _nextVocalTime = Time.time + Random.Range(1.4f, 2.6f);
            _lastNoiseTime = Time.time;
            AudioClip clip = hurt ? SoundManager.Instance.MutantHurtClip : SoundManager.Instance.MutantBarkClip;
            SoundManager.Instance.Play3D(clip, transform.position, hurt ? 0.75f : 0.65f, Random.Range(0.92f, 1.12f), 26.0f);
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

        /// <summary>
        /// Alerts nearby mutants when a weapon is fired (zero heap allocation).
        /// </summary>
        public static void NotifyGunshot(Vector3 origin, float hearingRadius)
        {
            for (int i = 0; i < _activeMutants.Count; i++)
            {
                MutantAI m = _activeMutants[i];
                if (m != null)
                {
                    m.OnHearSound(origin, hearingRadius);
                }
            }
        }

        /// <summary>
        /// Populates caller-provided radar buffers with living blind dogs that are close or making noise (zero GC).
        /// </summary>
        public static int FillRadarBlips(
            Vector3 playerPos,
            float maxRange,
            Vector3[] outPositions,
            bool[] outAlerted,
            int maxCount)
        {
            int written = 0;
            float maxRangeSqr = maxRange * maxRange;
            float now = Time.time;

            for (int i = 0; i < _activeMutants.Count && written < maxCount; i++)
            {
                MutantAI m = _activeMutants[i];
                if (m == null || m._state == AIState.Dead)
                {
                    continue;
                }

                Vector3 diff = m.transform.position - playerPos;
                diff.y = 0.0f;
                float sqrDist = diff.sqrMagnitude;
                if (sqrDist > maxRangeSqr)
                {
                    continue;
                }

                bool alerted = (m._state == AIState.Chase || m._state == AIState.Attack || m._state == AIState.Investigate);
                bool recentlyNoisy = (now - m._lastNoiseTime) <= m.radarNoiseMemory;
                bool closeEnough = sqrDist <= (m.radarPassiveRange * m.radarPassiveRange);

                if (alerted || recentlyNoisy || closeEnough)
                {
                    outPositions[written] = m.transform.position;
                    outAlerted[written] = alerted;
                    written++;
                }
            }

            return written;
        }
    }
}
