include(FetchContent)

FetchContent_Declare(
  stb
  GIT_REPOSITORY https://github.com/nothings/stb.git
  GIT_TAG        6b5799bae8a1fe3792691ef4b72ae26434c3e799
)
FetchContent_MakeAvailable(stb)

add_library(renderlib INTERFACE)

target_include_directories(renderlib
  INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${stb_SOURCE_DIR}
)

target_link_libraries(renderlib
  INTERFACE
    GLEW::GLEW
    glfw
    glm::glm
    nlohmann_json::nlohmann_json
    cs4212-util
)

if(APPLE)
  target_link_libraries(renderlib INTERFACE
    "-framework OpenGL"
    "-framework Cocoa"
    "-framework IOKit"
    "-framework CoreVideo"
  )
else()
  target_link_libraries(renderlib INTERFACE OpenGL::GL)
endif()

target_compile_definitions(renderlib
  INTERFACE
    RENDERLIB_DEFAULT_SHADER_DIR="${CMAKE_CURRENT_SOURCE_DIR}/shaders"
)

if(WIN32)
  target_compile_definitions(renderlib
    INTERFACE
      NOMINMAX
      WIN32_LEAN_AND_MEAN
  )
endif()
