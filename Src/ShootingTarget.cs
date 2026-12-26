// Unity 5.3 / 5.4 (C# 4.0) — Simple ballistic test target that reacts to TakeDamage.

using UnityEngine;

namespace StalkerRemake
{
    public class ShootingTarget : MonoBehaviour
    {
        public float maxHealth = 100.0f;
        private float _health;
        private Renderer _renderer;
        private Color _baseColor = Color.gray;
        private float _hitFlashTimer;

        private void Awake()
        {
            _health = maxHealth;
            _renderer = GetComponent<Renderer>();
            if (_renderer != null && _renderer.material != null)
            {
                _baseColor = _renderer.material.color;
            }
        }

        private void Update()
        {
            if (_hitFlashTimer > 0.0f)
            {
                _hitFlashTimer -= Time.deltaTime;
                if (_hitFlashTimer <= 0.0f && _renderer != null)
                {
                    _renderer.material.color = _baseColor;
                }
            }
        }

        public void TakeDamage(float damage)
        {
            _health -= damage;
            _hitFlashTimer = 0.14f;

            if (_renderer != null)
            {
                _renderer.material.color = new Color(1.0f, 0.25f, 0.15f, 1.0f);
            }

            if (_health <= 0.0f)
            {
                _health = maxHealth;
            }
        }
    }
}
