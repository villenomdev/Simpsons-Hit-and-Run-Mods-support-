//=============================================================================
// Copyright (c) 2002 Radical Games Ltd.  All rights reserved.
//=============================================================================

#include <pddi/gles/gl.hpp>
#include <pddi/gles/glmat.hpp>
#include <pddi/gles/gltex.hpp>
#include <pddi/gles/glcon.hpp>
#include <pddi/gles/glprog.hpp>

#include <vector>
#include <microprofile.h>
#include <SDL.h>

// Round 40: pure-white terrain = colour program selected, i.e.
// texEnv.texture NULL at SetPass time, or SetPass skipped by the
// material cache. Log NULL-texture passes (capped) to the gamelog.
extern "C" __attribute__((weak)) void GameLog_Recordf(const char* tag, const char* fmt, ...);
static int s_nullTexDiag = 0;
static unsigned long s_nullSeenMat[4096]; // round 42: dedup by mat ptr, uid churns

// Round 43: a translucent material whose texture is missing must
// not fall back to the colour program. Video textures
// (VideoTextureSupport, e.g. /GameData/movies/l2m7_smoke.rmv on a
// level-sized glowbox) resolve to NULL here, and colour-program
// rendering turned that box into an opaque white wash over the
// whole map while dynamic props drawn later stayed visible.
// Bind a shared transparent texel instead: the material is
// invisible until/unless late binding supplies the real texture
// (SetTexture releases this placeholder when it replaces it).
// Round 45: only for materials that named a texture which did not
// resolve (PDDI_SP_TEXTUREEXPECTED). Legitimately untextured
// translucent prims (character/car blob shadows: MODULATE vertex
// colour, grey centre fading to white rim) must stay on the colour
// program; the round-43 black texel multiplied their gradient to
// pure black over the whole silhouette. Texel is per blend mode:
// white/alpha-0 is identity for MODULATE, black/alpha-0 vanishes
// for ALPHA/ADD/SUBTRACT.
// Round 55: identity texel per blend mode (see alphaBlendTable):
// 0 black/alpha-0   ALPHA, ADD, SUBTRACT, ADDMODULATEALPHA
// 1 white/alpha-0   MODULATE (dst * src)
// 2 grey-128/alpha-0 MODULATE2 (dst*src + src*dst = dst)
// 3 black/alpha-255 SUBMODULATEALPHA (dst*a - src*a = dst)
static pglTexture* s_transparentTex[4] = { NULL, NULL, NULL, NULL };
static int PlaceholderKind(pddiBlendMode mode)
{
    switch(mode)
    {
        case PDDI_BLEND_MODULATE:        return 1;
        case PDDI_BLEND_MODULATE2:       return 2;
        case PDDI_BLEND_SUBMODULATEALPHA:return 3;
        default:                         return 0;
    }
}
static bool IsPlaceholder(pglTexture* tex)
{
    return tex && (tex == s_transparentTex[0] || tex == s_transparentTex[1]
                || tex == s_transparentTex[2] || tex == s_transparentTex[3]);
}
static pglTexture* TransparentTexture(pglContext* context, int kind)
{
    pglTexture*& slot = s_transparentTex[kind & 3];
    if(!slot && context)
    {
        pglTexture* tex = new pglTexture(context);
        if(tex->Create(1, 1, 32, 8, 0, PDDI_TEXTYPE_RGB))
        {
            tex->AddRef();
            pddiLockInfo* lock = tex->Lock(0);
            if(lock && lock->bits)
            {
                unsigned char v = (kind == 1) ? 255 : (kind == 2) ? 128 : 0;
                ((unsigned char*)lock->bits)[0] = v;
                ((unsigned char*)lock->bits)[1] = v;
                ((unsigned char*)lock->bits)[2] = v;
                ((unsigned char*)lock->bits)[3] = (kind == 3) ? 255 : 0;
            }
            tex->Unlock(0);
            slot = tex;
        }
        else
        {
            delete tex;
        }
    }
    return slot;
}

pddiShadeColourTable pglMat::colourTable[] = 
{
    {PDDI_SP_AMBIENT  , SHADE_COLOUR(&pglMat::SetAmbient)},
    {PDDI_SP_DIFFUSE  , SHADE_COLOUR(&pglMat::SetDiffuse)},
    {PDDI_SP_EMISSIVE , SHADE_COLOUR(&pglMat::SetEmissive)},
    {PDDI_SP_SPECULAR , SHADE_COLOUR(&pglMat::SetSpecular)},
    {PDDI_SP_ENVBLEND , SHADE_COLOUR(&pglMat::SetEnvBlend)},
    {PDDI_SP_NULL , NULL}
};

pddiShadeTextureTable pglMat::textureTable[] = 
{
    {PDDI_SP_BASETEX , SHADE_TEXTURE(&pglMat::SetTexture)},
    {PDDI_SP_REFLMAP , SHADE_TEXTURE(&pglMat::SetReflectionMap)},
    {PDDI_SP_NULL , NULL}
};

pddiShadeIntTable pglMat::intTable[] = 
{
    {PDDI_SP_UVMODE , SHADE_INT(&pglMat::SetUVMode)},
    {PDDI_SP_FILTER , SHADE_INT(&pglMat::SetFilterMode)},
    {PDDI_SP_SHADEMODE , SHADE_INT(&pglMat::SetShadeMode)},
    {PDDI_SP_ISLIT , SHADE_INT(&pglMat::EnableLighting)},
    {PDDI_SP_BLENDMODE , SHADE_INT(&pglMat::SetBlendMode)},
    {PDDI_SP_TEXTUREEXPECTED , SHADE_INT(&pglMat::SetTextureExpected)},
    {PDDI_SP_ALPHATEST , SHADE_INT(&pglMat::EnableAlphaTest)},
    {PDDI_SP_ALPHACOMPARE , SHADE_INT(&pglMat::SetAlphaCompare)},
    {PDDI_SP_TWOSIDED , SHADE_INT(&pglMat::SetTwoSided)},
    {PDDI_SP_EMISSIVEALPHA , SHADE_INT(&pglMat::SetEmissiveAlpha)},
    {PDDI_SP_NULL , NULL}
};

pddiShadeFloatTable pglMat::floatTable[] = 
{
    {PDDI_SP_SHININESS , SHADE_FLOAT(&pglMat::SetShininess)},
    {PDDI_SP_ALPHACOMPARE_THRESHOLD , SHADE_FLOAT(&pglMat::SetAlphaRef)},
    {PDDI_SP_NULL , NULL}
};

GLenum filterMagTable[5] =
{
    GL_NEAREST,
    GL_LINEAR,
    GL_NEAREST,
    GL_LINEAR,
    GL_LINEAR
};

// GL_NEAREST_MIPMAP_LINEAR not used
GLenum filterMinTable[5] =
{
    GL_NEAREST,
    GL_LINEAR,
    GL_NEAREST,//GL_NEAREST_MIPMAP_NEAREST,
    GL_LINEAR,//GL_LINEAR_MIPMAP_NEAREST,
    GL_LINEAR,//GL_LINEAR_MIPMAP_LINEAR
};

GLenum uvTable[3] =
{
    GL_REPEAT,
    GL_CLAMP_TO_EDGE,
    GL_CLAMP_TO_EDGE
};

GLenum alphaBlendTable[8][3] =
{
    { GL_FUNC_ADD, GL_ONE, GL_ZERO },                       //PDDI_BLEND_NONE,
    { GL_FUNC_ADD, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA },  //PDDI_BLEND_ALPHA
    { GL_FUNC_ADD, GL_ONE, GL_ONE },                        //PDDI_BLEND_ADD
    { GL_FUNC_REVERSE_SUBTRACT, GL_ONE, GL_ONE },           //PDDI_BLEND_SUBTRACT
    { GL_FUNC_ADD, GL_DST_COLOR, GL_ZERO },                 //PDDI_BLEND_MODULATE,
    { GL_FUNC_ADD, GL_DST_COLOR, GL_SRC_COLOR},             //PDDI_BLEND_MODULATE2,
    { GL_FUNC_ADD, GL_ONE, GL_SRC_ALPHA},                   //PDDI_BLEND_ADDMODULATEALPHA,
    { GL_FUNC_REVERSE_SUBTRACT, GL_SRC_ALPHA, GL_SRC_ALPHA} //PDDI_BLEND_SUBMODULATEALPHA
};

pglMat::pglMat(pglContext* c) 
{
    context = c;

    for(int i = 0; i < pglMaxPasses; i++)
    {
        texEnv[i].enabled = false;
        texEnv[i].texture = NULL;
        texEnv[i].reflectionMap = NULL;
        texEnv[i].envBlend.Set(0,0,0,0);
        texEnv[i].uvSet = i;
        texEnv[i].texGen = PDDI_TEXGEN_NONE;
        texEnv[i].uvMode = PDDI_UV_CLAMP;
        texEnv[i].filterMode = PDDI_FILTER_BILINEAR;

        texEnv[i].lit = false;
        texEnv[i].twoSided = false;
        texEnv[i].shadeMode = PDDI_SHADE_GOURAUD;
        texEnv[i].ambient.Set(255,255,255);
        texEnv[i].diffuse.Set(255,255,255);
        texEnv[i].specular.Set(0,0,0);
        texEnv[i].emissive.Set(0,0,0);
        texEnv[i].shininess = 0.0f;

    //   srcBlend = PDDI_BF_ONE;
    //   destBlend = PDDI_BF_ZERO;

        texEnv[i].alphaTest = false;
        texEnv[i].alphaCompareMode = PDDI_COMPARE_GREATEREQUAL;
        texEnv[i].alphaBlendMode = PDDI_BLEND_NONE;
        texEnv[i].textureExpected = false; // round 45
        texEnv[i].alphaRef = 0.5f;
    }
    texEnv[0].enabled = true;
    pass = 0;
}

pglMat::~pglMat() 
{
    for(int i = 0; i < pglMaxPasses; i++)
    {
        if(texEnv[i].texture)
            texEnv[i].texture->Release();
        if(texEnv[i].reflectionMap)
            texEnv[i].reflectionMap->Release();
    }
}


const char* pglMat::GetType(void)
{
    static char simple[] = "simple";
    return simple;
}

int pglMat::GetPasses(void)
{
    return 1;
}

void pglMat::SetPass(int pass)
{
    SetDevPass(pass);
}

void pglMat::SetTexture(pddiTexture* t) 
{
    if(t == texEnv[pass].texture)
        return;

    if(texEnv[pass].texture)
        texEnv[pass].texture->Release();

    texEnv[pass].texture = (pglTexture*)t;

    if(texEnv[pass].texture)
        texEnv[pass].texture->AddRef();
}

void pglMat::SetReflectionMap(pddiTexture* t)
{
    if(t == texEnv[pass].reflectionMap)
        return;
    if(texEnv[pass].reflectionMap)
        texEnv[pass].reflectionMap->Release();
    texEnv[pass].reflectionMap = (pglTexture*)t;
    if(texEnv[pass].reflectionMap)
        texEnv[pass].reflectionMap->AddRef();
}

void pglMat::SetEnvBlend(pddiColour colour)
{
    texEnv[pass].envBlend = colour;
}

void pglMat::SetUVMode(int mode) 
{
    texEnv[pass].uvMode = (pddiUVMode)mode;
}

void pglMat::SetFilterMode(int mode) 
{
    texEnv[pass].filterMode = (pddiFilterMode)mode;
}

void pglMat::SetShadeMode(int shade) 
{
    texEnv[pass].shadeMode = (pddiShadeMode)shade;
}

void pglMat::SetTwoSided(int b)
{
    texEnv[pass].twoSided = b != 0;
}

void pglMat::EnableLighting(int b)
{
    texEnv[pass].lit = b != 0;
}

void pglMat::SetAmbient(pddiColour a) 
{
    texEnv[pass].ambient = a;
}

void pglMat::SetDiffuse(pddiColour colour) 
{
    texEnv[pass].diffuse = colour;
}

void pglMat::SetSpecular(pddiColour c) 
{
    texEnv[pass].specular = c;
}

void pglMat::SetEmissive(pddiColour c) 
{
    texEnv[pass].emissive = c;
    SetEmissiveAlpha(c.Alpha());
}

void pglMat::SetEmissiveAlpha(int alpha)
{
    texEnv[pass].diffuse.SetAlpha(alpha);
    if(alpha < 255)
    {
        texEnv[pass].specular.SetAlpha(0);
        texEnv[pass].ambient.SetAlpha(0);
        texEnv[pass].emissive.SetAlpha(0);
    }
    else
    {
        texEnv[pass].specular.SetAlpha(255);
        texEnv[pass].ambient.SetAlpha(255);
        texEnv[pass].emissive.SetAlpha(255);
    }
}

void pglMat::SetShininess(float power) 
{
    texEnv[pass].shininess = power;
}

void pglMat::SetBlendMode(int mode) 
{
    // Round 46: alphaBlendTable has 8 entries; authored BLMD=8
    // (PDDI_BLEND_DESTALPHA) indexed it out of bounds.
    if(mode < 0) mode = 0;
    if(mode > 7) mode = 7;
    texEnv[pass].alphaBlendMode = (pddiBlendMode)mode;
}

void pglMat::SetTextureExpected(int expected)
{
    texEnv[pass].textureExpected = expected != 0;
}

void pglMat::EnableAlphaTest(int b) 
{
    texEnv[pass].alphaTest = b != 0;
}

void pglMat::SetAlphaCompare(int compare) 
{
    texEnv[pass].alphaCompareMode = pddiCompareMode(compare);
}

void pglMat::SetAlphaRef(float ref) 
{
    texEnv[pass].alphaRef = ref;
}

int pglMat::CountDevPasses(void) 
{
    return 1;
}

void pglMat::SetDevPass(unsigned pass)
{
    MICROPROFILE_SCOPEI( "PDDI", "pglMat::SetDevPass", MP_RED );

    int i = 0;

    // Round 41: dedup by uid. The old 100 cap burned in 4 s on two
    // frontend materials, so a NULL-texture terrain material at m7
    // would never have been logged.
    if(!texEnv[i].texture && GameLog_Recordf && s_nullTexDiag < 2000)
    {
        unsigned uid = GetUID();
        bool seen = false;
        unsigned long matKey = (unsigned long)this >> 4;
        if(matKey)
        {
            unsigned slot = (unsigned)(matKey * 2654435761ul >> 16) & 4095;
            for(int k = 0; k < 4096; k++)
            {
                unsigned t = (slot + k) & 4095;
                if(s_nullSeenMat[t] == matKey) { seen = true; break; }
                if(s_nullSeenMat[t] == 0) { s_nullSeenMat[t] = matKey; break; }
            }
        }
        if(!seen)
        {
            s_nullTexDiag++;
            GameLog_Recordf("Shader", "[Shader] SetDevPass NULL texture mat=%p uid=%u alphaTest=%d lit=%d",
                            (void*)this, uid, texEnv[i].alphaTest ? 1 : 0, texEnv[i].lit ? 1 : 0);
        }
    }

    // Round 46: placeholder texel was frozen at first bind, but
    // blend mode is mutable; white texel under ADD or black under
    // MODULATE re-creates the round-43 black/white wash. Re-evaluate.
    if(IsPlaceholder(texEnv[i].texture))
    {
        pglTexture* want = (texEnv[i].textureExpected
                            && texEnv[i].alphaBlendMode != PDDI_BLEND_NONE)
            ? TransparentTexture(context, PlaceholderKind(texEnv[i].alphaBlendMode)) : NULL;
        if(texEnv[i].texture != want)
        {
            texEnv[i].texture->Release();
            texEnv[i].texture = want;
            if(want) want->AddRef();
        }
    }

    if(!texEnv[i].texture && texEnv[i].textureExpected && texEnv[i].alphaBlendMode != PDDI_BLEND_NONE)
    {
        pglTexture* transparent = TransparentTexture(context, PlaceholderKind(texEnv[i].alphaBlendMode));
        if(transparent)
        {
            texEnv[i].texture = transparent;
            texEnv[i].texture->AddRef();
        }
    }

    context->SetTextureEnvironment(&texEnv[i]);

    glActiveTexture(GL_TEXTURE0);

    if(texEnv[i].texture)
    {
        texEnv[i].texture->SetGLState();

        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filterMagTable[texEnv[i].filterMode]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filterMinTable[texEnv[i].filterMode]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, uvTable[texEnv[i].uvMode]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, uvTable[texEnv[i].uvMode]);
    }

    // Environment reflection (car paint etc.): bind REFL map on unit 1.
    // envBlend is zero unless the vehicle broadcasts ENVBLEND, so
    // materials without reflection are unchanged.
    glActiveTexture(GL_TEXTURE1);
    if(texEnv[i].reflectionMap)
    {
        texEnv[i].reflectionMap->SetGLState(1);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glActiveTexture(GL_TEXTURE0);

    if(texEnv[i].alphaBlendMode == PDDI_BLEND_NONE)
    {
        glDisable(GL_BLEND);
    }
    else
    {
        glEnable(GL_BLEND);
        glBlendEquation(alphaBlendTable[texEnv[i].alphaBlendMode][0]);
        glBlendFunc(alphaBlendTable[texEnv[i].alphaBlendMode][1],alphaBlendTable[texEnv[i].alphaBlendMode][2]);
    }

    // Rounds 45/46: video-texture sheets must not write depth
    // (self-overlap rejection / terrain rejection). Round 46
    // moves them to the translucent pass via authored shader
    // translucency, so polygon offset is no longer needed and
    // only bled the veil/fire over nearer props at grazing
    // angles. Depth test stays on; restore entity ZWrite else.
    glDisable(GL_POLYGON_OFFSET_FILL);
    if(texEnv[i].alphaBlendMode != PDDI_BLEND_NONE
       && texEnv[i].texture && texEnv[i].texture->IsVideoTexture())
        glDepthMask(GL_FALSE);
    else
        glDepthMask(context->GetZWrite() ? GL_TRUE : GL_FALSE);

    if( texEnv[i].twoSided || context->GetCullMode() == PDDI_CULL_NONE )
    {
        glDisable(GL_CULL_FACE);
    }
    else
    {
        glEnable(GL_CULL_FACE);
    }
}
