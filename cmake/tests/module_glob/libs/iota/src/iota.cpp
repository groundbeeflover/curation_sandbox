// SPDX-License-Identifier: Apache-2.0
#include <cs/iota/iota.hpp>

#include <secret.hpp>

namespace cs::iota {

int value() {
    return secret_value() + 1;
}

} // namespace cs::iota
