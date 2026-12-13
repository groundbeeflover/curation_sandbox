# SPDX-License-Identifier: Apache-2.0
find_package(nlohmann_json CONFIG REQUIRED)
find_package(miniz CONFIG REQUIRED)

# JSON for project.json and manifest.json, miniz for the .curation zip container; both private, as
# no public header of doc names their types.
cs_add_module(NAME doc DEPS core PRIVATE_EXTERNAL nlohmann_json::nlohmann_json miniz::miniz)
