// SPDX-License-Identifier: Apache-2.0
#include <cs/iota/iota.hpp>

#include <secret.hpp>

#include <catch2/catch_test_macros.hpp>

// A module's tests see its private external libraries, as they see its declared modules.
TEST_CASE("iota's tests see iota's private external library", "[iota-tag]") {
    CHECK(cs::iota::value() == secret_value() + 1);
}
