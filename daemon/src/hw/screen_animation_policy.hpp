#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace openstation {

enum class FaceMood {
    IdleCalm,
    IdleHappy,
    IdleSleepy,
    Listening,
    Thinking,
    Speaking
};

inline float smoothstep01(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float lerp_f(float a, float b, float t) {
    return a + (b - a) * std::clamp(t, 0.0f, 1.0f);
}

// Soft horizontal vignette on scrolling banners so glyphs enter & leave edges smoothly on the 25x16 matrix.
inline float screen_edge_fade_factor(int x, int width, float fade_cols = 1.5f) {
    if (width <= 2 || fade_cols <= 0.0f) return 1.0f;
    if (x < 0 || x >= width) return 0.0f;
    const float dist_edge = static_cast<float>(std::min(x, width - 1 - x));
    if (dist_edge >= fade_cols) return 1.0f;
    return 0.42f + 0.58f * smoothstep01(dist_edge / fade_cols);
}

inline double compute_marquee_scroll_x(double elapsed_sec,
                                       int text_w,
                                       int screen_w,
                                       double speed_px_per_sec,
                                       bool one_shot) {
    if (text_w <= screen_w) {
        return static_cast<double>(screen_w - text_w) * 0.5;
    }
    const double span = static_cast<double>(text_w + std::max(1, screen_w));
    const double raw = std::max(0.0, elapsed_sec) * std::max(1.0, speed_px_per_sec);
    const double px = one_shot ? std::min(span, raw) : std::fmod(raw, span);
    return static_cast<double>(screen_w) - px;
}

inline void smooth_spectrum_step(const std::array<float, 24>& raw,
                                 std::array<float, 24>& smoothed,
                                 float dt_sec) {
    const float dt = std::clamp(dt_sec, 0.001f, 0.25f);
    const float attack = 1.0f - std::exp(-dt * 28.0f);
    const float release = 1.0f - std::exp(-dt * 10.5f);
    for (size_t i = 0; i < 24; ++i) {
        const float target = std::clamp(raw[i], 0.0f, 1.0f);
        const float cur = std::clamp(smoothed[i], 0.0f, 1.0f);
        const float k = (target > cur) ? attack : release;
        smoothed[i] = std::clamp(cur + (target - cur) * k, 0.0f, 1.0f);
    }
}

inline float smooth_scalar_step(float current, float target, float dt_sec, float rate) {
    const float dt = std::clamp(dt_sec, 0.001f, 0.25f);
    const float k = 1.0f - std::exp(-dt * std::max(0.1f, rate));
    return current + (target - current) * k;
}

inline uint32_t anim_lcg(uint32_t& s) {
    s = s * 1664525u + 1013904223u;
    return s;
}

inline float anim_rand01(uint32_t& s) {
    return static_cast<float>((anim_lcg(s) >> 8) & 0xFFFFu) / 65535.0f;
}

struct FaceFrame {
    FaceMood mood = FaceMood::IdleCalm;
    float left_cx = 6.0f;
    float left_cy = 7.4f;
    float right_cx = 18.0f;
    float right_cy = 7.4f;
    float eye_rx = 3.25f;
    float eye_ry = 4.25f;
    float left_ry_scale = 1.0f;
    float right_ry_scale = 1.0f;
    float lid_open = 1.0f;         // 0.06 closed -> 1.15 alert open
    float upper_cut = 0.0f;        // 0..0.6 top eyelid drop (thinking/sleepy)
    float left_upper = 0.0f;       // extra asymmetric top cut per eye
    float right_upper = 0.0f;
    float brow_tilt = 0.0f;        // -0.4..+0.4 expressive upper lid slope
    float lower_smile = 0.0f;      // 0..0.85 happy bottom crescent curve
    float gaze_x = 0.0f;           // kept in [-1.5..+1.5]
    float gaze_y = 0.0f;
    float voice_level = 0.0f;      // 0..1 vocal envelope for Speaking/Listening
};

struct FaceRigState {
    uint32_t rng = 0xA11CE25u;
    int last_mode_id = -1;
    double transition_age = 0.0;

    float gaze_x = 0.0f;
    float gaze_y = 0.0f;
    float gaze_vx = 0.0f;
    float gaze_vy = 0.0f;
    float target_gaze_x = 0.0f;
    float target_gaze_y = 0.0f;
    double next_saccade_at = 0.8;
    float head_tilt = 0.0f;
    float target_head_tilt = 0.0f;
    float curiosity = 0.0f;
    float target_curiosity = 0.0f;

    bool blinking = false;
    double blink_age = 0.0;
    double blink_duration = 0.21;
    double next_blink_at = 2.4;
    bool double_blink_queued = false;

    double happy_until = -1.0;
    double next_happy_at = 8.0;
    double curious_until = -1.0;
    double next_curious_at = 4.5;
    float spk_env = 0.0f;
};

struct MatrixRgb {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
};

// Vector/Cozmo-style organic glowing visor eyes with spring-damped saccades, head tilt, and blinks.
inline FaceFrame step_face_rig(FaceRigState& rig,
                               int mode_id, // 0=Idle, 1=Listening, 2=Thinking, 3=Speaking
                               double now_sec,
                               float dt_sec,
                               float voice_energy,
                               float ambient_lux) {
    const float dt = std::clamp(dt_sec, 0.004f, 0.12f);
    if (rig.last_mode_id != mode_id) {
        rig.last_mode_id = mode_id;
        rig.transition_age = 0.0;
        rig.happy_until = -1.0;
        rig.curious_until = -1.0;
        if (mode_id == 1) {
            // Attentive snap toward user on wake
            rig.target_gaze_x = (anim_rand01(rig.rng) - 0.5f) * 0.45f;
            rig.target_gaze_y = -0.18f;
            rig.target_head_tilt = (rig.target_gaze_x >= 0.0f) ? 0.26f : -0.26f;
            rig.target_curiosity = (rig.target_gaze_x >= 0.0f) ? 0.35f : -0.35f;
            rig.next_saccade_at = now_sec + 1.1;
        } else if (mode_id == 2) {
            // Focused pensive upward glance with asymmetric narrow eye
            const float dir = (anim_rand01(rig.rng) > 0.4f) ? 1.0f : -1.0f;
            rig.target_gaze_x = dir * 1.15f;
            rig.target_gaze_y = -0.82f;
            rig.target_head_tilt = -dir * 0.32f;
            rig.target_curiosity = dir * 0.85f;
            rig.next_saccade_at = now_sec + 1.2;
        } else if (mode_id == 3) {
            rig.target_gaze_x = 0.0f;
            rig.target_gaze_y = -0.08f;
            rig.target_head_tilt = 0.0f;
            rig.target_curiosity = 0.18f;
            rig.next_saccade_at = now_sec + 1.4;
        } else {
            rig.target_curiosity = 0.0f;
            rig.next_happy_at = now_sec + 6.5 + anim_rand01(rig.rng) * 4.5;
            rig.next_curious_at = now_sec + 3.0 + anim_rand01(rig.rng) * 3.5;
        }
    } else {
        rig.transition_age += dt;
    }

    rig.spk_env = smooth_scalar_step(
        rig.spk_env, std::clamp(voice_energy, 0.0f, 1.0f), dt, (voice_energy > rig.spk_env) ? 26.0f : 9.0f);

    if (now_sec >= rig.next_saccade_at) {
        if (mode_id == 2) {
            const float dir = (anim_rand01(rig.rng) > 0.5f) ? 1.0f : -1.0f;
            rig.target_gaze_x = dir * (0.75f + anim_rand01(rig.rng) * 0.55f);
            rig.target_gaze_y = -0.65f - anim_rand01(rig.rng) * 0.30f;
            rig.target_head_tilt = -dir * 0.30f;
            rig.target_curiosity = dir * 0.85f;
            rig.next_saccade_at = now_sec + 1.0 + anim_rand01(rig.rng) * 1.0;
        } else if (mode_id == 1) {
            const bool center = anim_rand01(rig.rng) < 0.60f;
            rig.target_gaze_x = center ? 0.0f : (anim_rand01(rig.rng) - 0.5f) * 1.05f;
            rig.target_gaze_y = center ? -0.10f : (anim_rand01(rig.rng) - 0.5f) * 0.45f;
            rig.target_head_tilt = rig.target_gaze_x * 0.24f;
            rig.target_curiosity = rig.target_gaze_x * 0.45f;
            rig.next_saccade_at = now_sec + 1.1 + anim_rand01(rig.rng) * 1.2;
        } else if (mode_id == 3) {
            rig.target_gaze_x = (anim_rand01(rig.rng) - 0.5f) * 0.70f;
            rig.target_gaze_y = -0.10f + (anim_rand01(rig.rng) - 0.5f) * 0.25f;
            rig.target_head_tilt = rig.target_gaze_x * 0.20f;
            rig.target_curiosity = rig.target_gaze_x * 0.35f;
            rig.next_saccade_at = now_sec + 1.1 + anim_rand01(rig.rng) * 1.3;
        } else {
            const bool was_centered = (std::fabs(rig.target_gaze_x) < 0.15f);
            const bool look_center = !was_centered && (anim_rand01(rig.rng) < 0.45f);
            rig.target_gaze_x = look_center ? 0.0f : (anim_rand01(rig.rng) - 0.5f) * 1.65f;
            if (!look_center && std::fabs(rig.target_gaze_x) < 0.35f) {
                rig.target_gaze_x = (rig.target_gaze_x >= 0.0f) ? 0.65f : -0.65f;
            }
            rig.target_gaze_y = look_center ? 0.0f : (anim_rand01(rig.rng) - 0.48f) * 0.85f;
            rig.target_head_tilt = rig.target_gaze_x * 0.22f;
            rig.target_curiosity = (look_center ? 0.0f : rig.target_gaze_x * 0.52f);
            rig.next_saccade_at = now_sec + 1.6 + anim_rand01(rig.rng) * 2.0;
        }
    }

    // Damped spring gaze settling (fast snappy glance, smooth settle, zero jitter)
    const float k_spring = 52.0f;
    const float k_damp = 12.2f;
    rig.gaze_vx += ((rig.target_gaze_x - rig.gaze_x) * k_spring - rig.gaze_vx * k_damp) * dt;
    rig.gaze_vy += ((rig.target_gaze_y - rig.gaze_y) * k_spring - rig.gaze_vy * k_damp) * dt;
    rig.gaze_x = std::clamp(rig.gaze_x + rig.gaze_vx * dt, -1.45f, 1.45f);
    rig.gaze_y = std::clamp(rig.gaze_y + rig.gaze_vy * dt, -1.00f, 1.00f);
    rig.head_tilt = smooth_scalar_step(rig.head_tilt, rig.target_head_tilt, dt, 7.0f);
    rig.curiosity = smooth_scalar_step(rig.curiosity, rig.target_curiosity, dt, 6.5f);

    if (mode_id == 0 && ambient_lux >= 0.08f) {
        if (now_sec >= rig.next_happy_at) {
            rig.happy_until = now_sec + 2.1;
            rig.next_happy_at = now_sec + 10.5 + anim_rand01(rig.rng) * 7.0;
        }
        if (now_sec >= rig.next_curious_at && now_sec >= rig.happy_until) {
            rig.curious_until = now_sec + 1.9;
            rig.target_curiosity = (anim_rand01(rig.rng) > 0.5f) ? 0.72f : -0.72f;
            rig.target_head_tilt = -rig.target_curiosity * 0.35f;
            rig.next_curious_at = now_sec + 6.5 + anim_rand01(rig.rng) * 5.0;
        }
    }

    // Crisp organic blinks + occasional natural double-blink
    if (!rig.blinking && now_sec >= rig.next_blink_at) {
        rig.blinking = true;
        rig.blink_age = 0.0;
        rig.blink_duration = 0.19 + anim_rand01(rig.rng) * 0.04;
        if (!rig.double_blink_queued && anim_rand01(rig.rng) < 0.24f) {
            rig.double_blink_queued = true;
            rig.next_blink_at = now_sec + rig.blink_duration + 0.12;
        } else {
            rig.double_blink_queued = false;
            rig.next_blink_at = now_sec + 2.4 + anim_rand01(rig.rng) * 2.6;
        }
    }

    float lid_open = 1.0f;
    if (rig.blinking) {
        rig.blink_age += dt;
        if (rig.blink_age >= rig.blink_duration) {
            rig.blinking = false;
            lid_open = 1.0f;
        } else {
            const float u = static_cast<float>(rig.blink_age / rig.blink_duration);
            if (u < 0.35f) {
                lid_open = 1.0f - 0.94f * smoothstep01(u / 0.35f);
            } else {
                lid_open = 0.06f + 0.94f * smoothstep01((u - 0.35f) / 0.65f);
            }
        }
    }

    float wake_scale = 1.0f;
    if (rig.transition_age < 0.34) {
        const float wt = static_cast<float>(rig.transition_age / 0.34);
        if (mode_id == 1) {
            const float bump = std::sin(wt * 3.14159265f) * (1.0f - wt) * 0.18f;
            wake_scale = smoothstep01(std::min(1.0f, wt * 1.45f)) + bump;
        } else {
            wake_scale = 0.78f + 0.22f * smoothstep01(wt);
        }
    }

    FaceFrame out{};
    const float breath = std::sin(static_cast<float>(now_sec * 1.45)) * 0.14f;
    const bool sleepy = (mode_id == 0 && ambient_lux < 0.08f && now_sec >= rig.happy_until);
    const bool idle_happy = (mode_id == 0 && now_sec < rig.happy_until);
    const bool idle_curious = (mode_id == 0 && !sleepy && !idle_happy && now_sec < rig.curious_until);

    if (mode_id == 1) out.mood = FaceMood::Listening;
    else if (mode_id == 2) out.mood = FaceMood::Thinking;
    else if (mode_id == 3) out.mood = FaceMood::Speaking;
    else if (idle_happy) out.mood = FaceMood::IdleHappy;
    else if (sleepy) out.mood = FaceMood::IdleSleepy;
    else out.mood = FaceMood::IdleCalm;

    // Centered symmetrically around x=12.0, y=7.4 with clean dark nose bridge at x=11..13
    const float eye_shift_x = std::clamp(rig.gaze_x * 0.65f, -0.95f, 0.95f);
    const float eye_shift_y = std::clamp(rig.gaze_y * 0.55f, -0.65f, 0.65f) + breath;
    const float tilt_eff = (out.mood == FaceMood::IdleSleepy) ? 0.0f : rig.head_tilt;
    out.left_cx = 6.0f + eye_shift_x;
    out.right_cx = 18.0f + eye_shift_x;
    out.left_cy = 7.45f + eye_shift_y - tilt_eff * 0.48f;
    out.right_cy = 7.45f + eye_shift_y + tilt_eff * 0.48f;
    out.gaze_x = rig.gaze_x;
    out.gaze_y = rig.gaze_y;
    out.voice_level = rig.spk_env;

    float base_rx = 3.25f;
    float base_ry = 4.25f;

    if (out.mood == FaceMood::Listening) {
        base_rx = 3.35f;
        base_ry = 4.55f + rig.spk_env * 0.25f;
        out.left_ry_scale = 1.0f + std::clamp(rig.curiosity * 0.05f, -0.05f, 0.06f);
        out.right_ry_scale = 1.0f - std::clamp(rig.curiosity * 0.05f, -0.06f, 0.05f);
    } else if (out.mood == FaceMood::Thinking) {
        base_rx = 3.20f;
        base_ry = 4.05f;
        out.upper_cut = 0.08f;
        const bool right_focused = (rig.curiosity >= 0.0f);
        out.left_upper = right_focused ? 0.36f : 0.02f;
        out.right_upper = right_focused ? 0.02f : 0.36f;
        out.brow_tilt = right_focused ? -0.14f : 0.14f;
        out.left_ry_scale = right_focused ? 0.90f : 1.05f;
        out.right_ry_scale = right_focused ? 1.05f : 0.90f;
    } else if (out.mood == FaceMood::Speaking) {
        base_rx = 3.32f + rig.spk_env * 0.18f;
        base_ry = 4.20f - rig.spk_env * 0.24f;
        out.lower_smile = 0.24f + rig.spk_env * 0.30f;
        out.left_ry_scale = 1.0f;
        out.right_ry_scale = 1.0f;
    } else if (out.mood == FaceMood::IdleHappy) {
        base_rx = 3.55f;
        base_ry = 4.15f;
        out.lower_smile = 0.62f;
        out.brow_tilt = -0.06f;
    } else if (out.mood == FaceMood::IdleSleepy) {
        base_rx = 3.35f;
        base_ry = 3.70f;
        out.upper_cut = 0.45f + 0.05f * std::sin(static_cast<float>(now_sec * 1.1));
    } else { // IdleCalm
        const float asym = std::clamp(rig.curiosity, -0.7f, 0.7f);
        out.left_ry_scale = 1.0f + asym * 0.08f;
        out.right_ry_scale = 1.0f - asym * 0.08f;
        if (idle_curious) {
            out.left_upper = (asym > 0.0f) ? 0.0f : 0.22f;
            out.right_upper = (asym > 0.0f) ? 0.22f : 0.0f;
            out.brow_tilt = asym * 0.16f;
        } else {
            out.brow_tilt = asym * 0.08f;
        }
    }

    out.lid_open = std::clamp(lid_open * wake_scale, 0.14f, 1.15f);
    const float squash = (1.0f - std::clamp(lid_open, 0.0f, 1.0f)) * 0.44f;
    out.eye_rx = base_rx + squash;
    out.eye_ry = std::max(0.72f, base_ry * out.lid_open);
    return out;
}

// Shared exact 25x16 matrix renderer for Vector/Cozmo-style intelligent visor eyes.
// Pure math (zero heap allocations) so both hardware fb5 driver and unit tests render identical pixels.
inline void render_face_matrix(const FaceFrame& f,
                               double t_sec,
                               int width,
                               int height,
                               MatrixRgb* out_pixels) {
    if (!out_pixels || width <= 0 || height <= 0) return;
    const size_t total = static_cast<size_t>(width) * static_cast<size_t>(height);
    if (total > 1024) return;
    std::array<float, 1024> acc_r{};
    std::array<float, 1024> acc_g{};
    std::array<float, 1024> acc_b{};

    auto add_px = [&](int x, int y, float r, float g, float b) {
        if (x < 0 || x >= width || y < 0 || y >= height) return;
        const size_t idx = static_cast<size_t>(y * width + x);
        acc_r[idx] += r;
        acc_g[idx] += g;
        acc_b[idx] += b;
    };

    auto lerp_c = [](MatrixRgb a, MatrixRgb b, float t) -> MatrixRgb {
        const float u = std::clamp(t, 0.0f, 1.0f);
        return MatrixRgb{
            static_cast<uint8_t>(std::clamp(a.r + (b.r - a.r) * u + 0.5f, 0.0f, 255.0f)),
            static_cast<uint8_t>(std::clamp(a.g + (b.g - a.g) * u + 0.5f, 0.0f, 255.0f)),
            static_cast<uint8_t>(std::clamp(a.b + (b.b - a.b) * u + 0.5f, 0.0f, 255.0f)),
        };
    };

    MatrixRgb rim_col{0, 170, 255};
    MatrixRgb core_col{95, 240, 255};
    MatrixRgb sheen_col{205, 252, 255};

    if (f.mood == FaceMood::IdleHappy) {
        rim_col = MatrixRgb{0, 225, 175};
        core_col = MatrixRgb{95, 255, 215};
        sheen_col = MatrixRgb{220, 255, 240};
    } else if (f.mood == FaceMood::IdleSleepy) {
        rim_col = MatrixRgb{18, 92, 185};
        core_col = MatrixRgb{42, 138, 215};
        sheen_col = MatrixRgb{115, 185, 235};
    } else if (f.mood == FaceMood::Listening) {
        rim_col = MatrixRgb{0, 198, 255};
        core_col = MatrixRgb{125, 248, 255};
        sheen_col = MatrixRgb{235, 255, 255};
    } else if (f.mood == FaceMood::Thinking) {
        rim_col = MatrixRgb{115, 78, 255};
        core_col = MatrixRgb{105, 195, 255};
        sheen_col = MatrixRgb{215, 236, 255};
    } else if (f.mood == FaceMood::Speaking) {
        const float warm = 0.15f + f.voice_level * 0.65f;
        rim_col = lerp_c(MatrixRgb{0, 205, 225}, MatrixRgb{255, 168, 68}, warm);
        core_col = lerp_c(MatrixRgb{110, 245, 255}, MatrixRgb{255, 230, 145}, warm);
        sheen_col = MatrixRgb{255, 250, 230};
    }

    const float eye_cxs[2] = {f.left_cx, f.right_cx};
    const float eye_cys[2] = {f.left_cy, f.right_cy};
    const float ry_scales[2] = {f.left_ry_scale, f.right_ry_scale};
    const float extra_upper[2] = {f.left_upper, f.right_upper};

    for (int e = 0; e < 2; ++e) {
        const float ecx = eye_cxs[e];
        const float ecy = eye_cys[e];
        const float rx = std::max(1.8f, f.eye_rx);
        const float ry = std::max(0.55f, f.eye_ry * ry_scales[e]);
        const float cr = std::min(1.65f, std::min(rx * 0.55f, ry * 0.70f));
        const float slope = (e == 0) ? f.brow_tilt : -f.brow_tilt;
        const float u_cut = std::clamp(f.upper_cut + extra_upper[e], 0.0f, 0.72f);

        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const float px = static_cast<float>(x) - ecx;
                const float py = static_cast<float>(y) - ecy;
                // Rounded-box SDF (clean Anki Vector / Cozmo geometry, crisp edges on diffuser)
                const float dx = std::fabs(px) - std::max(0.0f, rx - cr);
                const float dy = std::fabs(py) - std::max(0.0f, ry - cr);
                const float out_d = std::hypot(std::max(dx, 0.0f), std::max(dy, 0.0f));
                const float in_d = std::min(std::max(dx, dy), 0.0f);
                const float sd = out_d + in_d - cr;
                if (sd > 0.85f) continue;

                float alpha = smoothstep01(0.65f - sd * 1.10f);
                const float nx = px / rx;
                const float ny = py / std::max(0.55f, ry);

                if (u_cut > 0.01f || std::fabs(slope) > 0.02f) {
                    const float top_limit = -1.0f + u_cut * 2.0f + nx * slope;
                    alpha *= smoothstep01((ny - top_limit) * 2.6f);
                }

                // Happy upward crescent curve lifts the bottom inward so eye arches joyfully (^ ^)
                if (f.lower_smile > 0.02f && f.lid_open > 0.35f) {
                    const float arch = f.lower_smile * (0.98f - 0.82f * nx * nx);
                    const float bot_limit = 1.0f - std::max(0.0f, arch);
                    alpha *= smoothstep01((bot_limit - ny) * 2.8f);
                }

                if (alpha <= 0.015f) continue;

                // Smooth OLED glass shading (luminous core -> saturated rim, NO dark pupil cutouts)
                const float inner = std::clamp((-sd) / std::max(0.8f, std::min(rx, ry) * 0.85f), 0.0f, 1.0f);
                const float top_glow = std::clamp(0.55f - ny * 0.45f, 0.0f, 1.0f);
                MatrixRgb col = lerp_c(rim_col, core_col, 0.35f + inner * 0.65f);
                col = lerp_c(col, sheen_col, top_glow * 0.24f);
                if (f.lid_open < 0.32f) {
                    col = lerp_c(core_col, sheen_col, 0.55f);
                }
                add_px(x, y, col.r * alpha, col.g * alpha, col.b * alpha);
            }
        }
    }

    // Minimalist subtle indicator on row y=14 ONLY for Thinking & active Speaking
    const int bar_y = height - 2;
    if (bar_y >= 12) {
        if (f.mood == FaceMood::Thinking) {
            const float phase = static_cast<float>(t_sec * 3.0);
            const float sweep = 12.0f + 2.6f * std::sin(phase);
            for (int x = 9; x <= 15; ++x) {
                const float d = std::fabs(static_cast<float>(x) - sweep);
                const float a = std::max(0.0f, 1.0f - d * 0.65f) * 0.72f;
                if (a > 0.02f) add_px(x, bar_y, 130.0f * a, 215.0f * a, 255.0f * a);
            }
        } else if (f.mood == FaceMood::Speaking && f.voice_level > 0.08f) {
            const float half = 0.8f + f.voice_level * 2.4f;
            for (int x = 9; x <= 15; ++x) {
                const float d = std::fabs(static_cast<float>(x) - 12.0f);
                if (d > half) continue;
                const float k = (1.0f - d / (half + 0.5f)) * (0.28f + 0.52f * f.voice_level);
                add_px(x, bar_y, core_col.r * k, core_col.g * k, core_col.b * k);
            }
        }
    }

    for (int i = 0; i < width * height; ++i) {
        out_pixels[i] = MatrixRgb{
            static_cast<uint8_t>(std::clamp(acc_r[i], 0.0f, 255.0f)),
            static_cast<uint8_t>(std::clamp(acc_g[i], 0.0f, 255.0f)),
            static_cast<uint8_t>(std::clamp(acc_b[i], 0.0f, 255.0f)),
        };
    }
}

struct GridPt {
    int x = 0;
    int y = 0;
    bool operator==(const GridPt& o) const { return x == o.x && y == o.y; }
};

struct SnakeArenaState {
    int width = 25;
    int height = 16;
    std::vector<GridPt> body; // body[0] is head
    GridPt prev_tail{};
    GridPt food{18, 7};
    int dir_x = 1;
    int dir_y = 0;
    size_t max_len = 16;
    double accum_sec = 0.0;
    double step_period = 0.105;
    float eat_flash_t = 0.0f;
    GridPt eat_flash_pos{18, 7};
    uint32_t rng = 0x5A4E1CEu;
    bool initialized = false;
};

inline void reset_snake_arena(SnakeArenaState& s, int w, int h) {
    s.width = std::max(8, w);
    s.height = std::max(6, h);
    s.body.clear();
    const int cy = s.height / 2;
    const int cx = std::min(s.width - 2, std::max(4, s.width / 3));
    for (int i = 0; i < 5; ++i) {
        s.body.push_back(GridPt{cx - i, cy});
    }
    s.prev_tail = s.body.back();
    s.dir_x = 1;
    s.dir_y = 0;
    s.accum_sec = 0.0;
    s.eat_flash_t = 0.0f;
    s.food = GridPt{std::min(s.width - 2, cx + 8), cy};
    s.initialized = true;
}

inline void spawn_snake_food(SnakeArenaState& s) {
    for (int attempt = 0; attempt < 64; ++attempt) {
        int fx = static_cast<int>(anim_lcg(s.rng) % static_cast<uint32_t>(s.width));
        int fy = static_cast<int>(anim_lcg(s.rng) % static_cast<uint32_t>(s.height));
        bool clash = false;
        for (const auto& pt : s.body) {
            if (pt.x == fx && pt.y == fy) { clash = true; break; }
        }
        if (!clash) {
            s.food = GridPt{fx, fy};
            return;
        }
    }
    for (int y = 0; y < s.height; ++y) {
        for (int x = 0; x < s.width; ++x) {
            bool clash = false;
            for (const auto& pt : s.body) {
                if (pt.x == x && pt.y == y) { clash = true; break; }
            }
            if (!clash) {
                s.food = GridPt{x, y};
                return;
            }
        }
    }
}

// Advances autonomous snake on a bounded WxH arena with BFS shortest path + safe fallback.
inline void step_snake_arena(SnakeArenaState& s, int w, int h, float dt_sec) {
    if (!s.initialized || s.width != std::max(8, w) || s.height != std::max(6, h) || s.body.empty()) {
        reset_snake_arena(s, w, h);
    }
    const float dt = std::clamp(dt_sec, 0.001f, 0.25f);
    if (s.eat_flash_t > 0.0f) {
        s.eat_flash_t = std::max(0.0f, s.eat_flash_t - dt * 2.2f);
    }
    s.accum_sec += dt;
    while (s.accum_sec >= s.step_period) {
        s.accum_sec -= s.step_period;
        const GridPt head = s.body.front();
        const int n = s.width * s.height;
        std::vector<uint8_t> blocked(static_cast<size_t>(n), 0);
        // Leave last tail cell unblocked since tail advances (unless growing on food)
        for (size_t i = 0; i + 1 < s.body.size(); ++i) {
            const auto& b = s.body[i];
            if (b.x >= 0 && b.x < s.width && b.y >= 0 && b.y < s.height) {
                blocked[static_cast<size_t>(b.y * s.width + b.x)] = 1;
            }
        }

        const int dirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        auto bfs_next_step = [&](GridPt goal, int& out_dx, int& out_dy) -> bool {
            std::vector<int> first_dir(static_cast<size_t>(n), -1);
            std::vector<int> q;
            q.reserve(static_cast<size_t>(n));
            const int start_idx = head.y * s.width + head.x;
            first_dir[static_cast<size_t>(start_idx)] = -2;
            for (int d = 0; d < 4; ++d) {
                const int nx = head.x + dirs[d][0];
                const int ny = head.y + dirs[d][1];
                if (nx < 0 || nx >= s.width || ny < 0 || ny >= s.height) continue;
                const int ni = ny * s.width + nx;
                if (blocked[static_cast<size_t>(ni)]) continue;
                first_dir[static_cast<size_t>(ni)] = d;
                if (nx == goal.x && ny == goal.y) {
                    out_dx = dirs[d][0];
                    out_dy = dirs[d][1];
                    return true;
                }
                q.push_back(ni);
            }
            size_t qi = 0;
            while (qi < q.size()) {
                const int cur = q[qi++];
                const int cx = cur % s.width;
                const int cy = cur / s.width;
                for (int d = 0; d < 4; ++d) {
                    const int nx = cx + dirs[d][0];
                    const int ny = cy + dirs[d][1];
                    if (nx < 0 || nx >= s.width || ny < 0 || ny >= s.height) continue;
                    const int ni = ny * s.width + nx;
                    if (blocked[static_cast<size_t>(ni)] || first_dir[static_cast<size_t>(ni)] != -1) continue;
                    first_dir[static_cast<size_t>(ni)] = first_dir[static_cast<size_t>(cur)];
                    if (nx == goal.x && ny == goal.y) {
                        const int fd = first_dir[static_cast<size_t>(ni)];
                        out_dx = dirs[fd][0];
                        out_dy = dirs[fd][1];
                        return true;
                    }
                    q.push_back(ni);
                }
            }
            return false;
        };

        int next_dx = s.dir_x;
        int next_dy = s.dir_y;
        if (!bfs_next_step(s.food, next_dx, next_dy)) {
            // Safe fallback: pick neighbor maximizing reachable space
            int best_score = -1;
            for (int d = 0; d < 4; ++d) {
                const int nx = head.x + dirs[d][0];
                const int ny = head.y + dirs[d][1];
                if (nx < 0 || nx >= s.width || ny < 0 || ny >= s.height) continue;
                if (blocked[static_cast<size_t>(ny * s.width + nx)]) continue;
                int dist_bonus = (dirs[d][0] == s.dir_x && dirs[d][1] == s.dir_y) ? 2 : 0;
                // Count open neighbors + flood estimate
                std::vector<uint8_t> vis(blocked);
                std::vector<int> fq{ny * s.width + nx};
                vis[static_cast<size_t>(ny * s.width + nx)] = 1;
                for (size_t fi = 0; fi < fq.size() && fq.size() < 64; ++fi) {
                    const int cur = fq[fi];
                    const int cx = cur % s.width;
                    const int cy = cur / s.width;
                    for (int k = 0; k < 4; ++k) {
                        const int tx = cx + dirs[k][0];
                        const int ty = cy + dirs[k][1];
                        if (tx < 0 || tx >= s.width || ty < 0 || ty >= s.height) continue;
                        const int ti = ty * s.width + tx;
                        if (!vis[static_cast<size_t>(ti)]) {
                            vis[static_cast<size_t>(ti)] = 1;
                            fq.push_back(ti);
                        }
                    }
                }
                const int score = static_cast<int>(fq.size()) * 4 + dist_bonus;
                if (score > best_score) {
                    best_score = score;
                    next_dx = dirs[d][0];
                    next_dy = dirs[d][1];
                }
            }
        }

        const GridPt nh{head.x + next_dx, head.y + next_dy};
        if (nh.x < 0 || nh.x >= s.width || nh.y < 0 || nh.y >= s.height ||
            blocked[static_cast<size_t>(nh.y * s.width + nh.x)]) {
            reset_snake_arena(s, s.width, s.height);
            continue;
        }
        s.dir_x = next_dx;
        s.dir_y = next_dy;
        s.prev_tail = s.body.back();
        s.body.insert(s.body.begin(), nh);
        if (nh == s.food) {
            s.eat_flash_pos = s.food;
            s.eat_flash_t = 1.0f;
            if (s.body.size() > s.max_len) {
                while (s.body.size() > 6) s.body.pop_back();
            }
            spawn_snake_food(s);
        } else {
            s.body.pop_back();
        }
    }
}

} // namespace openstation
