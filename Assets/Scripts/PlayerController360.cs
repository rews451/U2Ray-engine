// Unity 5.3 / 5.4 (C# 4.0 / .NET 2.0 Subset) — Xbox 360 target (PowerPC, 512 MB RAM, 720p)
// First-person player controller with Xbox 360 gamepad input, stamina sprint,
// smoothed right-stick look with radial deadzone, LB/RB leaning with wall-clip check,
// and X-button flashlight toggle.

using UnityEngine;

namespace StalkerRemake
{
    [RequireComponent(typeof(CharacterController))]
    public class PlayerController360 : MonoBehaviour
    {
        [Header("References")]
        public Transform cameraPivot;
        public Transform cameraTransform;
        public BallisticsWeapon equippedWeapon;
        public Light flashlight;
        public AudioSource flashlightAudio;
        public AudioClip flashlightClickClip;

        [Header("Input Mapping (Xbox 360)")]
        public string moveXAxis = "Horizontal";
        public string moveYAxis = "Vertical";
        public string lookXAxis = "RightStickX";
        public string lookYAxis = "RightStickY";
        public KeyCode sprintButton = KeyCode.JoystickButton8;     // Left Stick Click (L3)
        public KeyCode jumpButton = KeyCode.JoystickButton0;       // A
        public KeyCode crouchButton = KeyCode.JoystickButton1;     // B
        public KeyCode flashlightButton = KeyCode.JoystickButton2; // X
        public KeyCode leanLeftButton = KeyCode.JoystickButton4;   // LB
        public KeyCode leanRightButton = KeyCode.JoystickButton5;  // RB

        [Header("Movement & Stamina")]
        public float walkSpeed = 3.8f;
        public float sprintSpeed = 6.4f;
        public float crouchSpeed = 2.0f;
        public float jumpHeight = 1.15f;
        public float gravity = -18.0f;
        public float maxStamina = 100.0f;
        public float staminaDrainPerSec = 22.0f;
        public float staminaRegenPerSec = 16.0f;
        public float staminaRegenDelay = 1.1f;
        public float minStaminaToSprint = 15.0f;

        [Header("Look & Deadzone")]
        [Range(0.5f, 5.0f)]
        public float mouseSensitivity = 2.0f;
        [Range(0.5f, 5.0f)]
        public float gamepadSensitivity = 1.5f;
        public float baseGamepadYawSpeed = 105.0f;
        public float baseGamepadPitchSpeed = 85.0f;
        public float adsLookMultiplier = 0.55f;
        public float adsWalkMultiplier = 0.58f;
        [Range(0.05f, 0.45f)]
        public float rightStickDeadzone = 0.16f;
        [Range(1.0f, 3.0f)]
        public float lookResponseCurve = 1.8f;
        public float lookSmoothing = 14.0f;
        public float minPitch = -82.0f;
        public float maxPitch = 82.0f;
        public bool invertLookY = false;
        public bool invertMouseY = false;

        [Header("Leaning (LB / RB)")]
        public float leanAngle = 14.0f;
        public float leanOffsetX = 0.32f;
        public float leanSpeed = 9.0f;
        public float leanWallCheckRadius = 0.18f;
        public LayerMask leanObstacleMask = ~0;

        [Header("Crouch & Headbob")]
        public float standingHeight = 1.8f;
        public float crouchHeight = 1.15f;
        public float headbobWalkFreq = 8.5f;
        public float headbobSprintFreq = 13.0f;
        public float headbobAmplitude = 0.045f;

        [Header("External Forces (Anomalies)")]
        public float externalVelocityDrag = 3.5f;

        private CharacterController _controller;
        private Vector3 _basePivotLocalPos;
        private Vector3 _externalVelocity;
        private float _verticalVelocity;

        private float _stamina;
        private float _staminaRegenTimer;
        private bool _isExhausted;
        private bool _isSprinting;
        private bool _isCrouching;

        private float _yaw;
        private float _pitch;
        private Vector2 _smoothedLookInput;
        private Vector2 _frameLookDelta;
        private Vector2 _currentMoveInput;
        private float _recoilPitchOffset;
        private float _recoilYawOffset;
        private float _recoilRecoverySpeed = 10.0f;

        private float _currentLean;
        private float _headbobTimer;
        private bool _flashlightOn;

        public float StaminaNormalized
        {
            get { return maxStamina > 0.0f ? _stamina / maxStamina : 0.0f; }
        }

        public bool IsSprinting
        {
            get { return _isSprinting; }
        }

        public bool IsFlashlightOn
        {
            get { return _flashlightOn; }
        }

        public bool IsGrounded
        {
            get { return _controller != null && _controller.isGrounded; }
        }

        public Vector2 FrameLookDelta
        {
            get { return _frameLookDelta; }
        }

        public Vector2 CurrentMoveInput
        {
            get { return _currentMoveInput; }
        }

        public float Yaw { get { return _yaw; } }
        public float Pitch { get { return _pitch; } }

        private void Awake()
        {
            _controller = GetComponent<CharacterController>();
            _stamina = maxStamina;
            _yaw = transform.eulerAngles.y;

            if (cameraPivot == null && cameraTransform != null)
            {
                cameraPivot = cameraTransform.parent != null ? cameraTransform.parent : cameraTransform;
            }

            if (cameraPivot != null)
            {
                _basePivotLocalPos = cameraPivot.localPosition;
            }

            if (flashlight != null)
            {
                _flashlightOn = flashlight.enabled;
            }
        }

        public void SetMouseSensitivity(float value)
        {
            mouseSensitivity = Mathf.Clamp(value, 0.5f, 5.0f);
        }

        public void SetGamepadSensitivity(float value)
        {
            gamepadSensitivity = Mathf.Clamp(value, 0.5f, 5.0f);
        }

        private void Start()
        {
            if (equippedWeapon == null)
            {
                equippedWeapon = GetComponentInChildren<BallisticsWeapon>();
            }

            if (flashlightAudio == null)
            {
                flashlightAudio = gameObject.AddComponent<AudioSource>();
                flashlightAudio.playOnAwake = false;
                flashlightAudio.spatialBlend = 0.0f;
                flashlightAudio.volume = 0.55f;
            }

            if (flashlightClickClip == null)
            {
                flashlightClickClip = SoundManager.Instance.FlashlightClickClip;
            }
        }

        private void Update()
        {
            float dt = Time.deltaTime;
            if (dt <= 0.0f || TraderBunker.IsMenuOpen || SettingsMenu.IsMenuOpen)
            {
                _frameLookDelta = Vector2.zero;
                return;
            }

            HandleFlashlightInput();
            HandleCrouchInput();
            HandleLook(dt);
            HandleLean(dt);
            HandleMovementAndStamina(dt);
            HandleHeadbob(dt);
        }

        private void HandleFlashlightInput()
        {
            bool pressed = Input.GetKeyDown(flashlightButton) || Input.GetKeyDown(KeyCode.F);
            if (!pressed || flashlight == null)
            {
                return;
            }

            _flashlightOn = !_flashlightOn;
            flashlight.enabled = _flashlightOn;

            if (flashlightAudio != null && flashlightClickClip != null)
            {
                flashlightAudio.PlayOneShot(flashlightClickClip);
            }
        }

        private void HandleCrouchInput()
        {
            if (Input.GetKeyDown(crouchButton) || Input.GetKeyDown(KeyCode.LeftControl))
            {
                _isCrouching = !_isCrouching;
                float targetHeight = _isCrouching ? crouchHeight : standingHeight;
                _controller.height = targetHeight;

                Vector3 center = _controller.center;
                center.y = targetHeight * 0.5f;
                _controller.center = center;
            }
        }

        private void HandleLook(float dt)
        {
            Vector2 rawStick = new Vector2(
                SafeGetAxis(lookXAxis),
                SafeGetAxis(lookYAxis)
            );

            // Radial deadzone + exponential curve for precise 720p Xbox 360 Right Stick aiming
            float mag = rawStick.magnitude;
            Vector2 processedStick = Vector2.zero;
            if (mag > rightStickDeadzone)
            {
                float scaled = Mathf.Clamp01((mag - rightStickDeadzone) / (1.0f - rightStickDeadzone));
                float curved = Mathf.Pow(scaled, lookResponseCurve);
                processedStick = (rawStick / mag) * curved;
            }

            float smoothFactor = 1.0f - Mathf.Exp(-lookSmoothing * dt);
            _smoothedLookInput = Vector2.Lerp(_smoothedLookInput, processedStick, smoothFactor);

            float adsBlend = (equippedWeapon != null) ? equippedWeapon.AdsBlend : 0.0f;
            float adsLookFactor = Mathf.Lerp(1.0f, adsLookMultiplier, adsBlend);

            // Right Stick Y: keep Xbox 360 stick orientation intact
            float stickYSign = invertLookY ? 1.0f : -1.0f;
            float deltaYaw = _smoothedLookInput.x * (baseGamepadYawSpeed * gamepadSensitivity) * adsLookFactor * dt;
            float deltaPitch = _smoothedLookInput.y * stickYSign * (baseGamepadPitchSpeed * gamepadSensitivity) * adsLookFactor * dt;

            // Mouse look (PC / Editor): moving mouse UP (Mouse Y > 0) decreases Unity X-pitch -> looks UP
            #if UNITY_EDITOR || UNITY_STANDALONE
            float mouseX = Input.GetAxis("Mouse X");
            float mouseY = Input.GetAxis("Mouse Y");
            if (Mathf.Abs(mouseX) > 0.0001f || Mathf.Abs(mouseY) > 0.0001f)
            {
                float mouseYSign = invertMouseY ? 1.0f : -1.0f;
                deltaYaw += mouseX * mouseSensitivity * adsLookFactor;
                deltaPitch += mouseY * mouseYSign * mouseSensitivity * adsLookFactor;
            }
            #endif

            _frameLookDelta = new Vector2(deltaYaw, deltaPitch);
            _yaw += deltaYaw;
            _pitch = Mathf.Clamp(_pitch + deltaPitch, minPitch, maxPitch);

            // Smoothly recover procedural weapon recoil applied to the camera
            float recoilLerp = 1.0f - Mathf.Exp(-_recoilRecoverySpeed * dt);
            _recoilPitchOffset = Mathf.Lerp(_recoilPitchOffset, 0.0f, recoilLerp);
            _recoilYawOffset = Mathf.Lerp(_recoilYawOffset, 0.0f, recoilLerp);

            transform.rotation = Quaternion.Euler(0.0f, _yaw + _recoilYawOffset, 0.0f);
            if (cameraTransform != null)
            {
                float finalPitch = Mathf.Clamp(_pitch - _recoilPitchOffset, minPitch, maxPitch);
                cameraTransform.localRotation = Quaternion.Euler(finalPitch, 0.0f, 0.0f);
            }
        }

        private void HandleLean(float dt)
        {
            if (cameraPivot == null)
            {
                return;
            }

            bool leanLeft = Input.GetKey(leanLeftButton) || Input.GetKey(KeyCode.Q);
            bool leanRight = Input.GetKey(leanRightButton) || Input.GetKey(KeyCode.E);

            float targetLean = 0.0f;
            if (leanLeft && !leanRight)
            {
                targetLean = -1.0f;
            }
            else if (leanRight && !leanLeft)
            {
                targetLean = 1.0f;
            }

            // Prevent leaning camera through walls
            if (Mathf.Abs(targetLean) > 0.01f)
            {
                Vector3 origin = transform.TransformPoint(_basePivotLocalPos);
                Vector3 dir = transform.right * Mathf.Sign(targetLean);
                RaycastHit hit;
                if (Physics.SphereCast(origin, leanWallCheckRadius, dir, out hit, leanOffsetX, leanObstacleMask, QueryTriggerInteraction.Ignore))
                {
                    float allowedFraction = Mathf.Clamp01((hit.distance - 0.05f) / leanOffsetX);
                    targetLean *= allowedFraction;
                }
            }

            _currentLean = Mathf.Lerp(_currentLean, targetLean, 1.0f - Mathf.Exp(-leanSpeed * dt));

            Vector3 pivotPos = cameraPivot.localPosition;
            pivotPos.x = _basePivotLocalPos.x + (_currentLean * leanOffsetX);
            cameraPivot.localPosition = pivotPos;

            cameraPivot.localRotation = Quaternion.Euler(0.0f, 0.0f, -_currentLean * leanAngle);
        }

        private void HandleMovementAndStamina(float dt)
        {
            Vector2 moveInput = new Vector2(
                SafeGetAxis(moveXAxis),
                SafeGetAxis(moveYAxis)
            );

            if (moveInput.magnitude < 0.12f)
            {
                moveInput = Vector2.zero;
            }
            else if (moveInput.magnitude > 1.0f)
            {
                moveInput.Normalize();
            }
            _currentMoveInput = moveInput;

            float adsBlend = (equippedWeapon != null) ? equippedWeapon.AdsBlend : 0.0f;
            bool isAiming = adsBlend > 0.25f;

            bool wantsSprint = (Input.GetKey(sprintButton) || Input.GetKey(KeyCode.LeftShift))
                && moveInput.y > 0.25f
                && !_isCrouching
                && !isAiming
                && _controller.isGrounded;

            if (_isExhausted && _stamina >= minStaminaToSprint)
            {
                _isExhausted = false;
            }

            if (wantsSprint && !_isExhausted && _stamina > 0.0f)
            {
                _isSprinting = true;
                _stamina = Mathf.Max(0.0f, _stamina - staminaDrainPerSec * dt);
                _staminaRegenTimer = staminaRegenDelay;

                if (_stamina <= 0.01f)
                {
                    _isExhausted = true;
                    _isSprinting = false;
                }
            }
            else
            {
                _isSprinting = false;
                if (_staminaRegenTimer > 0.0f)
                {
                    _staminaRegenTimer -= dt;
                }
                else if (_stamina < maxStamina)
                {
                    _stamina = Mathf.Min(maxStamina, _stamina + staminaRegenPerSec * dt);
                }
            }

            float targetSpeed = _isSprinting ? sprintSpeed : (_isCrouching ? crouchSpeed : walkSpeed);
            targetSpeed *= Mathf.Lerp(1.0f, adsWalkMultiplier, adsBlend);
            Vector3 moveDir = (transform.right * moveInput.x) + (transform.forward * moveInput.y);
            Vector3 horizontalVel = moveDir * targetSpeed;

            if (_controller.isGrounded)
            {
                if (_verticalVelocity < 0.0f)
                {
                    _verticalVelocity = -2.0f;
                }

                if (Input.GetKeyDown(jumpButton) || Input.GetKeyDown(KeyCode.Space))
                {
                    if (_isCrouching)
                    {
                        _isCrouching = false;
                        _controller.height = standingHeight;
                    }
                    else if (_stamina >= 10.0f)
                    {
                        _verticalVelocity = Mathf.Sqrt(jumpHeight * -2.0f * gravity);
                        _stamina = Mathf.Max(0.0f, _stamina - 10.0f);
                        _staminaRegenTimer = staminaRegenDelay;
                    }
                }
            }

            _verticalVelocity += gravity * dt;

            // Decay external forces (e.g. Springboard anomaly pull/launch)
            _externalVelocity = Vector3.Lerp(_externalVelocity, Vector3.zero, 1.0f - Mathf.Exp(-externalVelocityDrag * dt));

            Vector3 totalVelocity = horizontalVel + _externalVelocity;
            totalVelocity.y += _verticalVelocity;

            _controller.Move(totalVelocity * dt);
        }

        private void HandleHeadbob(float dt)
        {
            if (cameraPivot == null)
            {
                return;
            }

            float targetY = _basePivotLocalPos.y - (_isCrouching ? 0.5f : 0.0f);
            Vector3 horizVel = _controller.velocity;
            horizVel.y = 0.0f;
            float speed = horizVel.magnitude;

            if (_controller.isGrounded && speed > 0.35f)
            {
                float freq = _isSprinting ? headbobSprintFreq : headbobWalkFreq;
                _headbobTimer += dt * freq;
                targetY += Mathf.Sin(_headbobTimer) * headbobAmplitude * (_isSprinting ? 1.4f : 1.0f);
            }
            else
            {
                _headbobTimer = 0.0f;
            }

            Vector3 pos = cameraPivot.localPosition;
            pos.y = Mathf.Lerp(pos.y, targetY, 1.0f - Mathf.Exp(-10.0f * dt));
            cameraPivot.localPosition = pos;
        }

        /// <summary>
        /// Called by BallisticsWeapon to add camera recoil kick.
        /// </summary>
        public void AddCameraRecoil(float pitchKick, float yawKick, float recoverySpeed)
        {
            _recoilPitchOffset += pitchKick;
            _recoilYawOffset += yawKick;
            _recoilRecoverySpeed = Mathf.Max(1.0f, recoverySpeed);
        }

        /// <summary>
        /// Called by AnomalyZone to pull or launch the player.
        /// </summary>
        public void ApplyExternalImpulse(Vector3 impulse, bool overrideVertical)
        {
            if (overrideVertical)
            {
                _verticalVelocity = impulse.y;
                impulse.y = 0.0f;
            }
            else
            {
                _verticalVelocity += impulse.y;
                impulse.y = 0.0f;
            }

            _externalVelocity += impulse;
        }

        /// <summary>
        /// Continuous pull acceleration (used during Springboard charge-up).
        /// </summary>
        public void ApplyExternalAcceleration(Vector3 acceleration, float dt)
        {
            _externalVelocity += acceleration * dt;
        }

        /// <summary>
        /// Restores player stamina (e.g. upon picking up an artifact).
        /// </summary>
        public void RestoreStamina(float amount)
        {
            if (amount <= 0.0f)
            {
                return;
            }

            _stamina = Mathf.Min(maxStamina, _stamina + amount);
            if (_stamina >= minStaminaToSprint)
            {
                _isExhausted = false;
            }
        }

        /// <summary>
        /// Restores player world position and camera yaw/pitch (called by SaveSystem).
        /// </summary>
        public void SetPose(Vector3 worldPos, float yawDegrees, float pitchDegrees)
        {
            if (_controller != null)
            {
                _controller.enabled = false;
                transform.position = worldPos;
                _controller.enabled = true;
            }
            else
            {
                transform.position = worldPos;
            }

            _yaw = yawDegrees;
            _pitch = Mathf.Clamp(pitchDegrees, minPitch, maxPitch);
            _verticalVelocity = 0.0f;
            _externalVelocity = Vector3.zero;
            _recoilPitchOffset = 0.0f;
            _recoilYawOffset = 0.0f;

            transform.rotation = Quaternion.Euler(0.0f, _yaw, 0.0f);
            if (cameraTransform != null)
            {
                cameraTransform.localRotation = Quaternion.Euler(_pitch, 0.0f, 0.0f);
            }
        }

        private static float SafeGetAxis(string axisName)
        {
            if (string.IsNullOrEmpty(axisName))
            {
                return 0.0f;
            }

            try
            {
                return Input.GetAxis(axisName);
            }
            catch
            {
                return 0.0f;
            }
        }
    }
}
