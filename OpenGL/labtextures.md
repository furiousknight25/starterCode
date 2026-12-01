Lab: Texture Mapping with OpenGL
Learning Outcomes

    Apply texture mapping principles to shapes in OpenGL

 
What To Do In Lab

Using your OpenGL code from previous labs,. you will add support for texture mapping. This includes loading a texture onto the device and using that texture in a fragment shader to modify shader variables.

It is highly recommended that you read over Section 17.15 from the book before you go any farther since it contains good information about texture mapping with OpenGL.
Step 1 - Loading a Texture from a PNG file

First, you need to load a file (usually stored in an image file) on to the host. To do this, you need to know a couple things:

    Older OpenGL hardware often required that texture dimensions be powers of two. While this was a hardware requirement from the past, modern GPUs handle Non-Power of Two textures perfectly fine. However, power-of-two sized textures can improve mipmapping efficiency and memory alignment.
    You want to load this data outside of the rendering loop since it can take time.

The relevant code is here:

  std::string texFilename = "textureMap.png";
  std::cout << "Reading texture map data from file: " << texFilename << std::endl;
  png::image<png::rgb_pixel> texPNGImage;
  texPNGImage.read(texFilename);

  int pngWidth = texPNGImage.get_width();
  int pngHeight = texPNGImage.get_height();

  std::vector<float> texData(pngHeight * pngWidth * 3);

  size_t idx = 0;
  for (size_t row = 0; row < pngHeight; ++row) {
      for (size_t col = 0; col < pngWidth; ++col) {
          png::rgb_pixel pixel = texPNGImage[pngHeight - row - 1][col]; // <-- notice the flip of height!!!
          texData[idx++] = pixel.red / 255.0f;
          texData[idx++] = pixel.green / 255.0f;
          texData[idx++] = pixel.blue / 255.0f;
      }
  }

At this point the image will be loaded into host memory. You must then transfer it to device memory using OpenGL texture objects:

  GLuint texID;
  glGenTextures(1, &texID);
  glBindTexture(GL_TEXTURE_2D, texID);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 
               pngWidth, pngHeight, 
               0, GL_RGB, GL_FLOAT, texData.data());
  glBindTexture(GL_TEXTURE_2D, 0);

The key function that transfers the host memory of the image to the device is the glTexImage2D function.  You may want to checkout the various parameters that make up this call: glTexImage2D

void glTexImage2D(  GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void * data);

Q: Read over the manual page (linked above). What are the other internal formats that can be specified for a texture?
    According to the OpenGL `glTexImage2D` specification, `internalformat` can be one of three categories:
    - Base internal formats: `GL_DEPTH_COMPONENT`, `GL_DEPTH_STENCIL`, `GL_RED`, `GL_RG`, `GL_RGB`, `GL_RGBA`.
    - Sized internal formats (specifying bit depth and representation): e.g., `GL_R8`, `GL_RG8`, `GL_RGB8`, `GL_RGBA8`, `GL_R16`, `GL_RGB16`, `GL_RGBA16`, floating-point formats like `GL_R16F`, `GL_RGB16F`, `GL_RGBA16F`, `GL_RGB32F`, `GL_RGBA32F`, sRGB formats `GL_SRGB8` / `GL_SRGB8_ALPHA8`, integer formats (`GL_R8I`, `GL_RGBA8UI`, etc.), and depth/stencil formats (`GL_DEPTH_COMPONENT16`, `GL_DEPTH_COMPONENT24`, `GL_DEPTH24_STENCIL8`).
    - Generic compressed internal formats: `GL_COMPRESSED_RED`, `GL_COMPRESSED_RG`, `GL_COMPRESSED_RGB`, `GL_COMPRESSED_RGBA`, `GL_COMPRESSED_SRGB`, `GL_COMPRESSED_SRGB_ALPHA`.

 
Step 2 - Add Texture Coordinates to your VBO and VAO

To texture an object, you need to create the mapping, which means storing the texture coordinates in your VBOs and providing that layout in the VAO.  Section 17.15 details these steps.  You'll want to also make sure you keep your normals since those will be needed in the shader.

 
Step 3 - Setting up your Shader

Once your texture coordinates are stored in your VBO, you need to modify your vertex shader to input the texture coordinates and output barycentric interpolated versions of them to the fragment shader. 

You also need to create a uniform variable to let the fragment shader know which of the many texture units your texture has been bound to.  In the OpenGL pipeline, the fragment stage is allowed up to (currently and last time I queried the driver) 32 texture units.  What this means is that for each fragment you could perform 32 texture lookups on different textures to blend or create the color of the fragment. This is often referred to as multi-texturing. In our examples, we will only bind one texture to the first texture unit.  To do, this we will need a uniform variable in the fragment shader to hold the texture unit identifier and then before the object is rendered with it's call to glDrawArrays (after the shader is bound), we can bind the texture to the texture unit:

glActiveTexture(GL_TEXTURE0);
glBindTexture(GL_TEXTURE_2D, texID);
glUniform1i(texUnitID, 0);

Notice in that code above that we activate the texture unit 0 (GL_TEXTURE0), bind the texture object we want associated with that and then set the fragment shader's texture unit identifier to be 0. 

After reading through Section 17.13 through 17.15, see if you can answer the following questions:


 
Step 4 - Texturing with the Blinn-Phong Shader

Your challenge is to demonstrate texturing of a single object using the Blinn Phong per-fragment shader from your previous lab (or use the shader provided in Section 17.13.1 and Section 17.13.2).  You will need to augment the Blinn Phong shader with texturing to replace the diffuse component of the Blinn Phong illumation equation with the texture lookup that occurs in the fragment shader.  You can demonstrate this by rending any object: it could be a triangle, a box, a plane or something more complicated. 

You can use this texture file for this step:  Files > images > textureMap.png ($CANVAS_COURSE_REFERENCE$/files?search_term=texture&preview=61387294)

When you get this running, include a screenshot image for this when you turn in the lab.

 
Step 5 - Apply Textures from a Texture Atlas [1 pt/3 pt]

Be creative and modify your code to do the following:

Create at least two square faces in a single VBO (imagine that this is two sides to a box). Then using the provided texture, texture different geometric faces with a different quadrant from the texture image. This type of texture is known as a texture atlas since it contains many parts of a single shape's textures: ($CANVAS_COURSE_REFERENCE$/files?search_term=texture&preview=61402791)


 
Bonus

Bonus for Lab Scores [+2] - Create a triangulated sphere with texture coordinates and attach the following two textures to it. One texture is for the diffuse component (also known as albedo) and the other is used for the specular component.

Diffuse Texture Map: $CANVAS_COURSE_REFERENCE$/files?search_term=earth&preview=61395207

Specular Texture Map: Link to Canvas Image for Specular Texture Map of Earth



Q: Read over the manual page (linked above). What are the other internal formats that can be specified for a texture?
    According to the OpenGL `glTexImage2D` specification, `internalformat` can be one of three categories:
    - Base internal formats: `GL_DEPTH_COMPONENT`, `GL_DEPTH_STENCIL`, `GL_RED`, `GL_RG`, `GL_RGB`, `GL_RGBA`.
    - Sized internal formats (specifying bit depth and representation): e.g., `GL_R8`, `GL_RG8`, `GL_RGB8`, `GL_RGBA8`, `GL_R16`, `GL_RGB16`, `GL_RGBA16`, floating-point formats like `GL_R16F`, `GL_RGB16F`, `GL_RGBA16F`, `GL_RGB32F`, `GL_RGBA32F`, sRGB formats `GL_SRGB8` / `GL_SRGB8_ALPHA8`, integer formats (`GL_R8I`, `GL_RGBA8UI`, etc.), and depth/stencil formats (`GL_DEPTH_COMPONENT16`, `GL_DEPTH_COMPONENT24`, `GL_DEPTH24_STENCIL8`).
    - Generic compressed internal formats: `GL_COMPRESSED_RED`, `GL_COMPRESSED_RG`, `GL_COMPRESSED_RGB`, `GL_COMPRESSED_RGBA`, `GL_COMPRESSED_SRGB`, `GL_COMPRESSED_SRGB_ALPHA`.
Q: What is the stride going to be for the texture coordinates if there are 2 texture coordinates following the position and normal data for each vertex?
    Each vertex packs 3 position floats (`x, y, z`), 3 normal floats (`nx, ny, nz`), and 2 texture coordinate floats (`u, v`), for a total of 8 `GLfloat`s per vertex. Therefore, the stride is `8 * sizeof(GLfloat)` (32 bytes), and the byte offset for attribute location 2 (`in_TexCoord`) in `glVertexAttribPointer` is `(void*)(6 * sizeof(GLfloat))` (24 bytes).

Q: What OpenGL GLSL function is needed to query the texel color from the texture unit in the fragment shader?  Provide an example of this function being called to store the diffuse coefficient.
    In modern core-profile GLSL (`#version 330 core`), the `texture(sampler2D, vec2)` function queries the texel color at the interpolated `(u, v)` coordinate (replacing older `texture2D`). For example, in `OpenGL/BlinnPhong.glsl`:
    ```glsl
    vec3 kd = texture(diffuseTexture, texCoord).rgb;
    ```

Q: What uniform variables need to be passed to the vertex shader in the Blinn Phong shader code?  Why are these uniform variables sent along?  What uniform variables are used in the fragment shader in the Blinn Phong code? Why are some used in only the vertex shader, some used in only the fragment shader and why may some be used in both shaders?
    - Vertex shader uniforms (`OpenGL/VertexShaderWithMatrix.glsl`):
      - `modelMatrix`, `viewMatrix`, `projMatrix` (`mat4`): transform vertex positions from object space to world space, view space, and clip space (`gl_Position`), and compute `vertexWorldPos` for lighting vectors.
      - `normalMatrix` (`mat4`): inverse-transpose of `modelMatrix`, used to transform surface normals accurately into world space (especially under non-uniform scaling).
      - `lightPosWorld` (`vec4`) and `eyePosWorld` (`vec4`): world-space light and camera positions, used per vertex to compute `lightDir` and `viewDir` so the rasterizer interpolates them across each triangle.
    - Fragment shader uniforms (`OpenGL/BlinnPhong.glsl`):
      - `diffuseTexture` (`sampler2D`) and `specularTexture` (`sampler2D`), plus `useDiffuseTexture` / `useSpecularTexture` (`int`) and fallback `diffuseComponent` / `diffuseColor` (`vec3`): determine the diffuse reflectance `kd` (sampled from the texture unit) and specular reflectance `ks` (either uniform or sampled from the specular map).
      - `specularColor` (`vec3`) and `specularExponent` (`float`): control highlight color and shininess exponent `p` in `ks * pow(max(0.0, dot(n, h)), p)`.
    - Why vertex-only vs. fragment-only vs. shared:
      - Transformation matrices only operate on per-vertex geometry positions and normals, so only the vertex shader needs them.
      - Material parameters and `sampler2D` texture units drive per-pixel shading and texel lookups, so only the fragment shader needs them.
      - World-space light/camera uniforms (`lightPosWorld`, `eyePosWorld`) or `modelMatrix` can live in only the vertex shader (when computing interpolated directions per vertex) or in the fragment shader / both shaders (when computing per-fragment directions or distance attenuation directly at each fragment).

Q: Does the sampler2D uniform store the texture data?  If so, how? If not, what does it store?
    No. A `sampler2D` uniform does not store the pixel/texel data itself. The image data resides on the GPU inside an OpenGL texture object (uploaded via `glTexImage2D`) bound to a texture unit (such as `GL_TEXTURE0` or `GL_TEXTURE1`). The `sampler2D` uniform only stores an integer texture unit index (e.g., `0` or `1`, set via `glUniform1i`), telling the fragment shader which bound texture unit to sample from.


Q: How did you have to solve this problem?
    - Step 2 (VBO/VAO): Updated the vertex layout across all meshes (`setupTexturedMeshVAO` in `OpenGL/glfwExample.cpp`) to interleave 8 floats per vertex `(x, y, z, nx, ny, nz, u, v)` with stride `8 * sizeof(GLfloat)` and added `layout(location = 2) in vec2 in_TexCoord` at byte offset `6 * sizeof(GLfloat)`.
    - Step 3 & Step 4 (Shaders + Single Textured Object): Updated `OpenGL/VertexShaderWithMatrix.glsl` to pass `texCoord` out for barycentric interpolation, and augmented `OpenGL/BlinnPhong.glsl` (and `OpenGL/Lambertian.glsl`) with `uniform sampler2D diffuseTexture` so `kd = texture(diffuseTexture, texCoord).rgb` replaces the diffuse term while keeping the Blinn-Phong specular highlight. Demonstrated on both a textured triangle (`Mesh 0`) and a textured quad (`Mesh 2`) using `OpenGL/map.png` and `examples/scenes/scenes_B/images/textureMapCalibration.png`.
    - Step 5 (Texture Atlas): Implemented `buildTextureAtlasBoxBuffer` in `OpenGL/glfwExample.cpp` (`Mesh 3`), placing 6 square faces of a box (12 triangles) into a single VBO where different faces sample distinct quadrants of a single texture atlas (`[0.0, 0.5] x [0.5, 1.0]`, `[0.5, 1.0] x [0.5, 1.0]`, `[0.0, 0.5] x [0.0, 0.5]`, `[0.5, 1.0] x [0.0, 0.5]`), tested with both `textureCalibrationNumberGrid.png` and `OpenGL/map.png`.
    - Bonus (Earth Diffuse + Specular Sphere): Implemented `buildUVSphereBuffer` (`Mesh 4`) with smooth latitude/longitude `(u, v)` coordinates (avoiding antimeridian wrap seams), bound `OpenGL/earth_daymap_2k.png` to `GL_TEXTURE0` (`diffuseTexture = 0`) and `OpenGL/earth_specular_map_2k.png` to `GL_TEXTURE1` (`specularTexture = 1`), and sampled `ks = texture(specularTexture, texCoord).rgb` in `OpenGL/BlinnPhong.glsl` so oceans reflect sharp specular highlights while continents stay matte.

Q: Commit your code, and also turn in images that illustrate what you did. Describe how you accomplished this.
    Generated verification screenshots in `OpenGL/screenshots/` (also capturable live by pressing `C` or passing `--screenshot`):
    - Step 4 (Single Textured Object with Blinn-Phong):
      - `OpenGL/screenshots/step4_quad_map.png` (`OpenGL/map.png` on a quad)
      - `OpenGL/screenshots/step4_quad_calib.png` (`textureMapCalibration.png` on a quad)
      - `OpenGL/screenshots/step4_triangle_map.png` (`OpenGL/map.png` on the single triangle)
    - Step 5 (Texture Atlas Box in a Single VBO):
      - `OpenGL/screenshots/step5_atlas_box_grid.png` (`textureCalibrationNumberGrid.png` quadrants `00-44`, `05-49`, `55-99` on separate faces)
      - `OpenGL/screenshots/step5_atlas_box_map.png` (`OpenGL/map.png` quadrants on separate box faces)
    - Bonus (Earth Sphere with Diffuse + Specular Texture Maps):
      - `OpenGL/screenshots/bonus_earth_blinnphong.png` (Blinn-Phong showing ocean-only specular highlight)
      - `OpenGL/screenshots/bonus_earth_lambertian.png` (Lambertian comparison without specular highlight)

    Build and run from the repository root:
    ```bash
    cmake --build buildVCPkg --target glfwExample
    ./buildVCPkg/OpenGL/glfwExample
    ```
    Interactive controls: `M` cycles meshes (`Single Triangle -> Two Triangles -> Textured Quad [Step 4] -> Atlas Box [Step 5] -> Earth Sphere [Bonus] -> OBJ Model`), `1/2/3` switches shaders (`Lambertian / Blinn-Phong / Normal`), `X` cycles single textures, `T` toggles texturing on/off, `P` toggles perspective/ortho, `C` saves a screenshot, `W/A/S/D` moves the camera, and `ESC` exits.