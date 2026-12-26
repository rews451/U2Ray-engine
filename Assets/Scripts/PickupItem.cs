// Unity 5.3 / 5.4 (C# 4.0) — Xbox 360 target (zero per-frame GC allocations)
// World pickup items: Medkit, Bandage, Antirad, 5.45x39 Ammo Crate, and Blind Dog Tail loot.

using System.Collections.Generic;
using UnityEngine;

namespace StalkerRemake
{
    public class PickupItem : MonoBehaviour
    {
        public enum PickupKind
        {
            Medkit,
            Bandage,
            Antirad,
            Ammo545,
            BlindDogTail
        }

        private static readonly List<PickupItem> _activePickups = new List<PickupItem>(32);

        [Header("Pickup Data")]
        public PickupKind kind = PickupKind.Medkit;
        public string displayName = "Medkit";
        public int quantity = 1;
        public float pickupRadius = 2.5f;
        public float autoPickupRadius = 0.95f;
        public bool gentleSpin = false;

        private bool _collected;

        public bool IsCollected { get { return _collected; } }

        private void OnEnable()
        {
            _collected = false;
            if (!_activePickups.Contains(this))
            {
                _activePickups.Add(this);
            }
        }

        private void OnDisable()
        {
            _activePickups.Remove(this);
        }

        public void Collect(InventorySystem inventory)
        {
            if (_collected || inventory == null)
            {
                return;
            }

            _collected = true;
            inventory.AddItem(kind, quantity);
            gameObject.SetActive(false);
        }

        /// <summary>
        /// Zero-allocation proximity query for all active pickups in the scene.
        /// </summary>
        public static PickupItem FindNearestPickup(Vector3 playerPos, float dt, out bool shouldAutoPickup)
        {
            shouldAutoPickup = false;
            PickupItem nearest = null;
            float nearestDist = float.MaxValue;

            for (int i = _activePickups.Count - 1; i >= 0; i--)
            {
                PickupItem item = _activePickups[i];
                if (item == null || item._collected)
                {
                    continue;
                }

                if (item.gentleSpin)
                {
                    item.transform.Rotate(0.0f, 45.0f * dt, 0.0f, Space.World);
                }

                float dist = Vector3.Distance(item.transform.position, playerPos);
                if (dist <= item.pickupRadius && dist < nearestDist)
                {
                    nearestDist = dist;
                    nearest = item;
                    shouldAutoPickup = (dist <= item.autoPickupRadius);
                }
            }

            return nearest;
        }
    }
}
