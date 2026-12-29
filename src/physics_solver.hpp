#pragma once

#include "config.hpp"
#include <algorithm>
#include <cmath>
#include <mutex>

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }

    float Dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
    float Length() const { return std::sqrt(x * x + y * y + z * z); }
};

class PhysicsSolver {
public:
    void SetConfig(const PhysicsConfig& cfg) {
        std::scoped_lock lk(mtx_);
        cfg_ = cfg;
    }

    PhysicsConfig GetConfig() const {
        std::scoped_lock lk(mtx_);
        return cfg_;
    }

    void AddImpulse(const Vec3& impulse) {
        std::scoped_lock lk(mtx_);
        pending_impulse_ += impulse * cfg_.inertia_scale;
    }

    void Reset() {
        std::scoped_lock lk(mtx_);
        disp_ = {};
        vel_ = {};
        pending_impulse_ = {};
    }

    Vec3 Step(float dt_sec) {
        std::scoped_lock lk(mtx_);
        const float dt = std::clamp(dt_sec, 1e-4f, 0.05f);

        vel_ += pending_impulse_;
        pending_impulse_ = {};

        const Vec3 ext_acc{0.0f, cfg_.gravity_bias, 0.0f};
        const int substeps = std::max(1, static_cast<int>(dt / (1.0f / 120.0f)) + 1);
        const float h = dt / static_cast<float>(substeps);

        for (int i = 0; i < substeps; ++i) {
            Vec3 spring_acc{
                (-cfg_.stiffness * disp_.x - cfg_.damping * vel_.x) / cfg_.mass + ext_acc.x,
                (-cfg_.stiffness * disp_.y - cfg_.damping * vel_.y) / cfg_.mass + ext_acc.y,
                (-cfg_.stiffness * disp_.z - cfg_.damping * vel_.z) / cfg_.mass + ext_acc.z,
            };
            vel_ += spring_acc * h;
            disp_ += vel_ * h;

            const float dist = disp_.Length();
            if (dist > cfg_.max_displacement && dist > 1e-6f) {
                Vec3 n{disp_.x / dist, disp_.y / dist, disp_.z / dist};
                disp_ = n * cfg_.max_displacement;
                const float outward = vel_.Dot(n);
                if (outward > 0.0f) vel_ -= n * outward;
            }
        }
        return disp_;
    }

    Vec3 CurrentDisplacement() const {
        std::scoped_lock lk(mtx_);
        return disp_;
    }

private:
    mutable std::mutex mtx_;
    PhysicsConfig cfg_;
    Vec3 disp_;
    Vec3 vel_;
    Vec3 pending_impulse_;
};
