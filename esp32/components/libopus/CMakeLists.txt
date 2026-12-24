# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

# Opus for whatever selects CONFIG_MUSE_OPUS: xiph.org's BSD-3-Clause libopus
# 1.6.1, fetched at build time from the release archive and checked against its
# SHA-256 (opus_config.cmake), of which only the CELT encoder and decoder are
# compiled. mg_opus.c puts CELT-only packets over them, 16 kHz mono, and
# ogg_opus.c reads the packets of an .opus file.
include("${CMAKE_CURRENT_LIST_DIR}/opus_config.cmake")
if(CONFIG_MUSE_OPUS)
    set(srcs "mg_opus.c" "ogg_opus.c")
    # ESP-IDF's first pass over the components only collects their requirements: nothing to fetch then.
    if(NOT CMAKE_BUILD_EARLY_EXPANSION)
        mg_opus_fetch()
        foreach(f ${MG_OPUS_CELT_SOURCES})
            list(APPEND srcs "${MG_OPUS_DIR}/${f}")
        endforeach()
    endif()
    idf_component_register(
        SRCS ${srcs}
        INCLUDE_DIRS "include")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ${MG_OPUS_DEFS})
    target_include_directories(${COMPONENT_LIB} PRIVATE ${MG_OPUS_INCLUDES})
    # Upstream code as it ships, at -O2 like the other codecs.
    target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-unused-function -Wno-unused-variable
                           -Wno-maybe-uninitialized)
else()
    idf_component_register(INCLUDE_DIRS "include")
endif()
