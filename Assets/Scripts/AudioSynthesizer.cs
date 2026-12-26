// Unity 5.3 / 5.4 (C# 4.0) — Xbox 360 target (512 MB RAM budget)
// Lightweight procedural PCM audio synthesizer (22050 Hz mono AudioClips).
// Generates all Zone SFX & ambient loops at startup with < 1 MB total RAM footprint.

using UnityEngine;

namespace StalkerRemake
{
    public static class AudioSynthesizer
    {
        private const int SampleRate = 22050;

        /// <summary>
        /// AK-74 rifle shot: crisp crack transient + low body punch + decaying Zone echo tail.
        /// </summary>
        public static AudioClip CreateGunshotClip()
        {
            float duration = 0.42f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];

            System.Random rng = new System.Random(101);
            float lp = 0.0f;
            float tailLp = 0.0f;

            for (int i = 0; i < count; i++)
            {
                float t = i / (float)SampleRate;
                float noise = (float)(rng.NextDouble() * 2.0 - 1.0);

                // Sharp initial crack (0..18ms)
                float crackEnv = Mathf.Exp(-t * 95.0f);
                float crack = noise * crackEnv * 0.95f;

                // Low-end mechanical thump (140Hz -> 55Hz pitch drop)
                float bodyEnv = Mathf.Exp(-t * 28.0f);
                float freq = Mathf.Lerp(150.0f, 52.0f, Mathf.Clamp01(t * 16.0f));
                float body = Mathf.Sin(2.0f * Mathf.PI * freq * t) * bodyEnv * 0.65f;

                // Outdoor reverberant tail (filtered noise)
                lp = lp * 0.78f + noise * 0.22f;
                tailLp = tailLp * 0.90f + lp * 0.10f;
                float tailEnv = Mathf.Exp(-t * 7.5f) * 0.45f;

                float sample = crack + body + tailLp * tailEnv;
                data[i] = Mathf.Clamp(sample, -0.95f, 0.95f);
            }

            return BuildClip("SFX_Gunshot_AK74", data);
        }

        /// <summary>
        /// Short metallic dry-fire / misfire jam click.
        /// </summary>
        public static AudioClip CreateDryFireClip()
        {
            float duration = 0.065f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];
            System.Random rng = new System.Random(202);

            for (int i = 0; i < count; i++)
            {
                float t = i / (float)SampleRate;
                float env = Mathf.Exp(-t * 140.0f);
                float ping = Mathf.Sin(2.0f * Mathf.PI * 2400.0f * t) * 0.45f
                           + Mathf.Sin(2.0f * Mathf.PI * 4100.0f * t) * 0.25f;
                float click = (float)(rng.NextDouble() * 2.0 - 1.0) * 0.4f;
                data[i] = Mathf.Clamp((ping + click) * env, -0.9f, 0.9f);
            }

            return BuildClip("SFX_DryFire", data);
        }

        /// <summary>
        /// Mechanical reload / unjam sound: magazine clack + bolt rack slide.
        /// </summary>
        public static AudioClip CreateReloadClip(bool unjamVariant)
        {
            float duration = unjamVariant ? 0.55f : 0.72f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];
            System.Random rng = new System.Random(unjamVariant ? 303 : 304);
            float bp = 0.0f;

            for (int i = 0; i < count; i++)
            {
                float t = i / (float)SampleRate;
                float noise = (float)(rng.NextDouble() * 2.0 - 1.0);
                bp = bp * 0.65f + noise * 0.35f;

                float s = 0.0f;
                // First metallic clack (mag out / bolt pull)
                if (t > 0.05f && t < 0.17f)
                {
                    float lt = t - 0.05f;
                    s += (bp * 0.6f + Mathf.Sin(2.0f * Mathf.PI * 1150.0f * lt) * 0.4f) * Mathf.Exp(-lt * 45.0f);
                }
                // Slide scrape
                if (t > 0.24f && t < 0.42f)
                {
                    float lt = t - 0.24f;
                    float env = Mathf.Sin((lt / 0.18f) * Mathf.PI);
                    s += bp * env * 0.35f;
                }
                // Final snap lock (bolt release / mag lock)
                float lockStart = unjamVariant ? 0.38f : 0.50f;
                if (t > lockStart)
                {
                    float lt = t - lockStart;
                    s += (bp * 0.55f + Mathf.Sin(2.0f * Mathf.PI * 1850.0f * lt) * 0.5f) * Mathf.Exp(-lt * 65.0f);
                }

                data[i] = Mathf.Clamp(s, -0.9f, 0.9f);
            }

            return BuildClip(unjamVariant ? "SFX_Unjam" : "SFX_Reload", data);
        }

        /// <summary>
        /// Flashlight button click.
        /// </summary>
        public static AudioClip CreateFlashlightClickClip()
        {
            float duration = 0.045f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];
            System.Random rng = new System.Random(404);

            for (int i = 0; i < count; i++)
            {
                float t = i / (float)SampleRate;
                float env = Mathf.Exp(-t * 170.0f);
                float tone = Mathf.Sin(2.0f * Mathf.PI * 3100.0f * t) * 0.35f;
                float noise = (float)(rng.NextDouble() * 2.0 - 1.0) * 0.45f;
                data[i] = Mathf.Clamp((tone + noise) * env, -0.85f, 0.85f);
            }

            return BuildClip("SFX_FlashlightClick", data);
        }

        /// <summary>
        /// Thrown bolt impact on metal (ringing clang) or earth/concrete (dull clink).
        /// </summary>
        public static AudioClip CreateBoltImpactClip(bool metal)
        {
            float duration = metal ? 0.26f : 0.12f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];
            System.Random rng = new System.Random(metal ? 505 : 506);

            for (int i = 0; i < count; i++)
            {
                float t = i / (float)SampleRate;
                float noise = (float)(rng.NextDouble() * 2.0 - 1.0);
                float s;

                if (metal)
                {
                    float ringEnv = Mathf.Exp(-t * 16.0f);
                    float ring = Mathf.Sin(2.0f * Mathf.PI * 2650.0f * t) * 0.42f
                               + Mathf.Sin(2.0f * Mathf.PI * 4120.0f * t) * 0.28f
                               + Mathf.Sin(2.0f * Mathf.PI * 6310.0f * t) * 0.15f;
                    s = ring * ringEnv + noise * Mathf.Exp(-t * 110.0f) * 0.45f;
                }
                else
                {
                    float thudEnv = Mathf.Exp(-t * 48.0f);
                    float thud = Mathf.Sin(2.0f * Mathf.PI * 320.0f * t) * 0.35f
                               + Mathf.Sin(2.0f * Mathf.PI * 1920.0f * t) * 0.20f * Mathf.Exp(-t * 70.0f);
                    s = thud * thudEnv + noise * Mathf.Exp(-t * 75.0f) * 0.40f;
                }

                data[i] = Mathf.Clamp(s, -0.9f, 0.9f);
            }

            return BuildClip(metal ? "SFX_Bolt_Metal" : "SFX_Bolt_Ground", data);
        }

        /// <summary>
        /// Springboard anomaly low gravitational hum (seamless loop).
        /// </summary>
        public static AudioClip CreateAnomalyHumLoop()
        {
            float duration = 2.0f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];
            System.Random rng = new System.Random(601);
            float lp = 0.0f;

            for (int i = 0; i < count; i++)
            {
                float phase = (i / (float)count) * 2.0f * Mathf.PI;
                float wobble = 0.65f + 0.35f * Mathf.Sin(phase * 2.0f);

                float sub = Mathf.Sin(phase * 110.0f) * 0.35f
                          + Mathf.Sin(phase * 165.0f) * 0.18f;
                float n = (float)(rng.NextDouble() * 2.0 - 1.0);
                lp = lp * 0.94f + n * 0.06f;

                data[i] = Mathf.Clamp((sub + lp * 0.45f) * wobble * 0.55f, -0.8f, 0.8f);
            }

            return BuildClip("SFX_Anomaly_Hum", data);
        }

        /// <summary>
        /// Springboard charge wind-up (rising pressure suction).
        /// </summary>
        public static AudioClip CreateAnomalyChargeClip()
        {
            float duration = 0.55f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];
            System.Random rng = new System.Random(602);
            float lp = 0.0f;
            float phase = 0.0f;

            for (int i = 0; i < count; i++)
            {
                float norm = i / (float)count;
                float freq = Mathf.Lerp(55.0f, 340.0f, norm * norm);
                phase += (2.0f * Mathf.PI * freq) / SampleRate;

                float n = (float)(rng.NextDouble() * 2.0 - 1.0);
                lp = lp * 0.86f + n * 0.14f;
                float env = norm * (1.0f - norm * 0.15f);

                data[i] = Mathf.Clamp((Mathf.Sin(phase) * 0.55f + lp * 0.7f) * env, -0.9f, 0.9f);
            }

            return BuildClip("SFX_Anomaly_Charge", data);
        }

        /// <summary>
        /// Springboard thunderous gravitational blast discharge.
        /// </summary>
        public static AudioClip CreateAnomalyDischargeClip()
        {
            float duration = 0.85f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];
            System.Random rng = new System.Random(603);
            float lp = 0.0f;
            float phase = 0.0f;

            for (int i = 0; i < count; i++)
            {
                float t = i / (float)SampleRate;
                float freq = Mathf.Lerp(210.0f, 34.0f, Mathf.Clamp01(t * 2.5f));
                phase += (2.0f * Mathf.PI * freq) / SampleRate;

                float boom = Mathf.Sin(phase) * Mathf.Exp(-t * 5.2f) * 0.85f;
                float n = (float)(rng.NextDouble() * 2.0 - 1.0);
                lp = lp * 0.80f + n * 0.20f;
                float blast = (n * Mathf.Exp(-t * 24.0f) * 0.65f) + (lp * Mathf.Exp(-t * 4.5f) * 0.65f);

                data[i] = Mathf.Clamp(boom + blast, -0.95f, 0.95f);
            }

            return BuildClip("SFX_Anomaly_Discharge", data);
        }

        /// <summary>
        /// Sharp Geiger counter radiation tick/crackle.
        /// </summary>
        public static AudioClip CreateGeigerTickClip()
        {
            float duration = 0.018f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];
            System.Random rng = new System.Random(707);

            for (int i = 0; i < count; i++)
            {
                float t = i / (float)SampleRate;
                float env = Mathf.Exp(-t * 420.0f);
                float impulse = (i < 6) ? 1.0f : 0.0f;
                float crackle = (float)(rng.NextDouble() * 2.0 - 1.0) * 0.65f
                              + Mathf.Sin(2.0f * Mathf.PI * 5200.0f * t) * 0.35f;
                data[i] = Mathf.Clamp((impulse * 0.6f + crackle) * env, -0.95f, 0.95f);
            }

            return BuildClip("SFX_GeigerTick", data);
        }

        /// <summary>
        /// Anomaly detector ("Отклик") high-pitched beep.
        /// </summary>
        public static AudioClip CreateDetectorBeepClip()
        {
            float duration = 0.055f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];

            for (int i = 0; i < count; i++)
            {
                float t = i / (float)SampleRate;
                float env = 1.0f - (i / (float)count);
                data[i] = Mathf.Sin(2.0f * Mathf.PI * 1650.0f * t) * env * 0.5f;
            }

            return BuildClip("SFX_DetectorBeep", data);
        }

        /// <summary>
        /// Overcast Cordon ambient wind loop (3.5s seamless filtered noise with gentle gusts).
        /// </summary>
        public static AudioClip CreateWindLoopClip()
        {
            float duration = 3.5f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];
            System.Random rng = new System.Random(808);

            float lp1 = 0.0f;
            float lp2 = 0.0f;

            for (int i = 0; i < count; i++)
            {
                float norm = i / (float)count;
                float gust = 0.55f + 0.35f * Mathf.Sin(norm * 2.0f * Mathf.PI)
                           + 0.15f * Mathf.Sin(norm * 4.0f * Mathf.PI + 1.2f);

                float n = (float)(rng.NextDouble() * 2.0 - 1.0);
                lp1 = lp1 * 0.95f + n * 0.05f;
                lp2 = lp2 * 0.92f + lp1 * 0.08f;

                // Crossfade edges for seamless looping
                float edge = 1.0f;
                if (norm < 0.04f) edge = norm / 0.04f;
                else if (norm > 0.96f) edge = (1.0f - norm) / 0.04f;

                data[i] = Mathf.Clamp(lp2 * 2.8f * gust * edge, -0.75f, 0.75f);
            }

            return BuildClip("AMB_CordonWind", data);
        }

        /// <summary>
        /// Stalker campfire crackle loop: warm low fire rumble + sharp wood pops.
        /// </summary>
        public static AudioClip CreateCampfireLoopClip()
        {
            float duration = 3.0f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];
            System.Random rng = new System.Random(909);

            float lp = 0.0f;
            float popEnv = 0.0f;

            for (int i = 0; i < count; i++)
            {
                float norm = i / (float)count;
                float n = (float)(rng.NextDouble() * 2.0 - 1.0);
                lp = lp * 0.91f + n * 0.09f;

                if (rng.NextDouble() < 0.0014)
                {
                    popEnv = (float)(0.45 + rng.NextDouble() * 0.55);
                }
                else
                {
                    popEnv *= 0.975f;
                }

                float pop = n * popEnv;
                float edge = 1.0f;
                if (norm < 0.03f) edge = norm / 0.03f;
                else if (norm > 0.97f) edge = (1.0f - norm) / 0.03f;

                data[i] = Mathf.Clamp((lp * 1.4f + pop * 0.75f) * edge * 0.75f, -0.9f, 0.9f);
            }

            return BuildClip("AMB_Campfire", data);
        }

        /// <summary>
        /// Artifact pickup resonant shimmer chime.
        /// </summary>
        public static AudioClip CreateArtifactPickupClip()
        {
            float duration = 0.45f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];

            for (int i = 0; i < count; i++)
            {
                float t = i / (float)SampleRate;
                float env = Mathf.Exp(-t * 6.5f);
                float tone = Mathf.Sin(2.0f * Mathf.PI * 660.0f * t) * 0.4f
                           + Mathf.Sin(2.0f * Mathf.PI * 990.0f * t) * 0.35f
                           + Mathf.Sin(2.0f * Mathf.PI * 1320.0f * t) * 0.25f;
                data[i] = Mathf.Clamp(tone * env, -0.85f, 0.85f);
            }

            return BuildClip("SFX_ArtifactPickup", data);
        }

        /// <summary>
        /// Blind dog aggressive bark / growl or hurt yelp.
        /// </summary>
        public static AudioClip CreateMutantVocalClip(bool hurt)
        {
            float duration = hurt ? 0.24f : 0.34f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];
            System.Random rng = new System.Random(hurt ? 1101 : 1102);
            float phase = 0.0f;
            float lp = 0.0f;

            for (int i = 0; i < count; i++)
            {
                float t = i / (float)SampleRate;
                float norm = i / (float)count;
                float freq = hurt
                    ? Mathf.Lerp(540.0f, 240.0f, norm)
                    : Mathf.Lerp(260.0f, 115.0f, norm) + Mathf.Sin(t * 95.0f) * 28.0f;

                phase += (2.0f * Mathf.PI * freq) / SampleRate;
                float rasp = Mathf.Sign(Mathf.Sin(phase)) * 0.35f + Mathf.Sin(phase) * 0.45f;
                float n = (float)(rng.NextDouble() * 2.0 - 1.0);
                lp = lp * 0.78f + n * 0.22f;

                float env = Mathf.Sin(norm * Mathf.PI) * Mathf.Exp(-t * 2.2f);
                data[i] = Mathf.Clamp((rasp + lp * 0.55f) * env, -0.9f, 0.9f);
            }

            return BuildClip(hurt ? "SFX_Mutant_Hurt" : "SFX_Mutant_Bark", data);
        }

        /// <summary>
        /// Quick consumable / pickup rustle sound (medkit, bandage, antirad, ammo).
        /// </summary>
        public static AudioClip CreateItemUseClip()
        {
            float duration = 0.24f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];
            System.Random rng = new System.Random(1201);
            float lp = 0.0f;

            for (int i = 0; i < count; i++)
            {
                float t = i / (float)SampleRate;
                float norm = i / (float)count;
                float n = (float)(rng.NextDouble() * 2.0 - 1.0);
                lp = lp * 0.72f + n * 0.28f;
                float rustle = lp * Mathf.Sin(norm * Mathf.PI) * 0.55f;
                float snap = Mathf.Sin(2.0f * Mathf.PI * 1450.0f * t) * Mathf.Exp(-t * 32.0f) * 0.28f;
                data[i] = Mathf.Clamp(rustle + snap, -0.85f, 0.85f);
            }

            return BuildClip("SFX_ItemUse", data);
        }

        /// <summary>
        /// Thermal burn / sizzle hiss when stepping into campfire flames.
        /// </summary>
        public static AudioClip CreateFireBurnClip()
        {
            float duration = 0.32f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];
            System.Random rng = new System.Random(1301);
            float hpPrev = 0.0f;
            float lp = 0.0f;

            for (int i = 0; i < count; i++)
            {
                float norm = i / (float)count;
                float n = (float)(rng.NextDouble() * 2.0 - 1.0);
                float high = n - hpPrev * 0.72f;
                hpPrev = n;
                lp = lp * 0.85f + n * 0.15f;

                float env = Mathf.Sin(norm * Mathf.PI);
                data[i] = Mathf.Clamp((high * 0.55f + lp * 0.45f) * env * 0.85f, -0.9f, 0.9f);
            }

            return BuildClip("SFX_FireBurn", data);
        }

        /// <summary>
        /// Distant enemy burst rifle shot (bandit gunfire with outdoor crack + tail).
        /// </summary>
        public static AudioClip CreateBanditShotClip()
        {
            float duration = 0.36f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];
            System.Random rng = new System.Random(1401);
            float lp = 0.0f;

            for (int i = 0; i < count; i++)
            {
                float t = i / (float)SampleRate;
                float n = (float)(rng.NextDouble() * 2.0 - 1.0);
                lp = lp * 0.76f + n * 0.24f;
                float snap = n * Mathf.Exp(-t * 85.0f) * 0.85f;
                float boom = Mathf.Sin(2.0f * Mathf.PI * Mathf.Lerp(175.0f, 68.0f, Mathf.Clamp01(t * 14.0f)) * t) * Mathf.Exp(-t * 26.0f) * 0.55f;
                float tail = lp * Mathf.Exp(-t * 8.5f) * 0.52f;
                data[i] = Mathf.Clamp(snap + boom + tail, -0.95f, 0.95f);
            }

            return BuildClip("SFX_Bandit_Shot", data);
        }

        /// <summary>
        /// Short tense alert cue when a hostile bandit spots the player or hears shots.
        /// </summary>
        public static AudioClip CreateBanditAlertClip()
        {
            float duration = 0.28f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];
            System.Random rng = new System.Random(1402);

            for (int i = 0; i < count; i++)
            {
                float t = i / (float)SampleRate;
                float freq = (t < 0.12f) ? 620.0f : 440.0f;
                float env = Mathf.Sin((t / duration) * Mathf.PI) * Mathf.Exp(-t * 3.0f);
                float tone = Mathf.Sin(2.0f * Mathf.PI * freq * t) * 0.48f
                           + Mathf.Sin(2.0f * Mathf.PI * (freq * 1.5f) * t) * 0.22f;
                float radioStatic = (float)(rng.NextDouble() * 2.0 - 1.0) * 0.16f;
                data[i] = Mathf.Clamp((tone + radioStatic) * env, -0.85f, 0.85f);
            }

            return BuildClip("SFX_Bandit_Alert", data);
        }

        /// <summary>
        /// PDA barter / transaction confirm chime for Sidorovich's bunker.
        /// </summary>
        public static AudioClip CreateTradeCashClip()
        {
            float duration = 0.24f;
            int count = (int)(SampleRate * duration);
            float[] data = new float[count];

            for (int i = 0; i < count; i++)
            {
                float t = i / (float)SampleRate;
                float freq = (t < 0.10f) ? 880.0f : 1320.0f;
                float lt = (t < 0.10f) ? t : (t - 0.10f);
                float env = Mathf.Exp(-lt * 22.0f);
                data[i] = Mathf.Sin(2.0f * Mathf.PI * freq * t) * env * 0.55f;
            }

            return BuildClip("SFX_TradeCash", data);
        }

        private static AudioClip BuildClip(string name, float[] samples)
        {
            AudioClip clip = AudioClip.Create(name, samples.Length, 1, SampleRate, false);
            clip.SetData(samples, 0);
            return clip;
        }
    }
}
