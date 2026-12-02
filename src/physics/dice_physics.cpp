#include "tabletop/physics/dice_physics.hpp"

#include <algorithm>
#include <cmath>

namespace tabletop::physics {

namespace {

constexpr float kRenderCamZ = 1450.0f;

struct FrustumWall {
    Vec3 normal;
    float planeDist;
};

struct SafeMargins {
    float left;
    float right;
    float top;
    float bottom;
};

SafeMargins computeSafeMargins(float boundsW, float boundsH) noexcept {
    return {
        std::min(22.0f, boundsW * 0.10f),
        std::min(22.0f, boundsW * 0.10f),
        std::min(58.0f, boundsH * 0.16f),
        std::min(68.0f, boundsH * 0.18f)
    };
}

std::array<FrustumWall, 4> computeFrustumWalls(float boundsW, float boundsH) noexcept {
    const auto m = computeSafeMargins(boundsW, boundsH);
    const float cx = boundsW * 0.5f;
    const float cy = boundsH * 0.5f;
    const float rightX = boundsW - m.right;
    const float botY = boundsH - m.bottom;

    const float dxL = std::max(0.0f, cx - m.left);
    const float dxR = std::max(0.0f, rightX - cx);
    const float dyT = std::max(0.0f, cy - m.top);
    const float dyB = std::max(0.0f, botY - cy);

    const float lenL = std::hypot(kRenderCamZ, dxL);
    const float lenR = std::hypot(kRenderCamZ, dxR);
    const float lenT = std::hypot(kRenderCamZ, dyT);
    const float lenB = std::hypot(kRenderCamZ, dyB);

    return {{
        // Left frustum wall: projected sx >= m.left at all heights z
        {{ kRenderCamZ / lenL, 0.0f, -dxL / lenL },  (kRenderCamZ * m.left) / lenL },
        // Right frustum wall: projected sx <= boundsW - m.right at all heights z
        {{-kRenderCamZ / lenR, 0.0f, -dxR / lenR }, -(kRenderCamZ * rightX) / lenR },
        // Top frustum wall: projected sy >= m.top (clears top HUD bar)
        {{ 0.0f,  kRenderCamZ / lenT, -dyT / lenT },  (kRenderCamZ * m.top) / lenT },
        // Bottom frustum wall: projected sy <= boundsH - m.bottom (clears bottom HUD buttons)
        {{ 0.0f, -kRenderCamZ / lenB, -dyB / lenB }, -(kRenderCamZ * botY) / lenB }
    }};
}

void clampPositionToFrustum(Vec3& pos, float padRadius, float boundsW, float boundsH) noexcept {
    const auto m = computeSafeMargins(boundsW, boundsH);
    const float cx = boundsW * 0.5f;
    const float cy = boundsH * 0.5f;
    const float zScale = std::clamp((kRenderCamZ - std::clamp(pos.z, 0.0f, kRenderCamZ * 0.8f)) / kRenderCamZ, 0.25f, 1.0f);
    const float minX = cx - std::max(0.0f, (cx - m.left) * zScale - padRadius);
    const float maxX = cx + std::max(0.0f, (boundsW - m.right - cx) * zScale - padRadius);
    const float minY = cy - std::max(0.0f, (cy - m.top) * zScale - padRadius);
    const float maxY = cy + std::max(0.0f, (boundsH - m.bottom - cy) * zScale - padRadius);
    pos.x = std::clamp(pos.x, minX, maxX);
    pos.y = std::clamp(pos.y, minY, maxY);
}

} // namespace

Vec3 cross(const Vec3& a, const Vec3& b) noexcept {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

float dot(const Vec3& a, const Vec3& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float length(const Vec3& v) noexcept {
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

Vec3 normalize(const Vec3& v) noexcept {
    const float len = length(v);
    if (len < 1e-6f) return {0.0f, 0.0f, 1.0f};
    return v * (1.0f / len);
}

Quat normalize(const Quat& q) noexcept {
    const float len = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    if (len < 1e-6f) return {1.0f, 0.0f, 0.0f, 0.0f};
    const float inv = 1.0f / len;
    return {q.w * inv, q.x * inv, q.y * inv, q.z * inv};
}

Quat mul(const Quat& a, const Quat& b) noexcept {
    return {
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w
    };
}

Vec3 rotateVec(const Quat& q, const Vec3& v) noexcept {
    const Vec3 u{q.x, q.y, q.z};
    const Vec3 t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}

DicePhysicsWorld::DicePhysicsWorld() = default;

void DicePhysicsWorld::setBounds(float width, float height) noexcept {
    boundsW_ = std::max(320.0f, width);
    boundsH_ = std::max(240.0f, height);
    for (auto& d : dice_) {
        clampPositionToFrustum(d.pos, d.halfExtent * 1.15f, boundsW_, boundsH_);
    }
}

int DicePhysicsWorld::spawnDie(float x, float y, float z, const DieStyle& style, float halfExtent) {
    DieBody d{};
    d.id = nextId_++;
    d.pos = {x, y, std::max(z, halfExtent)};
    d.halfExtent = halfExtent;
    d.mass = 1.0f;
    d.invMass = 1.0f;
    // Solid cube moment of inertia: I = (1/6) * m * s^2 = (2/3) * m * halfExtent^2
    const float inertia = (2.0f / 3.0f) * d.mass * halfExtent * halfExtent;
    d.invInertia = 1.0f / std::max(1.0f, inertia);
    d.style = style;

    std::uniform_real_distribution<float> dist(-1.0f, 1.0f);
    d.rot = normalize(Quat{dist(rng_), dist(rng_), dist(rng_), dist(rng_)});
    d.angVel = {dist(rng_) * 8.0f, dist(rng_) * 8.0f, dist(rng_) * 6.0f};
    d.vel = {dist(rng_) * 140.0f, dist(rng_) * 140.0f, 180.0f};
    updateTopValue(d);
    dice_.push_back(d);
    return d.id;
}

void DicePhysicsWorld::clear() {
    dice_.clear();
}

void DicePhysicsWorld::rollDie(int dieId, float vx, float vy) {
    std::uniform_real_distribution<float> dist(-1.0f, 1.0f);
    for (auto& d : dice_) {
        if (d.id != dieId || d.grabbed) continue;
        d.sleeping = false;
        d.sleepTimer = 0.0f;
        d.pos.z = std::max(d.pos.z, d.halfExtent + 6.0f);
        d.vel.x = (std::abs(vx) > 1.0f) ? vx : dist(rng_) * 420.0f;
        d.vel.y = (std::abs(vy) > 1.0f) ? vy : dist(rng_) * 420.0f;
        d.vel.z = 540.0f + std::abs(dist(rng_)) * 240.0f;
        d.angVel = {
            (dist(rng_) >= 0.0f ? 1.0f : -1.0f) * (10.0f + std::abs(dist(rng_)) * 14.0f),
            (dist(rng_) >= 0.0f ? 1.0f : -1.0f) * (10.0f + std::abs(dist(rng_)) * 14.0f),
            dist(rng_) * 12.0f
        };
    }
}

void DicePhysicsWorld::rollAll() {
    for (const auto& d : dice_) {
        rollDie(d.id);
    }
}

void DicePhysicsWorld::wakeAll() noexcept {
    for (auto& d : dice_) {
        if (!d.grabbed) {
            d.sleeping = false;
            d.sleepTimer = 0.0f;
        }
    }
}

void DicePhysicsWorld::setMotionEnabled(bool enabled) noexcept {
    motionEnabled_ = enabled;
    if (!motionEnabled_) {
        gravityDir_ = {0.0f, 0.0f, -1.0f};
        linAccel_ = {0.0f, 0.0f, 0.0f};
    }
}

void DicePhysicsWorld::setAccelerometer(float gx, float gy, float gz,
                                        float linAx, float linAy, float linAz) noexcept {
    if (!motionEnabled_) return;

    // Normalize incoming gravity direction (with safe fallback to flat table -Z)
    const Vec3 gRaw{gx, gy, gz};
    const float gLen = length(gRaw);
    if (gLen > 0.1f) {
        Vec3 gNorm = gRaw * (1.0f / gLen);
        // Apply a small XY deadzone (~0.09g) so resting nearly flat stays calm
        const float xyMag = std::hypot(gNorm.x, gNorm.y);
        if (xyMag < 0.09f) {
            gNorm.x = 0.0f;
            gNorm.y = 0.0f;
            gNorm.z = (gNorm.z <= 0.0f) ? -1.0f : 1.0f;
        }
        // Smooth slightly to filter MEMS high-frequency jitter
        gravityDir_.x = gravityDir_.x * 0.65f + gNorm.x * 0.35f;
        gravityDir_.y = gravityDir_.y * 0.65f + gNorm.y * 0.35f;
        gravityDir_.z = gravityDir_.z * 0.65f + gNorm.z * 0.35f;
    }

    // Store linear shake acceleration (clamped for numerical stability)
    const Vec3 aRaw{
        std::clamp(linAx, -45.0f, 45.0f),
        std::clamp(linAy, -45.0f, 45.0f),
        std::clamp(linAz, -45.0f, 45.0f)
    };
    const float aMag = length(aRaw);
    if (aMag > 1.15f) {
        linAccel_ = aRaw;
    }

    // Wake sleeping dice if the user tilts noticeably or shakes the device
    const float tiltXY = std::hypot(gravityDir_.x, gravityDir_.y);
    if (tiltXY > 0.22f || aMag > 2.0f || gravityDir_.z > 0.15f) {
        wakeAll();
    }
}

int DicePhysicsWorld::hitTest(float x, float y) const noexcept {
    int best = -1;
    float bestDistSq = 1e9f;
    for (int i = 0; i < static_cast<int>(dice_.size()); ++i) {
        const auto& d = dice_[static_cast<size_t>(i)];
        // Touch-friendly minimum grab radius even for realistically-sized dice
        const float r = std::max(d.halfExtent * 1.75f, 28.0f);
        const float dx = x - d.pos.x;
        const float dy = y - d.pos.y;
        const float d2 = dx * dx + dy * dy;
        if (d2 <= r * r && d2 < bestDistSq) {
            bestDistSq = d2;
            best = i;
        }
    }
    return best;
}

void DicePhysicsWorld::grabDie(int index, uint32_t pointerId, float x, float y) {
    if (index < 0 || index >= static_cast<int>(dice_.size())) return;
    auto& d = dice_[static_cast<size_t>(index)];
    if (d.grabbed) return;
    d.grabbed = true;
    d.sleeping = false;
    d.sleepTimer = 0.0f;
    d.ownerPointer = pointerId;
    d.grabTarget = {x, y, std::max(d.halfExtent * 4.0f, 58.0f)};
    clampPositionToFrustum(d.grabTarget, d.halfExtent * 1.15f, boundsW_, boundsH_);
}

void DicePhysicsWorld::moveGrabbedDie(uint32_t pointerId, float x, float y) {
    for (auto& d : dice_) {
        if (d.grabbed && d.ownerPointer == pointerId) {
            d.grabTarget = {x, y, std::max(d.halfExtent * 4.0f, 58.0f)};
            clampPositionToFrustum(d.grabTarget, d.halfExtent * 1.15f, boundsW_, boundsH_);
        }
    }
}

void DicePhysicsWorld::releaseGrabbedDie(uint32_t pointerId, float flickVx, float flickVy) {
    std::uniform_real_distribution<float> dist(-1.0f, 1.0f);
    for (auto& d : dice_) {
        if (d.grabbed && d.ownerPointer == pointerId) {
            d.grabbed = false;
            d.ownerPointer = 0;
            d.sleeping = false;
            d.sleepTimer = 0.0f;
            const float speed = std::hypot(flickVx, flickVy);
            d.vel.x = std::clamp(flickVx * 0.72f, -1500.0f, 1500.0f);
            d.vel.y = std::clamp(flickVy * 0.72f, -1500.0f, 1500.0f);
            d.vel.z = std::clamp(180.0f + speed * 0.22f, 180.0f, 520.0f);
            // Natural spin coupled to throw direction + slight random tumble
            const float invR = 1.0f / std::max(10.0f, d.halfExtent);
            d.angVel.x = -d.vel.y * invR * 0.65f + dist(rng_) * 8.0f;
            d.angVel.y = d.vel.x * invR * 0.65f + dist(rng_) * 8.0f;
            d.angVel.z = dist(rng_) * 10.0f;
        }
    }
}

bool DicePhysicsWorld::allSettled() const noexcept {
    for (const auto& d : dice_) {
        if (d.grabbed || !d.sleeping) return false;
    }
    return !dice_.empty();
}

int DicePhysicsWorld::totalValue() const noexcept {
    int sum = 0;
    for (const auto& d : dice_) sum += d.topValue;
    return sum;
}

void DicePhysicsWorld::step(float dt) {
    constexpr float kFixedDt = 1.0f / 120.0f;
    accumulator_ = std::min(accumulator_ + dt, 0.06f);
    while (accumulator_ >= kFixedDt) {
        substep(kFixedDt);
        accumulator_ -= kFixedDt;
    }
}

void DicePhysicsWorld::substep(float dt) {
    constexpr float kGravityMag = 2350.0f; // Crisp tabletop scale (~14-26px halfExtent ≈ 1cm, 9.81 m/s^2)
    constexpr float kAccelPxPerMps2 = 240.0f; // 2350 / 9.81 ≈ 239.5 px/s^2 per m/s^2
    constexpr float kCeilingZ = 340.0f;
    const auto frustumWalls = computeFrustumWalls(boundsW_, boundsH_);

    const Vec3 effGravity = motionEnabled_
        ? Vec3{gravityDir_.x * kGravityMag, gravityDir_.y * kGravityMag, gravityDir_.z * kGravityMag}
        : Vec3{0.0f, 0.0f, -kGravityMag};
    const float shakeMag = motionEnabled_ ? length(linAccel_) : 0.0f;
    const Vec3 shakeForce = (motionEnabled_ && shakeMag > 1.15f)
        ? (linAccel_ * kAccelPxPerMps2)
        : Vec3{0.0f, 0.0f, 0.0f};
    std::uniform_real_distribution<float> jitterDist(-1.0f, 1.0f);

    for (auto& d : dice_) {
        if (d.grabbed) {
            // Spring-damped hand lift + gentle rattle spin while held
            const Vec3 diff = d.grabTarget - d.pos;
            d.vel = diff * 22.0f;
            d.pos += d.vel * dt;
            d.angVel.x += (-d.vel.y * 0.008f - d.angVel.x * 4.0f) * dt;
            d.angVel.y += (d.vel.x * 0.008f - d.angVel.y * 4.0f) * dt;
            d.angVel.z *= std::exp(-3.0f * dt);
            Quat spin{0.0f, d.angVel.x * 0.5f * dt, d.angVel.y * 0.5f * dt, d.angVel.z * 0.5f * dt};
            Quat dq = mul(spin, d.rot);
            d.rot = normalize({d.rot.w + dq.w, d.rot.x + dq.x, d.rot.y + dq.y, d.rot.z + dq.z});
            updateTopValue(d);
            continue;
        }

        if (d.sleeping) continue;

        // Gravity (tilt-aware when motion is enabled) + continuous shake acceleration + air drag
        d.vel += (effGravity + shakeForce) * dt;
        if (shakeMag > 2.2f) {
            // Impart natural tumble spin proportional to shake intensity so dice roll rather than slide flat
            const float spinGain = std::min(shakeMag - 2.0f, 22.0f) * 2.6f * dt;
            d.angVel.x += (-linAccel_.y * 0.22f + jitterDist(rng_)) * spinGain;
            d.angVel.y += (linAccel_.x * 0.22f + jitterDist(rng_)) * spinGain;
            d.angVel.z += jitterDist(rng_) * spinGain * 0.65f;
            // Small upward lift on strong lateral shakes so dice hop cleanly over felt friction
            if (d.pos.z <= d.halfExtent * 1.25f && shakeMag > 4.5f) {
                d.vel.z += std::min((shakeMag - 4.0f) * 55.0f, 420.0f) * dt;
            }
        }

        const float linDrag = std::exp(-0.45f * dt);
        const float angDrag = std::exp(-0.55f * dt);
        d.vel *= linDrag;
        d.angVel *= angDrag;

        // Integrate pose
        d.pos += d.vel * dt;
        Quat spin{0.0f, d.angVel.x * 0.5f * dt, d.angVel.y * 0.5f * dt, d.angVel.z * 0.5f * dt};
        Quat dq = mul(spin, d.rot);
        d.rot = normalize({d.rot.w + dq.w, d.rot.x + dq.x, d.rot.y + dq.y, d.rot.z + dq.z});

        // Floor (z = 0), virtual dice-tray ceiling, and 4 perspective-frustum screen-margin walls
        resolvePlaneContact(d, {0.0f, 0.0f, 1.0f}, 0.0f, floorRestitution_, floorFriction_);
        resolvePlaneContact(d, {0.0f, 0.0f, -1.0f}, -kCeilingZ, 0.45f, 0.25f);
        for (const auto& wall : frustumWalls) {
            resolvePlaneContact(d, wall.normal, wall.planeDist, 0.55f, 0.30f);
        }
    }

    // Decay transient shake acceleration smoothly between sensor events
    if (motionEnabled_) {
        linAccel_ *= std::exp(-12.0f * dt);
    }

    // Die-to-die 3D collisions
    for (size_t i = 0; i < dice_.size(); ++i) {
        for (size_t j = i + 1; j < dice_.size(); ++j) {
            resolveDieToDie(dice_[i], dice_[j]);
        }
    }

    // Re-clamp against floor and frustum walls so die-to-die separation cannot push a die off-screen
    for (auto& d : dice_) {
        if (d.grabbed || d.sleeping) continue;
        resolvePlaneContact(d, {0.0f, 0.0f, 1.0f}, 0.0f, 0.0f, floorFriction_);
        for (const auto& wall : frustumWalls) {
            resolvePlaneContact(d, wall.normal, wall.planeDist, 0.0f, 0.30f);
        }
    }

    // Sleep check, face-alignment settling torque, & settled face detection
    for (auto& d : dice_) {
        if (d.grabbed) continue;
        updateTopValue(d);
        if (d.sleeping) continue;

        const float vSpeed = length(d.vel);
        const float wSpeed = length(d.angVel);
        const bool nearFloor = (d.pos.z <= d.halfExtent * 1.32f);

        // When low and slow on the table, apply gentle face-settling torque & damping
        // so the die lands solidly on its face instead of micro-rocking edge-to-edge.
        if (nearFloor && vSpeed < 160.0f && wSpeed < 5.5f) {
            static constexpr Vec3 kLocalNormals[6] = {
                {0, 0, 1}, {0, 0, -1}, {0, 1, 0}, {0, -1, 0}, {1, 0, 0}, {-1, 0, 0}
            };
            Vec3 bestWorldN{0, 0, 1};
            float bestZ = -2.0f;
            for (const auto& ln : kLocalNormals) {
                const Vec3 wn = rotateVec(d.rot, ln);
                if (wn.z > bestZ) {
                    bestZ = wn.z;
                    bestWorldN = wn;
                }
            }
            // Only pull toward flat if already leaning clearly toward a face (not balanced on an edge)
            if (bestZ > 0.78f) {
                const Vec3 tiltAxis = cross(bestWorldN, Vec3{0.0f, 0.0f, 1.0f});
                d.angVel += tiltAxis * (28.0f * dt);
                d.angVel *= std::exp(-7.5f * dt);
                d.vel.x *= std::exp(-5.0f * dt);
                d.vel.y *= std::exp(-5.0f * dt);
            }
        }

        const bool canSleep = !motionEnabled_ || (shakeMag < 1.8f && gravityDir_.z < -0.45f);
        if (canSleep && d.pos.z <= d.halfExtent * 1.18f && vSpeed < 34.0f && wSpeed < 1.25f) {
            d.sleepTimer += dt;
            if (d.sleepTimer > 0.12f) {
                // Snap top face cleanly to exact +Z while preserving natural yaw around Z
                static constexpr Vec3 kLocalNormals[6] = {
                    {0, 0, 1}, {0, 0, -1}, {0, 1, 0}, {0, -1, 0}, {1, 0, 0}, {-1, 0, 0}
                };
                Vec3 bestWorldN{0, 0, 1};
                float bestZ = -2.0f;
                for (const auto& ln : kLocalNormals) {
                    const Vec3 wn = rotateVec(d.rot, ln);
                    if (wn.z > bestZ) {
                        bestZ = wn.z;
                        bestWorldN = wn;
                    }
                }
                const Vec3 axis = cross(bestWorldN, Vec3{0.0f, 0.0f, 1.0f});
                const float sinA = length(axis);
                if (sinA > 1e-4f) {
                    const float angle = std::atan2(sinA, std::clamp(bestZ, -1.0f, 1.0f));
                    const Vec3 u = axis * (1.0f / sinA);
                    const float half = angle * 0.5f;
                    const Quat alignQ{std::cos(half), u.x * std::sin(half), u.y * std::sin(half), u.z * std::sin(half)};
                    d.rot = normalize(mul(alignQ, d.rot));
                }
                d.pos.z = d.halfExtent;
                d.vel = {0.0f, 0.0f, 0.0f};
                d.angVel = {0.0f, 0.0f, 0.0f};
                d.sleeping = true;
                updateTopValue(d);
            }
        } else {
            d.sleepTimer = 0.0f;
        }
    }
}

void DicePhysicsWorld::resolvePlaneContact(DieBody& d, const Vec3& n, float planeDist,
                                           float restitution, float friction) {
    const float h = d.halfExtent;
    static constexpr Vec3 kLocalCorners[8] = {
        {-1, -1, -1}, {1, -1, -1}, {-1, 1, -1}, {1, 1, -1},
        {-1, -1,  1}, {1, -1,  1}, {-1, 1,  1}, {1, 1,  1}
    };

    float maxPen = 0.0f;
    Vec3 penCorners[8];
    int contactCount = 0;

    for (int i = 0; i < 8; ++i) {
        const Vec3 r = rotateVec(d.rot, kLocalCorners[i] * h);
        const Vec3 worldPt = d.pos + r;
        const float signedDist = dot(worldPt, n) - planeDist;
        if (signedDist < 0.0f) {
            const float pen = -signedDist;
            if (pen > maxPen) maxPen = pen;
            penCorners[contactCount++] = r;
        }
    }

    if (contactCount == 0) return;

    // Positional correction
    d.pos += n * maxPen;

    // Sequential impulse across all penetrating corners (eliminates single-point edge-to-edge quivering)
    float peakImpactSpeed = 0.0f;
    const float invContacts = 1.0f / static_cast<float>(contactCount);
    for (int iter = 0; iter < 2; ++iter) {
        for (int c = 0; c < contactCount; ++c) {
            const Vec3& r = penCorners[c];
            const Vec3 vContact = d.vel + cross(d.angVel, r);
            const float vn = dot(vContact, n);
            if (vn >= 0.0f) continue;

            if (iter == 0 && std::abs(vn) > peakImpactSpeed) {
                peakImpactSpeed = std::abs(vn);
            }

            const float effRestitution = (std::abs(vn) < 95.0f) ? 0.0f : restitution;
            const Vec3 rCrossN = cross(r, n);
            const float denom = d.invMass + dot(rCrossN, rCrossN) * d.invInertia;
            const float jn = -(1.0f + effRestitution) * vn / std::max(1e-5f, denom) * invContacts;

            const Vec3 impulseN = n * jn;
            d.vel += impulseN * d.invMass;
            d.angVel += cross(r, impulseN) * d.invInertia;

            // Tangential Coulomb friction
            const Vec3 vPost = d.vel + cross(d.angVel, r);
            const Vec3 vTan = vPost - n * dot(vPost, n);
            const float tanSpeed = length(vTan);
            if (tanSpeed > 1e-3f) {
                const Vec3 tDir = vTan * (1.0f / tanSpeed);
                const Vec3 rCrossT = cross(r, tDir);
                const float denomT = d.invMass + dot(rCrossT, rCrossT) * d.invInertia;
                float jt = -tanSpeed / std::max(1e-5f, denomT) * invContacts;
                const float maxFriction = friction * jn;
                jt = std::clamp(jt, -maxFriction, maxFriction);

                const Vec3 impulseT = tDir * jt;
                d.vel += impulseT * d.invMass;
                d.angVel += cross(r, impulseT) * d.invInertia;
            }
        }
    }

    // Extra damping when multiple corners are resting on the table floor
    if (contactCount >= 2 && n.z > 0.9f) {
        const float damp = (contactCount >= 4) ? 0.78f : 0.92f;
        d.angVel *= damp;
        d.vel.x *= 0.94f;
        d.vel.y *= 0.94f;
    }

    if (onImpact_ && peakImpactSpeed > 85.0f) {
        onImpact_(ImpactEvent{d.id, peakImpactSpeed, d.pos.x, d.pos.y, false});
    }
}

void DicePhysicsWorld::resolveDieToDie(DieBody& a, DieBody& b) {
    if (a.sleeping && b.sleeping) return;
    if (a.grabbed && b.grabbed) return;

    const Vec3 delta = b.pos - a.pos;
    const float minDist = (a.halfExtent + b.halfExtent) * 1.18f;
    const float distSq = dot(delta, delta);
    if (distSq >= minDist * minDist || distSq < 1e-5f) return;

    const float dist = std::sqrt(distSq);
    const Vec3 n = delta * (1.0f / dist);
    const float pen = minDist - dist;

    a.sleeping = false;
    b.sleeping = false;

    const float wA = a.grabbed ? 0.0f : a.invMass;
    const float wB = b.grabbed ? 0.0f : b.invMass;
    const float wSum = wA + wB;
    if (wSum <= 0.0f) return;

    a.pos -= n * (pen * (wA / wSum));
    b.pos += n * (pen * (wB / wSum));

    const Vec3 relVel = b.vel - a.vel;
    const float vn = dot(relVel, n);
    if (vn < 0.0f) {
        const float restitution = 0.45f;
        const float j = -(1.0f + restitution) * vn / wSum;
        const Vec3 imp = n * j;
        if (!a.grabbed) a.vel -= imp * a.invMass;
        if (!b.grabbed) b.vel += imp * b.invMass;

        // Add subtle spin transfer on die-to-die clack
        if (!a.grabbed) a.angVel += cross(n, relVel) * (0.002f);
        if (!b.grabbed) b.angVel -= cross(n, relVel) * (0.002f);

        if (onImpact_ && std::abs(vn) > 60.0f) {
            onImpact_(ImpactEvent{a.id, std::abs(vn), (a.pos.x + b.pos.x) * 0.5f, (a.pos.y + b.pos.y) * 0.5f, true});
        }
    }
}

void DicePhysicsWorld::updateTopValue(DieBody& d) noexcept {
    // Standard Western d6 layout (opposite faces sum to 7):
    // +Z = 1, -Z = 6, +Y = 2, -Y = 5, +X = 3, -X = 4
    static constexpr struct { Vec3 localNormal; int value; } kFaces[6] = {
        {{ 0,  0,  1}, 1},
        {{ 0,  0, -1}, 6},
        {{ 0,  1,  0}, 2},
        {{ 0, -1,  0}, 5},
        {{ 1,  0,  0}, 3},
        {{-1,  0,  0}, 4}
    };
    float bestZ = -2.0f;
    int bestVal = 1;
    for (const auto& f : kFaces) {
        const Vec3 wn = rotateVec(d.rot, f.localNormal);
        if (wn.z > bestZ) {
            bestZ = wn.z;
            bestVal = f.value;
        }
    }
    d.topValue = bestVal;
}

} // namespace tabletop::physics
