// Changing Texture filtering re-applies the filter to every cached texture.
// Runs the renderer's own code against a fake GL: no window, disc or texture pack.
#include <cstdint>
#include <cstdio>
#include <map>
#include <unordered_map>

using GLenum  = unsigned;
using GLuint  = unsigned;
using GLint   = int;
using GLfloat = float;
constexpr GLenum GL_TEXTURE0 = 0x84C0, GL_TEXTURE_2D = 0x0DE1;
constexpr GLenum GL_TEXTURE_MAG_FILTER = 0x2800, GL_TEXTURE_MIN_FILTER = 0x2801, GL_TEXTURE_MAX_ANISOTROPY_EXT = 0x84FE;
constexpr GLint GL_LINEAR = 0x2601, GL_LINEAR_MIPMAP_LINEAR = 0x2703;

namespace {

struct Texture {
	GLint minFilter    = GL_LINEAR;
	GLfloat anisotropy = 1.0f;
	bool driverBuilt   = false; // glGenerateMipmap was called on it
};
std::map<GLuint, Texture> textures;
GLuint bound = 0;

void glBindTexture(GLenum, GLuint texture) { bound = texture; }
void glTexParameteri(GLenum, GLenum name, GLint value)
{
	if (name == GL_TEXTURE_MIN_FILTER) textures[bound].minFilter = value;
}
void glTexParameterf(GLenum, GLenum name, GLfloat value)
{
	if (name == GL_TEXTURE_MAX_ANISOTROPY_EXT) textures[bound].anisotropy = value;
}
void (*glActiveTexture_ptr)(GLenum)  = [](GLenum) {};
void (*glGenerateMipmap_ptr)(GLenum) = [](GLenum) { textures[bound].driverBuilt = true; };
void pc_gfx_flush_batch() {}

// The renderer state that the include file shares with pc_gfx.cpp.
std::unordered_map<uintptr_t, GLuint> sTextureCache;
std::unordered_map<GLuint, bool> sExternalMipChain;
GLuint sBoundTextures[8]  = {};
int sAnisotropyRequested  = 0;
float sAnisotropyMax      = 16.0f;
bool sAnisotropySupported = true;
bool sFilteringReported   = true;

} // namespace

#include "pc_gfx_texture_filter.inc"

namespace {

constexpr GLuint kPackChain = 1, kPackSingle = 2, kOriginal = 3;
int failures = 0;

void check(bool ok, GLuint unit0, const char* what)
{
	if (ok) return;
	std::printf("FAIL: %s (texture %u on unit 0)\n", what, unit0);
	++failures;
}

} // namespace

int main()
{
	// Unit 0 is empty when the menu changes the setting, and holds the last
	// texture drawn when the recording key does. Neither may change the result.
	for (GLuint unit0 : { 0u, kPackChain, kPackSingle, kOriginal }) {
		textures             = { { kPackChain, {} }, { kPackSingle, {} }, { kOriginal, {} } };
		sTextureCache        = { { 0x10, kPackChain }, { 0x20, kPackSingle }, { 0x30, kOriginal } };
		sExternalMipChain    = { { kPackChain, true }, { kPackSingle, false } };
		sBoundTextures[0]    = unit0;
		sAnisotropyRequested = 0;
		pc_gfx_set_anisotropy(4);

		const Texture &chain = textures[kPackChain], &single = textures[kPackSingle], &original = textures[kOriginal];
		check(!chain.driverBuilt && !single.driverBuilt, unit0, "the driver must not rebuild a pack texture");
		check(chain.minFilter == GL_LINEAR_MIPMAP_LINEAR && chain.anisotropy == 4.0f, unit0,
		      "a pack texture with its own levels must use them");
		check(single.minFilter == GL_LINEAR && single.anisotropy == 1.0f, unit0,
		      "a pack texture with one level must stay linear");
		// The mip filter without the levels draws black.
		check(original.driverBuilt && original.minFilter == GL_LINEAR_MIPMAP_LINEAR && original.anisotropy == 4.0f, unit0,
		      "an original texture must get its levels with the mip filter");
	}

	if (failures == 0) std::printf("pc_gfx_texture_filter_test: all checks passed\n");
	return failures == 0 ? 0 : 1;
}
