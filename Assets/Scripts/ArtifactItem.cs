// Unity 5.3 / 5.4 (C# 4.0) — Xbox 360 target (zero per-frame GC allocation)
// S.T.A.L.K.E.R. Artifact ("Медуза" / "Выверт") spawned near anomalies:
// - Hidden from afar, reveals itself when the player approaches with the detector
// - Gentle floating bob + eerie glow; can be picked up to heal HP / restore stamina

using System.Collections.Generic;
using UnityEngine;

namespace StalkerRemake
{
    public class ArtifactItem : MonoBehaviour
    {
        public enum ArtifactKind
        {
            Medusa,
            Wrenched
        }

        private static readonly List<ArtifactItem> _activeArtifacts = new List<ArtifactItem>();

        [Header("Artifact Definition")]
        public ArtifactKind artifactKind = ArtifactKind.Medusa;
        public string displayName = "Medusa";
        public float healAmount = 40.0f;
        public float staminaRestore = 100.0f;
        public float radiationClear = 55.0f;

        [Header("Detection & Pickup")]
        public float revealDistance = 6.5f;
        public float pickupDistance = 2.6f;
        public float autoPickupDistance = 1.15f;

        [Header("Visuals")]
        public Renderer visualRenderer;
        public Light glowLight;
        public float peakLightIntensity = 2.4f;
        public float bobAmplitude = 0.12f;
        public float bobSpeed = 2.6f;
        public float spinSpeed = 55.0f;

        private Vector3 _basePosition;
        private Vector3 _fullScale;
        private float _revealProgress;
        private bool _isRevealed;
        private bool _collected;

        public bool IsRevealed { get { return _isRevealed; } }
        public bool IsCollected { get { return _collected; } }

        private void Awake()
        {
            _basePosition = transform.position;
            _fullScale = transform.localScale;

            if (visualRenderer == null)
            {
                visualRenderer = GetComponentInChildren<Renderer>();
            }
            if (glowLight == null)
            {
                glowLight = GetComponentInChildren<Light>();
            }

            SetVisibility(0.0f);
        }

        private void OnEnable()
        {
            if (!_activeArtifacts.Contains(this))
            {
                _activeArtifacts.Add(this);
            }
        }

        private void OnDisable()
        {
            _activeArtifacts.Remove(this);
        }

        /// <summary>
        /// Updates reveal state, glow, and bobbing for a player position.
        /// Called cleanly from Update without FindObjectOfType.
        /// </summary>
        public void UpdateProximity(Vector3 playerPosition, float dt)
        {
            if (_collected)
            {
                return;
            }

            float dist = Vector3.Distance(_basePosition, playerPosition);
            if (dist <= revealDistance)
            {
                _isRevealed = true;
            }

            float targetReveal = _isRevealed ? 1.0f : 0.0f;
            if (Mathf.Abs(_revealProgress - targetReveal) > 0.001f)
            {
                _revealProgress = Mathf.MoveTowards(_revealProgress, targetReveal, dt * 1.8f);
                SetVisibility(_revealProgress);
            }

            if (_isRevealed)
            {
                float yOffset = Mathf.Sin(Time.time * bobSpeed) * bobAmplitude;
                transform.position = new Vector3(_basePosition.x, _basePosition.y + yOffset, _basePosition.z);
                transform.Rotate(0.0f, spinSpeed * dt, 0.0f, Space.World);
            }
        }

        public void Collect(PlayerController360 player, PlayerStatus status, StalkerHUD hud)
        {
            if (_collected)
            {
                return;
            }

            _collected = true;

            if (player != null)
            {
                if (staminaRestore > 0.0f)
                {
                    player.RestoreStamina(staminaRestore);
                }

                InventorySystem inv = player.GetComponent<InventorySystem>();
                if (inv != null)
                {
                    inv.AddArtifact(artifactKind);
                }
            }

            if (status != null)
            {
                if (healAmount > 0.0f)
                {
                    status.Heal(healAmount);
                }
                if (radiationClear > 0.0f)
                {
                    status.ReduceRadiation(radiationClear);
                }
            }

            if (hud != null)
            {
                hud.RegisterArtifactCollected(displayName);
            }

            SoundManager.Instance.Play2D(SoundManager.Instance.ArtifactPickupClip, 0.75f, 1.0f);
            gameObject.SetActive(false);
        }

        private void SetVisibility(float t)
        {
            bool visible = t > 0.02f;
            if (visualRenderer != null)
            {
                visualRenderer.enabled = visible;
            }

            transform.localScale = _fullScale * Mathf.Max(0.01f, t);

            if (glowLight != null)
            {
                glowLight.enabled = visible;
                glowLight.intensity = peakLightIntensity * t;
            }
        }

        /// <summary>
        /// Updates all artifacts relative to the player and returns the nearest pickup candidate (if any).
        /// Zero GC allocations.
        /// </summary>
        public static ArtifactItem UpdateAllAndFindPickup(Vector3 playerPos, float dt, out bool shouldAutoPickup)
        {
            shouldAutoPickup = false;
            ArtifactItem nearest = null;
            float nearestDist = float.MaxValue;

            for (int i = _activeArtifacts.Count - 1; i >= 0; i--)
            {
                ArtifactItem item = _activeArtifacts[i];
                if (item == null || item._collected)
                {
                    continue;
                }

                item.UpdateProximity(playerPos, dt);

                if (item._isRevealed)
                {
                    float dist = Vector3.Distance(item.transform.position, playerPos);
                    if (dist <= item.pickupDistance && dist < nearestDist)
                    {
                        nearestDist = dist;
                        nearest = item;
                        shouldAutoPickup = (dist <= item.autoPickupDistance);
                    }
                }
            }

            return nearest;
        }

        /// <summary>
        /// Fills caller-provided buffer with positions of revealed, uncollected artifacts (zero GC).
        /// </summary>
        public static int FillRevealedPositions(Vector3[] outPositions, int maxCount)
        {
            int written = 0;
            for (int i = 0; i < _activeArtifacts.Count && written < maxCount; i++)
            {
                ArtifactItem item = _activeArtifacts[i];
                if (item != null && !item._collected && item._isRevealed)
                {
                    outPositions[written] = item.transform.position;
                    written++;
                }
            }
            return written;
        }
    }
}
