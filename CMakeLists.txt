cmake_minimum_required(VERSION 3.19)
project(
        sts_lightspeed
        VERSION 0.1
        DESCRIPTION "High Performance, rng accurate implementation of Slay the Spire with tools for tree search and ml."
        LANGUAGES CXX)

file (GLOB_RECURSE sts_lightspeed_SOURCES CONFIGURE_DEPENDS "src/*.cpp")
file (GLOB_RECURSE sts_lightspeed_CORE_SOURCES CONFIGURE_DEPENDS
        "src/combat/*.cpp"
        "src/game/*.cpp")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_FLAGS  "-Wno-shift-count-overflow -O3")

add_subdirectory(json)
add_subdirectory(pybind11)

pybind11_add_module(slaythespire bindings/slaythespire.cpp bindings/bindings-util.cpp ${sts_lightspeed_SOURCES})
target_include_directories(slaythespire PUBLIC include)
target_include_directories(slaythespire PUBLIC json/single_include)
target_include_directories(slaythespire PUBLIC bindings)

pybind11_add_module(game_ai_rl_sts_bridge bindings/game_ai_rl_sts_bridge.cpp ${sts_lightspeed_CORE_SOURCES})
target_include_directories(game_ai_rl_sts_bridge PRIVATE include)
target_include_directories(game_ai_rl_sts_bridge PRIVATE json/single_include)
set_target_properties(game_ai_rl_sts_bridge PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)


add_executable(main apps/main.cpp ${sts_lightspeed_SOURCES})
target_link_directories(main PRIVATE json::nlohmann_json)
target_include_directories(main PUBLIC include)
target_include_directories(main PUBLIC json/include)

add_executable(test apps/test.cpp ${sts_lightspeed_SOURCES})
target_include_directories(test PUBLIC include)
target_link_directories(test PUBLIC json::nlohmann_json)
target_include_directories(test PUBLIC json/include)

add_executable(small-test apps/small-test.cpp bindings/bindings-util.cpp ${sts_lightspeed_SOURCES})
target_link_directories(small-test PRIVATE json::nlohmann_json)
target_include_directories(small-test PUBLIC include)
target_include_directories(small-test PUBLIC json/include)
target_include_directories(small-test PUBLIC bindings)

if(Python_EXECUTABLE)
    set(SAFE_BRIDGE_PYTHON "${Python_EXECUTABLE}")
elseif(PYTHON_EXECUTABLE)
    set(SAFE_BRIDGE_PYTHON "${PYTHON_EXECUTABLE}")
else()
    message(FATAL_ERROR "A Python interpreter is required for the safe bridge smoke test")
endif()

add_custom_target(game-ai-rl-safe-bridge-smoke
        COMMAND "${SAFE_BRIDGE_PYTHON}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/safe_bridge_smoke.py"
                "$<TARGET_FILE:game_ai_rl_sts_bridge>"
        DEPENDS game_ai_rl_sts_bridge
        VERBATIM)
