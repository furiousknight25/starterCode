include(FetchContent)

FetchContent_Declare(
  godot-cpp
  GIT_REPOSITORY https://github.com/godotengine/godot-cpp.git
  GIT_TAG        e83fd0904c13356ed1d4c3d09f8bb9132bdc6b77 # godot-4.5-stable
  GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(godot-cpp)

set(GODOT_PROJECT_DIR "${CMAKE_SOURCE_DIR}/../Counter-Effects/new-game-project"
    CACHE PATH "Path to Godot project root")
set(GODOT_BRIDGE_OUTPUT_DIR "${GODOT_PROJECT_DIR}/bin"
    CACHE PATH "Output directory for compiled GDExtension library")

add_library(counter_effects_gl SHARED
  src/GLRenderBridge.cpp
)

target_include_directories(counter_effects_gl
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_definitions(counter_effects_gl
  PRIVATE
    STARTERCODE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)

target_link_libraries(counter_effects_gl
  PRIVATE
    godot::cpp
    renderlib
)

set_target_properties(counter_effects_gl PROPERTIES
  CXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON
  POSITION_INDEPENDENT_CODE ON
  OUTPUT_NAME "counter_effects_gl"
  LIBRARY_OUTPUT_DIRECTORY "${GODOT_BRIDGE_OUTPUT_DIR}"
  LIBRARY_OUTPUT_DIRECTORY_DEBUG "${GODOT_BRIDGE_OUTPUT_DIR}"
  LIBRARY_OUTPUT_DIRECTORY_RELEASE "${GODOT_BRIDGE_OUTPUT_DIR}"
  LIBRARY_OUTPUT_DIRECTORY_RELWITHDEBINFO "${GODOT_BRIDGE_OUTPUT_DIR}"
  LIBRARY_OUTPUT_DIRECTORY_MINSIZEREL "${GODOT_BRIDGE_OUTPUT_DIR}"
  RUNTIME_OUTPUT_DIRECTORY "${GODOT_BRIDGE_OUTPUT_DIR}"
  RUNTIME_OUTPUT_DIRECTORY_DEBUG "${GODOT_BRIDGE_OUTPUT_DIR}"
  RUNTIME_OUTPUT_DIRECTORY_RELEASE "${GODOT_BRIDGE_OUTPUT_DIR}"
  RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${GODOT_BRIDGE_OUTPUT_DIR}"
  RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${GODOT_BRIDGE_OUTPUT_DIR}"
)
