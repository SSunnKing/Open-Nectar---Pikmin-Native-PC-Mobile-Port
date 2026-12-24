// Texture filtering. Included from pc_gfx.cpp to share its statics and GL
// pointers, and from pc_gfx_texture_filter_test.cpp, which fakes them.
//
// Every texture was uploaded with a single level and GL_LINEAR, and the mipmap
// flag the game passes -- it sets it whenever a texture carries LOD levels of
// its own -- was discarded. Without a mip chain a receding surface samples one
// texel per pixel from a texture far denser than the screen, which is not
// blurring but aliasing: the ground sparkles as the camera moves.
//
// Anisotropic filtering is meaningless on its own here for the same reason. It
// chooses among mip levels along the direction of anisotropy, and there were
// none to choose from.
static void apply_texture_filtering(GLuint texId, bool gameRequestedMipmaps);

// Every texture already uploaded keeps the filter state it was given, so
// changing this from the menu did nothing to the scene in front of you -- the
// stage's textures were uploaded long before. Re-applying to the whole cache is
// what makes the setting answer immediately, which is also the only way anyone
// can judge it: nobody restarts the game twice to compare a filter.
void pc_gfx_set_anisotropy(int samples)
{
    if (samples == sAnisotropyRequested) return;
    sAnisotropyRequested = samples;
    if (!glActiveTexture_ptr) return;

    pc_gfx_flush_batch();  // about to rebind texture unit 0 under the batch
    glActiveTexture_ptr(GL_TEXTURE0);
    int touched = 0;
    for (const auto& entry : sTextureCache) {
        glBindTexture(GL_TEXTURE_2D, entry.second);
        // Level zero is still there, so the chain can be rebuilt in place
        // without re-decoding anything.
        apply_texture_filtering(entry.second, false);
        touched++;
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    sBoundTextures[0] = 0;
    printf("[PC Port] Texture filtering changed to %dx, %d textures updated\n",
           sAnisotropyRequested, touched);
    fflush(stdout);
}

// Applies the filter state to whatever is bound. Mipmapping is honoured per
// texture rather than forced: a texture with no LOD levels of its own is one
// the game means to sample flat, and the HUD is full of them.
// texId identifies the actual bound object, including during cache iteration.
static void apply_texture_filtering(GLuint texId, bool gameRequestedMipmaps)
{
    // The game asks for mipmaps only where a material carries LOD levels of its
    // own, which turns out to be almost nowhere -- so honouring the flag alone
    // produced a setting with nothing to act on.
    //
    // Turning the setting up therefore builds the chain regardless. That is
    // what a player means by raising texture filtering, and it is safe for the
    // interface: a mip chain only changes a surface under minification, and the
    // HUD is drawn at its own size, where level zero is chosen anyway.
    const bool wantsMipmaps = gameRequestedMipmaps || sAnisotropyRequested > 1;

    const auto externalIt = sExternalMipChain.find(texId);
    const bool isExternal = externalIt != sExternalMipChain.end();
    const bool externalChain = isExternal && externalIt->second;

    // Las HD del pack suben su propia cadena de mips: generarla aquí daría
    // GL_INVALID_OPERATION sobre un bloque comprimido y arruinaría la textura.
    if (wantsMipmaps && !isExternal && glGenerateMipmap_ptr) {
        glGenerateMipmap_ptr(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        // Once, the first time a texture actually carries LOD levels. Without
        // this line in the log the setting has nothing to act on, and that is
        // not visible any other way.
        static bool toldMipmapped = false;
        if (!toldMipmapped) {
            toldMipmapped = true;
            printf("[PC Port] First mipmapped texture built\n");
            fflush(stdout);
        }
    } else if (wantsMipmaps && externalChain) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        static bool toldHdMipmapped = false;
        if (!toldHdMipmapped) {
            toldHdMipmapped = true;
            printf("[PC Port] First texture pack mip chain used\n");
            fflush(stdout);
        }
    } else {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    if (sAnisotropySupported) {
        // Asking for more than the driver offers is an error, not a request.
        float level = float(sAnisotropyRequested);
        if (level < 1.0f) level = 1.0f;
        if (level > sAnisotropyMax) level = sAnisotropyMax;
        // Only where there is a mip chain to choose among. Elsewhere it costs
        // samples and changes nothing.
        const bool chainForSampling = !isExternal || externalChain;
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT,
                        wantsMipmaps && chainForSampling ? level : 1.0f);
    }

    if (!sFilteringReported) {
        sFilteringReported = true;
        printf("[PC Port] Texture filtering: anisotropy %s (max %.0fx), mipmaps %s\n",
               sAnisotropySupported ? "available" : "unavailable", sAnisotropyMax,
               glGenerateMipmap_ptr ? "available" : "unavailable");
        fflush(stdout);
    }
}
