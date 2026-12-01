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
component, stencil, red, etc.

Q: What is the stride going to be for the texture coordinates if there are 2 texture coordinates following the position and normal data for each vertex?
hmm, I think 8 for the stride

Q: What OpenGL GLSL function is needed to query the texel color from the texture unit in the fragment shader?  Provide an example of this function being called to store the diffuse coefficient.
      kd = texture(diffuseTexture, texCoord).rgb;

Q: What uniform variables need to be passed to the vertex shader in the Blinn Phong shader code?  Why are these uniform variables sent along?  What uniform variables are used in the fragment shader in the Blinn Phong code? Why are some used in only the vertex shader, some used in only the fragment shader and why may some be used in both shaders?
modelmatrix, view marix, proj, vetx world pos normal plight pos and eyeworld, these are constants

uniform sampler2D diffuseTexture;
uniform sampler2D specularTexture;
uniform int useDiffuseTexture;
uniform int useSpecularTexture;
in vec2 texCoord;

Q: Does the sampler2D uniform store the texture data?  If so, how? If not, what does it store?
no it stores a int that is an id for the texture

Q: How did you have to solve this problem?
change the vbo, setup the uvs, apply shader based on uniforms
Q: Commit your code, and also turn in images that illustrate what you did. Describe how you accomplished this.
