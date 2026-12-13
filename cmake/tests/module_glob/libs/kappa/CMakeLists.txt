# SPDX-License-Identifier: Apache-2.0
# Declares iota and lambda, and so must not see their private external library.
cs_add_module(NAME kappa DEPS iota lambda)
