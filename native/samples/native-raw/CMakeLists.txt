# SPDX-License-Identifier: MIT
# Sample native mod on the Native tier through the Gate (dev.32 round 3, G5a): bin/samples/native-raw/{native-raw.dll,
# native.json}. Install as a drop-in: <game>/kiln/native/native-raw/. A lab sample: it writes only memory it allocated.
add_library(kiln-native-raw SHARED mod.cpp)
target_include_directories(kiln-native-raw PRIVATE "${CMAKE_SOURCE_DIR}/core/abi")
set_target_properties(kiln-native-raw PROPERTIES OUTPUT_NAME native-raw RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/samples/native-raw")
configure_file(native.json "${CMAKE_BINARY_DIR}/bin/samples/native-raw/native.json" COPYONLY)
