#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <random>
#include <vector>

namespace tabletop::physics {

struct Vec3 {
    float x{0.0f};
    float y{0.0f};
    float z{0.0f};

    Vec3 operator+(const Vec3& o) const noexcept { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const noexcept { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator-() const noexcept { return {-x, -y, -z}; }
    Vec3 operator*(float s) const noexcept { return {x * s, y * s, z * s}; }
    Vec3& operator+=(const Vec3& o) noexcept { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) noexcept { x -= o.x; y -= o.y; z -= o.z; return *this; }
    Vec3& operator*=(float s) noexcept { x *= s; y *= s; z *= s; return *this; }
};

struct Quat {
    float w{1.0f};
    float x{0.0f};
    float y{0.0f};
    float z{0.0f};
};

struct DieStyle {
    float bodyR{0.96f}, bodyG{0.93f}, bodyB{0.85f};
    float pipR{0.12f}, pipG{0.11f}, pipB{0.13f};
    float onePipR{0.76f}, onePipG{0.14f}, onePipB{0.14f};
};

struct DieBody {
    int id{0};
    Vec3 pos{640.0f, 360.0f, 28.0f};       // World position in tabletop pixels (z = height above felt, +z up)
    Vec3 vel{0.0f, 0.0f, 0.0f};            // Linear velocity (px/s)
    Quat rot{1.0f, 0.0f, 0.0f, 0.0f};      // Orientation quaternion
    Vec3 angVel{0.0f, 0.0f, 0.0f};         // Angular velocity (rad/s)
    float halfExtent{26.0f};               // Cube half-size in tabletop pixels (~52px die)
    float mass{1.0f};
    float invMass{1.0f};
    float invInertia{0.0022f};
    bool sleeping{false};
    float sleepTimer{0.0f};
    bool grabbed{false};
    uint32_t ownerPointer{0};
    Vec3 grabTarget{0.0f, 0.0f, 0.0f};
    int topValue{1};                       // 1..6 face currently pointing most upward (+Z)
    DieStyle style{};
};

struct ImpactEvent {
    int dieId{0};
    float speed{0.0f};   // Normal impact speed (px/s)
    float x{0.0f};
    float y{0.0f};
    bool dieToDie{false};
};

// Vector / Quaternion math helpers
Vec3 cross(const Vec3& a, const Vec3& b) noexcept;
float dot(const Vec3& a, const Vec3& b) noexcept;
float length(const Vec3& v) noexcept;
Vec3 normalize(const Vec3& v) noexcept;
Quat normalize(const Quat& q) noexcept;
Quat mul(const Quat& a, const Quat& b) noexcept;
Vec3 rotateVec(const Quat& q, const Vec3& v) noexcept;

class DicePhysicsWorld {
public:
    using ImpactCallback = std::function<void(const ImpactEvent&)>;

    DicePhysicsWorld();

    void setBounds(float width, float height) noexcept;
    void setSurfaceProperties(float floorRestitution, float floorFriction) noexcept {
        floorRestitution_ = floorRestitution;
        floorFriction_ = floorFriction;
    }
    void setImpactCallback(ImpactCallback cb) { onImpact_ = std::move(cb); }

    int spawnDie(float x, float y, float z, const DieStyle& style, float halfExtent = 26.0f);
    void clear();

    /// Fixed-timestep integration (internally substeps at 120 Hz).
    void step(float dt);

    /// Gives all dice a lively upward pop + spin roll.
    void rollAll();

    /// Gives a single die a crisp upward pop + spin roll.
    void rollDie(int dieId, float vx = 0.0f, float vy = 0.0f);

    /// Wakes all non-grabbed sleeping dice.
    void wakeAll() noexcept;

    /// Enables or disables continuous accelerometer / tilt-gravity physics.
    void setMotionEnabled(bool enabled) noexcept;
    [[nodiscard]] bool motionEnabled() const noexcept { return motionEnabled_; }

    /// Feeds normalized gravity direction (gx, gy, gz) and linear shake acceleration (m/s^2)
    /// in tabletop coordinates (+X right, +Y down, +Z up out of table; flat face-up gravity = 0, 0, -1).
    void setAccelerometer(float gx, float gy, float gz,
                          float linAx, float linAy, float linAz) noexcept;

    /// Hit-tests a 2D tabletop point against all dice (returns die index or -1).
    int hitTest(float x, float y) const noexcept;

    void grabDie(int index, uint32_t pointerId, float x, float y);
    void moveGrabbedDie(uint32_t pointerId, float x, float y);
    void releaseGrabbedDie(uint32_t pointerId, float flickVx, float flickVy);

    [[nodiscard]] const std::vector<DieBody>& dice() const noexcept { return dice_; }
    [[nodiscard]] std::vector<DieBody>& dice() noexcept { return dice_; }
    [[nodiscard]] bool allSettled() const noexcept;
    [[nodiscard]] int totalValue() const noexcept;

private:
    void substep(float dt);
    void resolvePlaneContact(DieBody& d, const Vec3& normal, float planeDist, float restitution, float friction);
    void resolveDieToDie(DieBody& a, DieBody& b);
    void updateTopValue(DieBody& d) noexcept;

    float boundsW_{1280.0f};
    float boundsH_{720.0f};
    float floorRestitution_{0.24f};
    float floorFriction_{0.72f};
    bool motionEnabled_{true};
    Vec3 gravityDir_{0.0f, 0.0f, -1.0f};
    Vec3 linAccel_{0.0f, 0.0f, 0.0f};
    float accumulator_{0.0f};
    int nextId_{1};
    std::vector<DieBody> dice_;
    std::mt19937 rng_{1337};
    ImpactCallback onImpact_;
};

} // namespace tabletop::physics
