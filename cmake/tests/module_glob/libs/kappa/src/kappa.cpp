// SPDX-License-Identifier: Apache-2.0
#include <cs/iota/iota.hpp>
#include <cs/kappa/kappa.hpp>
#include <cs/lambda/lambda.hpp>

namespace cs::kappa {

int value() {
    return cs::iota::value() + cs::lambda::value();
}

} // namespace cs::kappa
