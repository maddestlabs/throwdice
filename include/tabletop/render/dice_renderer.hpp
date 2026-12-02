#pragma once

#include "tabletop/physics/dice_physics.hpp"
#include "eatsbits/ui/geometry.hpp"
#include <vector>

namespace eatsbits::ui {
class BatchRenderer2D;
}

namespace tabletop::render {

class DiceRenderer {
public:
    DiceRenderer() = default;

    /// Renders cast shadows and 3D beveled dice sorted back-to-front by elevation.
    void drawDice(eatsbits::ui::BatchRenderer2D& renderer,
                  const std::vector<tabletop::physics::DieBody>& dice,
                  float viewW,
                  float viewH,
                  const eatsbits::ui::LightSource2D& light) const;

private:
    void drawDieShadow(eatsbits::ui::BatchRenderer2D& renderer,
                       const tabletop::physics::DieBody& die,
                       float viewW,
                       float viewH,
                       const eatsbits::ui::LightSource2D& light) const;

    void drawDieMesh(eatsbits::ui::BatchRenderer2D& renderer,
                     const tabletop::physics::DieBody& die,
                     float viewW,
                     float viewH,
                     const eatsbits::ui::LightSource2D& light) const;
};

} // namespace tabletop::render
