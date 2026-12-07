include_directories(${CMAKE_SOURCE_DIR}/src)

add_executable (glfwExample
  glfwExample.cpp 
  GLSL.cpp GLSL.h
)

target_link_libraries (glfwExample PRIVATE GLEW::GLEW)
target_link_libraries (glfwExample PRIVATE glfw)

if(APPLE)
    target_link_libraries(glfwExample PRIVATE
        "-framework OpenGL"
        "-framework Cocoa"
        "-framework IOKit"
        "-framework CoreVideo"
    )
else()
    target_link_libraries(glfwExample PRIVATE OpenGL::GL)
endif()

target_link_libraries (glfwExample PRIVATE PNG::PNG ZLIB::ZLIB)
target_link_libraries (glfwExample PRIVATE cs4212-util)

add_executable(subwayDebug
  subwayDebug.cpp
)
target_link_libraries(subwayDebug PRIVATE renderlib PNG::PNG ZLIB::ZLIB)
target_compile_definitions(subwayDebug
  PRIVATE
  STARTERCODE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
