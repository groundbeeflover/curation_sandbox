// SPDX-License-Identifier: Apache-2.0

#include <cs/world/world.hpp>

namespace cs::world {

bool Light::operator==(const Light& other) const {
    // Both spots absent, or both present with equal values.
    const bool same_spot =
        spot == nullptr || other.spot == nullptr ? spot == other.spot : *spot == *other.spot;
    return entity == other.entity && luminaire == other.luminaire && same_spot &&
           colour_temperature_k == other.colour_temperature_k;
}

} // namespace cs::world
