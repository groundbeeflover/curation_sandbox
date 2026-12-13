# SPDX-License-Identifier: Apache-2.0
# Uses fixture::secret in its sources and tests only, so declares it private.
cs_add_module(NAME iota PRIVATE_EXTERNAL fixture::secret)
