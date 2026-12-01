#include <cstdlib>
#include <iostream>
#include <vector>
#include <array>
#include <cmath>
#include <filesystem>
#include <string>

#include <GL/glew.h>
#include <GLFW/glfw3.h>

#define GLM_FORCE_RADIANS
#include "glm/glm.hpp"
#include "glm/gtc/matrix_transform.hpp"
#include "glm/gtc/type_ptr.hpp"

#include "model_obj.h"
#include "GLSL.h"

#include "png++/png.hpp"

namespace fs = std::filesystem;

namespace {

std::string resolveAssetPath(const std::string& path)
{
    if (path.empty() || fs::exists(path)) {
        return path;
    }

    const std::array<std::string, 6> prefixes = {
        "OpenGL/",
        "examples/scenes/scenes_B/images/",
        "../",
        "../OpenGL/",
        "../../",
        "../../OpenGL/"
    };

    for (const auto& prefix : prefixes) {
        std::string candidate = prefix + path;
        if (fs::exists(candidate)) {
            return candidate;
        }
    }
    return path;
}

void appendVertex(std::vector<float>& buffer,
                  const glm::vec3& pos,
                  const glm::vec3& normal,
                  const glm::vec2& uv)
{
    // Position (location = 0)
    buffer.push_back(pos.x);
    buffer.push_back(pos.y);
    buffer.push_back(pos.z);

    // Normal (location = 1)
    buffer.push_back(normal.x);
    buffer.push_back(normal.y);
    buffer.push_back(normal.z);

    // Texture coordinate (location = 2)
    buffer.push_back(uv.x);
    buffer.push_back(uv.y);
}

void appendQuad(std::vector<float>& buffer,
                const glm::vec3& bl,
                const glm::vec3& br,
                const glm::vec3& tr,
                const glm::vec3& tl,
                const glm::vec3& normal,
                const glm::vec2& uvMin,
                const glm::vec2& uvMax)
{
    glm::vec2 uvBL(uvMin.x, uvMin.y);
    glm::vec2 uvBR(uvMax.x, uvMin.y);
    glm::vec2 uvTR(uvMax.x, uvMax.y);
    glm::vec2 uvTL(uvMin.x, uvMax.y);

    // Triangle 1: bl -> br -> tr (CCW front-facing)
    appendVertex(buffer, bl, normal, uvBL);
    appendVertex(buffer, br, normal, uvBR);
    appendVertex(buffer, tr, normal, uvTR);

    // Triangle 2: bl -> tr -> tl (CCW front-facing)
    appendVertex(buffer, bl, normal, uvBL);
    appendVertex(buffer, tr, normal, uvTR);
    appendVertex(buffer, tl, normal, uvTL);
}

// Build a triangulated UV sphere (no antimeridian seam wrap artifacts)
// with Position (vec3), Normal (vec3), and TexCoord (vec2).
std::vector<float> buildUVSphereBuffer(float radius, int stacks, int slices)
{
    constexpr float kPi = 3.14159265358979323846f;
    std::vector<float> buffer;
    buffer.reserve(static_cast<size_t>(stacks) * static_cast<size_t>(slices) * 6 * 8);

    auto sphereVertex = [radius, kPi](float u, float v) -> std::pair<glm::vec3, glm::vec3> {
        float lat = -0.5f * kPi + v * kPi;           // -pi/2 (South Pole) to +pi/2 (North Pole)
        float lon = (u - 0.5f) * 2.0f * kPi;         // -pi to +pi (u=0.5 faces +Z)
        float cosLat = std::cos(lat);
        glm::vec3 unitNormal(
            cosLat * std::sin(lon),
            std::sin(lat),
            cosLat * std::cos(lon)
        );
        return {unitNormal * radius, unitNormal};
    };

    for (int i = 0; i < stacks; ++i) {
        float v0 = static_cast<float>(i) / static_cast<float>(stacks);
        float v1 = static_cast<float>(i + 1) / static_cast<float>(stacks);

        for (int j = 0; j < slices; ++j) {
            float u0 = static_cast<float>(j) / static_cast<float>(slices);
            float u1 = static_cast<float>(j + 1) / static_cast<float>(slices);

            auto [p00, n00] = sphereVertex(u0, v0);
            auto [p10, n10] = sphereVertex(u1, v0);
            auto [p11, n11] = sphereVertex(u1, v1);
            auto [p01, n01] = sphereVertex(u0, v1);

            if (i > 0) {
                appendVertex(buffer, p00, n00, glm::vec2(u0, v0));
                appendVertex(buffer, p10, n10, glm::vec2(u1, v0));
                appendVertex(buffer, p11, n11, glm::vec2(u1, v1));
            }
            if (i < stacks - 1) {
                appendVertex(buffer, p00, n00, glm::vec2(u0, v0));
                appendVertex(buffer, p11, n11, glm::vec2(u1, v1));
                appendVertex(buffer, p01, n01, glm::vec2(u0, v1));
            }
        }
    }

    return buffer;
}

// Build a box (6 square faces in a single VBO) where each face samples a different
// quadrant of a texture atlas.
std::vector<float> buildTextureAtlasBoxBuffer(float halfSize)
{
    std::vector<float> buffer;
    buffer.reserve(6 * 6 * 8);

    const float s = halfSize;

    // Front (+Z): Top-Left quadrant [0.0, 0.5] x [0.5, 1.0]
    appendQuad(buffer,
               glm::vec3(-s, -s, s), glm::vec3(s, -s, s),
               glm::vec3(s, s, s), glm::vec3(-s, s, s),
               glm::vec3(0.0f, 0.0f, 1.0f),
               glm::vec2(0.0f, 0.5f), glm::vec2(0.5f, 1.0f));

    // Right (+X): Top-Right quadrant [0.5, 1.0] x [0.5, 1.0]
    appendQuad(buffer,
               glm::vec3(s, -s, s), glm::vec3(s, -s, -s),
               glm::vec3(s, s, -s), glm::vec3(s, s, s),
               glm::vec3(1.0f, 0.0f, 0.0f),
               glm::vec2(0.5f, 0.5f), glm::vec2(1.0f, 1.0f));

    // Top (+Y): Bottom-Left quadrant [0.0, 0.5] x [0.0, 0.5]
    appendQuad(buffer,
               glm::vec3(-s, s, s), glm::vec3(s, s, s),
               glm::vec3(s, s, -s), glm::vec3(-s, s, -s),
               glm::vec3(0.0f, 1.0f, 0.0f),
               glm::vec2(0.0f, 0.0f), glm::vec2(0.5f, 0.5f));

    // Left (-X): Bottom-Right quadrant [0.5, 1.0] x [0.0, 0.5]
    appendQuad(buffer,
               glm::vec3(-s, -s, -s), glm::vec3(-s, -s, s),
               glm::vec3(-s, s, s), glm::vec3(-s, s, -s),
               glm::vec3(-1.0f, 0.0f, 0.0f),
               glm::vec2(0.5f, 0.0f), glm::vec2(1.0f, 0.5f));

    // Back (-Z): Bottom-Left quadrant [0.0, 0.5] x [0.0, 0.5]
    appendQuad(buffer,
               glm::vec3(s, -s, -s), glm::vec3(-s, -s, -s),
               glm::vec3(-s, s, -s), glm::vec3(s, s, -s),
               glm::vec3(0.0f, 0.0f, -1.0f),
               glm::vec2(0.0f, 0.0f), glm::vec2(0.5f, 0.5f));

    // Bottom (-Y): Top-Right quadrant [0.5, 1.0] x [0.5, 1.0]
    appendQuad(buffer,
               glm::vec3(-s, -s, -s), glm::vec3(s, -s, -s),
               glm::vec3(s, -s, s), glm::vec3(-s, -s, s),
               glm::vec3(0.0f, -1.0f, 0.0f),
               glm::vec2(0.5f, 0.5f), glm::vec2(1.0f, 1.0f));

    return buffer;
}

GLsizei setupTexturedMeshVAO(GLuint& vao, GLuint& vbo, const std::vector<float>& buffer)
{
    constexpr GLsizei floatsPerVertex = 8; // 3 pos + 3 normal + 2 texCoord
    constexpr GLsizei strideBytes = floatsPerVertex * static_cast<GLsizei>(sizeof(GLfloat));

    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);

    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, buffer.size() * sizeof(float), buffer.data(), GL_STATIC_DRAW);

    // Attribute 0 = Position (vec3)
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, strideBytes, reinterpret_cast<void*>(0));

    // Attribute 1 = Normal (vec3)
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, strideBytes,
                          reinterpret_cast<void*>(3 * sizeof(GLfloat)));

    // Attribute 2 = Texture Coordinates (vec2)
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, strideBytes,
                          reinterpret_cast<void*>(6 * sizeof(GLfloat)));

    glBindVertexArray(0);

    return static_cast<GLsizei>(buffer.size() / floatsPerVertex);
}

GLuint loadTextureFromPNG(const std::string& requestedFilename, GLint filterMode = GL_LINEAR)
{
    std::string texFilename = resolveAssetPath(requestedFilename);
    if (!fs::exists(texFilename)) {
        std::cerr << "Warning: Texture file not found: " << requestedFilename << std::endl;
        return 0;
    }

    std::cout << "Reading texture map data from file: " << texFilename << std::endl;
    png::image<png::rgb_pixel> texPNGImage;
    texPNGImage.read(texFilename);

    int pngWidth = static_cast<int>(texPNGImage.get_width());
    int pngHeight = static_cast<int>(texPNGImage.get_height());

    std::vector<float> texData(static_cast<size_t>(pngHeight) * static_cast<size_t>(pngWidth) * 3);

    // PNG files store row 0 at the top, while OpenGL textures place v=0 at the bottom.
    // Reading rows in reverse (pngHeight - row - 1) flips the image vertically so (u=0, v=0)
    // maps to the bottom-left corner of the image.
    size_t idx = 0;
    for (int row = 0; row < pngHeight; ++row) {
        for (int col = 0; col < pngWidth; ++col) {
            png::rgb_pixel pixel = texPNGImage[pngHeight - row - 1][col];
            texData[idx++] = pixel.red / 255.0f;
            texData[idx++] = pixel.green / 255.0f;
            texData[idx++] = pixel.blue / 255.0f;
        }
    }

    GLuint texID = 0;
    glGenTextures(1, &texID);
    glBindTexture(GL_TEXTURE_2D, texID);

    // WRAP_S / WRAP_T control u/v wrapping outside [0, 1]; MAG / MIN_FILTER control sampling when
    // texels are larger (magnified) or smaller (minified) than screen pixels.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filterMode);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filterMode);

    // Allocates GPU texture memory (level 0, internal format GL_RGB) and uploads texData.
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, pngWidth, pngHeight, 0, GL_RGB, GL_FLOAT, texData.data());
    glBindTexture(GL_TEXTURE_2D, 0);

    return texID;
}

void saveScreenshotPNG(const std::string& outPath, int width, int height)
{
    std::vector<unsigned char> pixels(static_cast<size_t>(width) * static_cast<size_t>(height) * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());

    png::image<png::rgb_pixel> img(static_cast<png::uint_32>(width), static_cast<png::uint_32>(height));
    for (int row = 0; row < height; ++row) {
        for (int col = 0; col < width; ++col) {
            size_t srcIdx = (static_cast<size_t>(height - row - 1) * static_cast<size_t>(width) +
                             static_cast<size_t>(col)) * 3;
            img[row][col] = png::rgb_pixel(pixels[srcIdx], pixels[srcIdx + 1], pixels[srcIdx + 2]);
        }
    }
    img.write(outPath);
    std::cout << "Saved screenshot: " << outPath << std::endl;
}

} // namespace

int main(int argc, char* argv[])
{
    std::string objFilename = "issac.obj";
    int initialMesh = 2;       // Default to Step 4: Textured Quad with Blinn-Phong
    int initialShader = 2;     // Default to Blinn-Phong
    int initialTexIdx = -1;    // -1 means per-mesh default
    float initialAngle = 0.0f;
    bool hasCustomAngle = false;
    std::string screenshotPath;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--mesh" && i + 1 < argc) {
            initialMesh = std::stoi(argv[++i]);
        } else if (arg == "--shader" && i + 1 < argc) {
            initialShader = std::stoi(argv[++i]);
        } else if (arg == "--tex" && i + 1 < argc) {
            initialTexIdx = std::stoi(argv[++i]);
        } else if (arg == "--angle" && i + 1 < argc) {
            initialAngle = std::stof(argv[++i]);
            hasCustomAngle = true;
        } else if (arg == "--screenshot" && i + 1 < argc) {
            screenshotPath = argv[++i];
        } else if (!arg.empty() && arg[0] != '-') {
            objFilename = arg;
        }
    }

    /* Initialize GLFW */
    if (!glfwInit()) {
        std::cerr << "Failed to initialize GLFW" << std::endl;
        exit(-1);
    }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
    if (!screenshotPath.empty()) {
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    }

    /* Create window */
    int winWidth = 1000;
    float aspectRatio = 1.0f;
    int winHeight = static_cast<int>(winWidth / aspectRatio);

    GLFWwindow* window = glfwCreateWindow(winWidth, winHeight, "GLSL Texture Mapping - Lab", NULL, NULL);
    if (!window) {
        std::cerr << "GLFW did not create a window!" << std::endl;
        glfwTerminate();
        return -1;
    }

    glfwMakeContextCurrent(window);

    glewExperimental = GL_TRUE;
    GLenum err = glewInit();
    if (err != GLEW_OK) {
        std::cerr << "GLEW Error! glewInit failed, exiting." << std::endl;
        exit(EXIT_FAILURE);
    }

    const GLubyte* renderer = glGetString(GL_RENDERER);
    const GLubyte* version = glGetString(GL_VERSION);
    std::cout << "Renderer: " << renderer << std::endl;
    std::cout << "OpenGL version supported: " << version << std::endl;

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glClearColor(0.1f, 0.1f, 0.15f, 1.0f);

    int fb_width, fb_height;
    glfwGetFramebufferSize(window, &fb_width, &fb_height);
    glViewport(0, 0, fb_width, fb_height);

    // Step 1: Load textures onto GPU
    GLuint mapTexID = loadTextureFromPNG("OpenGL/map.png", GL_LINEAR);
    GLuint calibTexID = loadTextureFromPNG("examples/scenes/scenes_B/images/textureMapCalibration.png", GL_LINEAR);
    GLuint gridTexID = loadTextureFromPNG("examples/scenes/scenes_B/images/textureCalibrationNumberGrid.png", GL_LINEAR);
    GLuint earthDiffuseTexID = loadTextureFromPNG("OpenGL/earth_daymap_2k.png", GL_LINEAR);
    GLuint earthSpecTexID = loadTextureFromPNG("OpenGL/earth_specular_map_2k.png", GL_LINEAR);

    struct TextureChoice {
        GLuint id;
        const char* name;
    };
    std::vector<TextureChoice> singleTextures;
    if (mapTexID) singleTextures.push_back({mapTexID, "OpenGL/map.png"});
    if (calibTexID) singleTextures.push_back({calibTexID, "textureMapCalibration.png"});
    if (gridTexID) singleTextures.push_back({gridTexID, "textureCalibrationNumberGrid.png"});

    // Step 2: Build VBOs and VAOs with Position (vec3), Normal (vec3), and TexCoord (vec2)
    // Mesh 0: Single Triangle
    std::vector<float> triangleBuffer = {
        //  x,     y,     z,     nx,    ny,    nz,     u,     v
        -2.0f, -2.0f,  0.0f,   0.0f,  0.0f,  1.0f,   0.0f,  0.0f,
         2.0f, -2.0f,  0.0f,   0.0f,  0.0f,  1.0f,   1.0f,  0.0f,
         0.0f,  2.0f,  0.0f,   0.0f,  0.0f,  1.0f,   0.5f,  1.0f
    };
    GLuint m_triangleVAO = 0, m_triangleVBO = 0;
    setupTexturedMeshVAO(m_triangleVAO, m_triangleVBO, triangleBuffer);

    // Mesh 2 (Step 4): Single Textured Quad / Plane
    std::vector<float> quadBuffer;
    appendQuad(quadBuffer,
               glm::vec3(-2.0f, -2.0f, 0.0f),
               glm::vec3( 2.0f, -2.0f, 0.0f),
               glm::vec3( 2.0f,  2.0f, 0.0f),
               glm::vec3(-2.0f,  2.0f, 0.0f),
               glm::vec3(0.0f, 0.0f, 1.0f),
               glm::vec2(0.0f, 0.0f),
               glm::vec2(1.0f, 1.0f));
    GLuint m_quadVAO = 0, m_quadVBO = 0;
    GLsizei quadVertexCount = setupTexturedMeshVAO(m_quadVAO, m_quadVBO, quadBuffer);

    // Mesh 3 (Step 5): Texture Atlas Box (6 square faces in a single VBO, distinct quadrants)
    std::vector<float> atlasBoxBuffer = buildTextureAtlasBoxBuffer(1.35f);
    GLuint m_atlasBoxVAO = 0, m_atlasBoxVBO = 0;
    GLsizei atlasBoxVertexCount = setupTexturedMeshVAO(m_atlasBoxVAO, m_atlasBoxVBO, atlasBoxBuffer);

    // Mesh 4 (Bonus): Triangulated UV Sphere for Earth Diffuse + Specular Maps
    std::vector<float> sphereBuffer = buildUVSphereBuffer(1.75f, 48, 96);
    GLuint m_sphereVAO = 0, m_sphereVBO = 0;
    GLsizei sphereVertexCount = setupTexturedMeshVAO(m_sphereVAO, m_sphereVBO, sphereBuffer);

    // Mesh 5: Optional OBJ Model (includes texCoords from ModelOBJ)
    std::string resolvedObjPath = resolveAssetPath(objFilename);
    ModelOBJ objModel;
    bool hasObj = objModel.import(resolvedObjPath.c_str(), true);
    GLuint m_objVAO = 0, m_objVBO = 0;
    GLsizei objVertexCount = 0;

    if (hasObj) {
        objModel.normalize(2.5f, true);

        const ModelOBJ::Vertex* verts = objModel.getVertexBuffer();
        const int* indices = objModel.getIndexBuffer();
        int numIndices = objModel.getNumberOfIndices();
        bool objHasTexCoords = objModel.hasTextureCoords();

        std::vector<float> objBuffer;
        objBuffer.reserve(static_cast<size_t>(numIndices) * 8);

        for (int i = 0; i < numIndices; ++i) {
            const ModelOBJ::Vertex& v = verts[indices[i]];
            appendVertex(objBuffer,
                         glm::vec3(v.position[0], v.position[1], v.position[2]),
                         glm::vec3(v.normal[0], v.normal[1], v.normal[2]),
                         objHasTexCoords ? glm::vec2(v.texCoord[0], v.texCoord[1]) : glm::vec2(0.0f, 0.0f));
        }

        objVertexCount = setupTexturedMeshVAO(m_objVAO, m_objVBO, objBuffer);
        std::cout << "Loaded OBJ model: " << resolvedObjPath
                  << " (" << objModel.getNumberOfTriangles() << " triangles)" << std::endl;
    } else {
        std::cout << "Note: Could not open " << objFilename << ", OBJ mesh option will be skipped." << std::endl;
    }

    // Step 3: Compile Shaders
    std::string vertPath = resolveAssetPath("OpenGL/VertexShaderWithMatrix.glsl");
    std::string lambFragPath = resolveAssetPath("OpenGL/Lambertian.glsl");
    std::string blinnFragPath = resolveAssetPath("OpenGL/BlinnPhong.glsl");
    std::string normalFragPath = resolveAssetPath("OpenGL/NormalShader.glsl");

    sivelab::GLSLObject lambertShader;
    lambertShader.addShader(vertPath, sivelab::GLSLObject::ShaderType::VERTEX_SHADER);
    lambertShader.addShader(lambFragPath, sivelab::GLSLObject::ShaderType::FRAGMENT_SHADER);
    lambertShader.createProgram();

    sivelab::GLSLObject blinnShader;
    blinnShader.addShader(vertPath, sivelab::GLSLObject::ShaderType::VERTEX_SHADER);
    blinnShader.addShader(blinnFragPath, sivelab::GLSLObject::ShaderType::FRAGMENT_SHADER);
    blinnShader.createProgram();

    sivelab::GLSLObject normalShader;
    normalShader.addShader(vertPath, sivelab::GLSLObject::ShaderType::VERTEX_SHADER);
    normalShader.addShader(normalFragPath, sivelab::GLSLObject::ShaderType::FRAGMENT_SHADER);
    normalShader.createProgram();

    sivelab::GLSLObject* siveShader = &blinnShader;
    if (initialShader == 1) siveShader = &lambertShader;
    else if (initialShader == 3) siveShader = &normalShader;

    glm::vec3 m_pos(0.0f, 0.0f, 6.0f);
    glm::vec3 m_U(1.0f, 0.0f, 0.0f);
    glm::vec3 m_V(0.0f, 1.0f, 0.0f);
    glm::vec3 m_W(0.0f, 0.0f, 1.0f);

    int totalMeshes = hasObj ? 6 : 5;
    int currentMesh = std::max(0, std::min(initialMesh, totalMeshes - 1));
    int activeTexIndex = (initialTexIdx >= 0 && !singleTextures.empty())
                             ? (initialTexIdx % static_cast<int>(singleTextures.size()))
                             : -1; // -1 = mesh default
    bool texturesEnabled = true;
    bool usePerspective = true;

    double startFrameTime = glfwGetTime();
    double timeDiff = 0.0;
    float rotationAngle = hasCustomAngle ? initialAngle : 0.0f;

    std::cout << "Controls:" << std::endl;
    std::cout << "  1: Switch to Lambertian Shader" << std::endl;
    std::cout << "  2: Switch to Blinn-Phong Shader" << std::endl;
    std::cout << "  3: Switch to Normal Shader" << std::endl;
    std::cout << "  M: Toggle Mesh (Single Triangle -> Two Triangles -> Textured Quad [Step 4] -> Atlas Box [Step 5] -> Earth Sphere [Bonus]"
              << (hasObj ? " -> OBJ Model)" : ")") << std::endl;
    std::cout << "  X: Cycle single texture (map.png / textureMapCalibration.png / textureCalibrationNumberGrid.png)" << std::endl;
    std::cout << "  T: Toggle texturing on/off" << std::endl;
    std::cout << "  P: Toggle Perspective / Orthographic projection" << std::endl;
    std::cout << "  C: Save PNG screenshot of current view" << std::endl;
    std::cout << "  W/A/S/D: Move camera" << std::endl;
    std::cout << "  ESC: Exit" << std::endl;

    bool mKeyPrev = false;
    bool pKeyPrev = false;
    bool xKeyPrev = false;
    bool tKeyPrev = false;
    bool cKeyPrev = false;
    int screenshotCounter = 0;

    while (!glfwWindowShouldClose(window))
    {
        double endFrameTime = glfwGetTime();
        timeDiff = endFrameTime - startFrameTime;
        startFrameTime = endFrameTime;

        if (screenshotPath.empty() && !hasCustomAngle) {
            rotationAngle += static_cast<float>(timeDiff) * 25.0f;
        }

        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        siveShader->activate();

        glm::mat4 M_proj;
        if (usePerspective) {
            M_proj = glm::perspective(glm::radians(60.0f), aspectRatio, 0.1f, 100.0f);
        } else {
            float halfW = 4.0f;
            float halfH = halfW / aspectRatio;
            M_proj = glm::ortho(-halfW, halfW, -halfH, halfH, 0.1f, 100.0f);
        }

        glm::mat4 M_view = glm::lookAt(m_pos, m_pos - m_W, m_V);

        glm::vec4 lightPosWorld = glm::vec4(1.0f, 2.5f, 6.0f, 1.0f);
        glm::vec4 eyePosWorld = glm::vec4(m_pos, 1.0f);

        GLint projMatrixID = siveShader->createUniform("projMatrix");
        GLint modelMatrixID = siveShader->createUniform("modelMatrix");
        GLint normalMatrixID = siveShader->createUniform("normalMatrix");
        GLint viewMatrixID = siveShader->createUniform("viewMatrix");
        GLint lightPosWorldID = siveShader->createUniform("lightPosWorld");
        GLint eyePosWorldID = siveShader->createUniform("eyePosWorld");
        GLint diffuseComponentID = siveShader->createUniform("diffuseComponent");
        GLint diffuseColorID = siveShader->createUniform("diffuseColor");
        GLint specularColorID = siveShader->createUniform("specularColor");
        GLint specularExponentID = siveShader->createUniform("specularExponent");
        GLint diffuseTextureID = siveShader->createUniform("diffuseTexture");
        GLint specularTextureID = siveShader->createUniform("specularTexture");
        GLint useDiffuseTextureID = siveShader->createUniform("useDiffuseTexture");
        GLint useSpecularTextureID = siveShader->createUniform("useSpecularTexture");

        glUniformMatrix4fv(projMatrixID, 1, GL_FALSE, glm::value_ptr(M_proj));
        glUniformMatrix4fv(viewMatrixID, 1, GL_FALSE, glm::value_ptr(M_view));
        glUniform4fv(lightPosWorldID, 1, glm::value_ptr(lightPosWorld));
        glUniform4fv(eyePosWorldID, 1, glm::value_ptr(eyePosWorld));

        glUniform3f(specularColorID, 1.0f, 1.0f, 1.0f);
        glUniform1f(specularExponentID, 32.0f);
        glUniform1i(useDiffuseTextureID, 0);
        glUniform1i(useSpecularTextureID, 0);

        auto selectSingleTexture = [&](GLuint defaultID) -> GLuint {
            if (activeTexIndex >= 0 && activeTexIndex < static_cast<int>(singleTextures.size())) {
                return singleTextures[activeTexIndex].id;
            }
            if (defaultID != 0) {
                return defaultID;
            }
            return singleTextures.empty() ? 0 : singleTextures[0].id;
        };

        auto bindDiffuseTex = [&](GLuint texID) {
            if (texturesEnabled && texID != 0) {
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, texID);
                glUniform1i(diffuseTextureID, 0);
                glUniform1i(useDiffuseTextureID, 1);
            } else {
                glUniform1i(useDiffuseTextureID, 0);
            }
        };

        if (currentMesh == 0) {
            // Mesh 0: Single Textured Triangle
            glm::mat4 model = glm::mat4(1.0f);
            glm::mat4 normalMat = glm::transpose(glm::inverse(model));

            glUniformMatrix4fv(modelMatrixID, 1, GL_FALSE, glm::value_ptr(model));
            glUniformMatrix4fv(normalMatrixID, 1, GL_FALSE, glm::value_ptr(normalMat));
            glUniform3f(diffuseComponentID, 0.9f, 0.5f, 0.2f);
            glUniform3f(diffuseColorID, 0.9f, 0.5f, 0.2f);
            bindDiffuseTex(selectSingleTexture(mapTexID));

            glBindVertexArray(m_triangleVAO);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glBindVertexArray(0);

        } else if (currentMesh == 1) {
            // Mesh 1: Two Untextured Triangles (previous lab demo)
            glm::mat4 model1 = glm::translate(glm::mat4(1.0f), glm::vec3(-2.0f, 0.5f, 0.0f));
            model1 = glm::scale(model1, glm::vec3(0.7f));
            glm::mat4 normMat1 = glm::transpose(glm::inverse(model1));

            glUniformMatrix4fv(modelMatrixID, 1, GL_FALSE, glm::value_ptr(model1));
            glUniformMatrix4fv(normalMatrixID, 1, GL_FALSE, glm::value_ptr(normMat1));
            glUniform3f(diffuseComponentID, 0.1f, 0.4f, 0.9f);
            glUniform3f(diffuseColorID, 0.1f, 0.4f, 0.9f);

            glBindVertexArray(m_triangleVAO);
            glDrawArrays(GL_TRIANGLES, 0, 3);

            glm::mat4 model2 = glm::translate(glm::mat4(1.0f), glm::vec3(2.0f, -0.5f, 0.0f));
            model2 = glm::scale(model2, glm::vec3(0.7f));
            glm::mat4 normMat2 = glm::transpose(glm::inverse(model2));

            glUniformMatrix4fv(modelMatrixID, 1, GL_FALSE, glm::value_ptr(model2));
            glUniformMatrix4fv(normalMatrixID, 1, GL_FALSE, glm::value_ptr(normMat2));
            glUniform3f(diffuseComponentID, 0.9f, 0.2f, 0.2f);
            glUniform3f(diffuseColorID, 0.9f, 0.2f, 0.2f);

            glDrawArrays(GL_TRIANGLES, 0, 3);
            glBindVertexArray(0);

        } else if (currentMesh == 2) {
            // Mesh 2 (Step 4): Single Textured Quad with Blinn-Phong
            glm::mat4 model = glm::rotate(glm::mat4(1.0f),
                                          glm::radians(15.0f * std::sin(glm::radians(rotationAngle))),
                                          glm::vec3(0.0f, 1.0f, 0.0f));
            glm::mat4 normalMat = glm::transpose(glm::inverse(model));

            glUniformMatrix4fv(modelMatrixID, 1, GL_FALSE, glm::value_ptr(model));
            glUniformMatrix4fv(normalMatrixID, 1, GL_FALSE, glm::value_ptr(normalMat));
            glUniform3f(diffuseComponentID, 0.9f, 0.5f, 0.2f);
            glUniform3f(diffuseColorID, 0.9f, 0.5f, 0.2f);
            bindDiffuseTex(selectSingleTexture(mapTexID));

            glBindVertexArray(m_quadVAO);
            glDrawArrays(GL_TRIANGLES, 0, quadVertexCount);
            glBindVertexArray(0);

        } else if (currentMesh == 3) {
            // Mesh 3 (Step 5): Texture Atlas Box (multiple square faces in one VBO, distinct quadrants)
            glm::mat4 model = glm::rotate(glm::mat4(1.0f), glm::radians(22.0f), glm::vec3(1.0f, 0.0f, 0.0f));
            model = glm::rotate(model, glm::radians(-28.0f + rotationAngle), glm::vec3(0.0f, 1.0f, 0.0f));
            glm::mat4 normalMat = glm::transpose(glm::inverse(model));

            glUniformMatrix4fv(modelMatrixID, 1, GL_FALSE, glm::value_ptr(model));
            glUniformMatrix4fv(normalMatrixID, 1, GL_FALSE, glm::value_ptr(normalMat));
            glUniform3f(diffuseComponentID, 0.9f, 0.5f, 0.2f);
            glUniform3f(diffuseColorID, 0.9f, 0.5f, 0.2f);
            bindDiffuseTex(selectSingleTexture(gridTexID ? gridTexID : mapTexID));

            glBindVertexArray(m_atlasBoxVAO);
            glDrawArrays(GL_TRIANGLES, 0, atlasBoxVertexCount);
            glBindVertexArray(0);

        } else if (currentMesh == 4) {
            // Mesh 4 (Bonus): Triangulated Earth Sphere with Diffuse (GL_TEXTURE0) + Specular (GL_TEXTURE1) Maps
            glm::mat4 model = glm::rotate(glm::mat4(1.0f), glm::radians(15.0f), glm::vec3(1.0f, 0.0f, 0.0f));
            model = glm::rotate(model, glm::radians(rotationAngle), glm::vec3(0.0f, 1.0f, 0.0f));
            glm::mat4 normalMat = glm::transpose(glm::inverse(model));

            glUniformMatrix4fv(modelMatrixID, 1, GL_FALSE, glm::value_ptr(model));
            glUniformMatrix4fv(normalMatrixID, 1, GL_FALSE, glm::value_ptr(normalMat));
            glUniform3f(diffuseComponentID, 0.2f, 0.5f, 0.8f);
            glUniform3f(diffuseColorID, 0.2f, 0.5f, 0.8f);
            glUniform1f(specularExponentID, 24.0f);

            bindDiffuseTex(earthDiffuseTexID ? earthDiffuseTexID : selectSingleTexture(mapTexID));
            if (texturesEnabled && earthSpecTexID != 0) {
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, earthSpecTexID);
                glUniform1i(specularTextureID, 1);
                glUniform1i(useSpecularTextureID, 1);
            }

            glBindVertexArray(m_sphereVAO);
            glDrawArrays(GL_TRIANGLES, 0, sphereVertexCount);
            glBindVertexArray(0);

        } else if (currentMesh == 5 && hasObj) {
            // Mesh 5: OBJ Model
            glm::mat4 model = glm::rotate(glm::mat4(1.0f), glm::radians(rotationAngle), glm::vec3(0.0f, 1.0f, 0.0f));
            glm::mat4 normalMat = glm::transpose(glm::inverse(model));

            glUniformMatrix4fv(modelMatrixID, 1, GL_FALSE, glm::value_ptr(model));
            glUniformMatrix4fv(normalMatrixID, 1, GL_FALSE, glm::value_ptr(normalMat));
            glUniform3f(diffuseComponentID, 0.8f, 0.7f, 0.6f);
            glUniform3f(diffuseColorID, 0.8f, 0.7f, 0.6f);

            glBindVertexArray(m_objVAO);
            glDrawArrays(GL_TRIANGLES, 0, objVertexCount);
            glBindVertexArray(0);
        }

        siveShader->deactivate();

        if (!screenshotPath.empty()) {
            glFinish();
            saveScreenshotPNG(screenshotPath, fb_width, fb_height);
            break;
        }

        glfwSwapBuffers(window);
        glfwPollEvents();

        // Camera movement controls
        float moveRate = 3.0f * static_cast<float>(timeDiff);
        if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) m_pos -= m_W * moveRate;
        if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS) m_pos += m_W * moveRate;
        if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS) m_pos -= m_U * moveRate;
        if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS) m_pos += m_U * moveRate;

        // Shader switches: 1, 2, 3
        if (glfwGetKey(window, GLFW_KEY_1) == GLFW_PRESS) {
            siveShader = &lambertShader;
            std::cout << "Shader: Lambertian" << std::endl;
        }
        if (glfwGetKey(window, GLFW_KEY_2) == GLFW_PRESS) {
            siveShader = &blinnShader;
            std::cout << "Shader: Blinn-Phong" << std::endl;
        }
        if (glfwGetKey(window, GLFW_KEY_3) == GLFW_PRESS) {
            siveShader = &normalShader;
            std::cout << "Shader: Normal" << std::endl;
        }

        // Toggle Mesh with 'M'
        bool mKeyPressed = (glfwGetKey(window, GLFW_KEY_M) == GLFW_PRESS);
        if (mKeyPressed && !mKeyPrev) {
            currentMesh = (currentMesh + 1) % totalMeshes;
            if (currentMesh == 0) std::cout << "Mesh: Single Triangle (Textured)" << std::endl;
            if (currentMesh == 1) std::cout << "Mesh: Two Triangles (Untextured)" << std::endl;
            if (currentMesh == 2) std::cout << "Mesh: Textured Quad (Step 4)" << std::endl;
            if (currentMesh == 3) std::cout << "Mesh: Texture Atlas Box (Step 5)" << std::endl;
            if (currentMesh == 4) std::cout << "Mesh: Earth Sphere (Bonus Diffuse + Specular)" << std::endl;
            if (currentMesh == 5) std::cout << "Mesh: OBJ Model" << std::endl;
        }
        mKeyPrev = mKeyPressed;

        // Cycle single texture with 'X'
        bool xKeyPressed = (glfwGetKey(window, GLFW_KEY_X) == GLFW_PRESS);
        if (xKeyPressed && !xKeyPrev && !singleTextures.empty()) {
            activeTexIndex = (activeTexIndex + 1) % static_cast<int>(singleTextures.size());
            std::cout << "Texture: " << singleTextures[activeTexIndex].name << std::endl;
        }
        xKeyPrev = xKeyPressed;

        // Toggle texturing with 'T'
        bool tKeyPressed = (glfwGetKey(window, GLFW_KEY_T) == GLFW_PRESS);
        if (tKeyPressed && !tKeyPrev) {
            texturesEnabled = !texturesEnabled;
            std::cout << "Textures: " << (texturesEnabled ? "ON" : "OFF") << std::endl;
        }
        tKeyPrev = tKeyPressed;

        // Toggle Perspective / Ortho with 'P'
        bool pKeyPressed = (glfwGetKey(window, GLFW_KEY_P) == GLFW_PRESS);
        if (pKeyPressed && !pKeyPrev) {
            usePerspective = !usePerspective;
            std::cout << "[Projection] " << (usePerspective ? "Perspective" : "Orthographic") << std::endl;
        }
        pKeyPrev = pKeyPressed;

        // Capture screenshot with 'C'
        bool cKeyPressed = (glfwGetKey(window, GLFW_KEY_C) == GLFW_PRESS);
        if (cKeyPressed && !cKeyPrev) {
            std::string file = "OpenGL/screenshot_mesh" + std::to_string(currentMesh) + "_" +
                               std::to_string(screenshotCounter++) + ".png";
            saveScreenshotPNG(file, fb_width, fb_height);
        }
        cKeyPrev = cKeyPressed;

        if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS) {
            glfwSetWindowShouldClose(window, 1);
        }
    }

    // Cleanup
    glDeleteBuffers(1, &m_triangleVBO);
    glDeleteVertexArrays(1, &m_triangleVAO);
    glDeleteBuffers(1, &m_quadVBO);
    glDeleteVertexArrays(1, &m_quadVAO);
    glDeleteBuffers(1, &m_atlasBoxVBO);
    glDeleteVertexArrays(1, &m_atlasBoxVAO);
    glDeleteBuffers(1, &m_sphereVBO);
    glDeleteVertexArrays(1, &m_sphereVAO);
    if (hasObj) {
        glDeleteBuffers(1, &m_objVBO);
        glDeleteVertexArrays(1, &m_objVAO);
    }

    GLuint texIDs[] = {mapTexID, calibTexID, gridTexID, earthDiffuseTexID, earthSpecTexID};
    for (GLuint id : texIDs) {
        if (id != 0) glDeleteTextures(1, &id);
    }

    glfwTerminate();
    return 0;
}
