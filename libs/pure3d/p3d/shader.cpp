//=============================================================================
// Copyright (c) 2002 Radical Games Ltd.  All rights reserved.
//=============================================================================


#include "p3d/shader.hpp"
#include "constants/chunks.h"
#include "constants/chunkids.hpp"
#include "p3d/utility.hpp"
#include "p3d/chunkfile.hpp"
#include "p3d/texture.hpp"
#include <pddi/gles/gltex.hpp>
#include <string.h>
#include <strings.h>

// Round 33: p3d::printf is a no-op in release, so round 32's shader
// diagnostics never reached gamelog.txt on device. Route them through
// the game's diagnostic log (extern "C" in code/debug/gamelog.cpp,
// same libmain.so). Capped so a broken mod cannot flood the log.
extern "C" __attribute__((weak)) void GameLog_Recordf(const char* tag, const char* fmt, ...);
// Round 44: VideoTextureSupport decoder in radmovie (FFmpeg).
extern "C" __attribute__((weak)) void* VideoTexture_Open(const char* vfsPath, int* outW, int* outH);
extern "C" __attribute__((weak)) void VideoTexture_Close(void* handle);

// Lucas Video Texture Support: the TEX parameter is a VFS path
// starting with '/' to a Bink file, e.g. "/GameData/movies/x.rmv".
static bool IsVideoTexturePath(const char* texName)
{
    if(!texName || texName[0] != '/')
        return false;
    size_t len = strlen(texName);
    if(len < 5)
        return false;
    const char* ext = texName + len - 4;
    return strcasecmp(ext, ".rmv") == 0 || strcasecmp(ext, ".bik") == 0;
}
static int s_shaderDiagCount = 0;
#define SHADER_DIAG(...) do { if(GameLog_Recordf && s_shaderDiagCount < 200) { s_shaderDiagCount++; \
    GameLog_Recordf("Shader", __VA_ARGS__); } } while(0)

// Round 33: accept only textures that actually have a pddi texture,
// so an empty same-named shadow cannot block the real one.
static bool AcceptUsableTexture(IRefCount* obj, void*)
{
    tTexture* tex = static_cast<tTexture*>(obj);
    return tex && tex->GetTexture() != NULL;
}

tShader::tShader() : mTranslucent(false), mVehicleGlass(false), nPendingTextures(0), pendingRetryCounter(0), nVideoTextures(0)
{
    shader = p3d::device->NewShader("simple");
    shader->AddRef();
}

tShader::tShader(const char* shaderName, char* definition)
    : mTranslucent(false), mVehicleGlass(false), nPendingTextures(0), pendingRetryCounter(0), nVideoTextures(0)
{
    shader = p3d::device->NewShader(shaderName, definition);
    shader->AddRef();
}

//-------------------------------------------------------------------
// Round 32 late binding (see shader.hpp).
void tShader::SetTextureByName(unsigned paramName, const char* texName, tTexture* v)
{
    void* bound = (v && v->GetTexture()) ? (void*)v->GetTexture() : NULL;
    shader->SetTexture(paramName, (pddiTexture*)bound);
    // Round 45: mark materials that named a texture which did not
    // resolve, so GLES can hide only those (missing video texture
    // glowbox) and leave legitimately untextured translucent prims
    // (blob shadows, fades, headlight glow) on the colour program.
    // Round 46: only BASETEX drives the placeholder; a resolved
    // REFLMAP must not clear a missing base texture (white wash
    // returns) nor a missing REFLMAP arm it.
    if(paramName == PDDI_SP_BASETEX)
        shader->SetInt(PDDI_SP_TEXTUREEXPECTED, (!bound && texName && texName[0]) ? 1 : 0);
    // Round 35: record only misses. Round 34 revalidated every bound
    // texture and swapped duplicates based on current-section state;
    // build 132 showed that churn (76 swaps) and manufactured NULLs,
    // while no terrain texture ever fired. A non-NULL bound texture
    // is ref-counted by the material and must never be swapped/NULLed.
    if(!bound && texName && texName[0] && nPendingTextures < MAX_PENDING_TEXTURES)
    {
        pendingTextures[nPendingTextures].param = paramName;
        pendingTextures[nPendingTextures].bound = bound;
        strncpy(pendingTextures[nPendingTextures].name, texName,
                sizeof(pendingTextures[nPendingTextures].name) - 1);
        pendingTextures[nPendingTextures].name[sizeof(pendingTextures[nPendingTextures].name) - 1] = '\0';
        nPendingTextures++;
    }
}

void tShader::ResolvePendingTextures(void) const
{
    if(nPendingTextures == 0)
        return;
    if((++pendingRetryCounter & 31) != 0)
        return;
    for(int i = 0; i < nPendingTextures; i++)
    {
        if(pendingTextures[i].bound)
            continue;
        tTexture* tex = p3d::findAllSections<tTexture>(pendingTextures[i].name,
                                                       &AcceptUsableTexture, NULL);
        void* current = (tex && tex->GetTexture()) ? (void*)tex->GetTexture() : NULL;
        if(current)
        {
            SHADER_DIAG("[Shader] late-bound texture '%s'", pendingTextures[i].name);
            shader->SetTexture(pendingTextures[i].param, (pddiTexture*)current);
            if(pendingTextures[i].param == PDDI_SP_BASETEX)
                shader->SetInt(PDDI_SP_TEXTUREEXPECTED, 0); // rounds 45/46
            pendingTextures[i].bound = current;
        }
    }
}

pddiShader* tShader::GetShader(void) const
{
    ResolvePendingTextures();
    return shader;
}

bool tShader::AddVideoTexture(tTexture* v)
{
    // Takes ownership of the caller's initial reference
    // (radRefCount starts at 1); released in ~tShader.
    if(!v || nVideoTextures >= MAX_VIDEO_TEXTURES)
        return false;
    videoTextures[nVideoTextures++] = v;
    return true;
}

tShader::~tShader()
{
    for(int i = 0; i < nVideoTextures; i++)
        videoTextures[i]->Release();
    nVideoTextures = 0;
    if(shader)
        shader->Release();

    shader = NULL;
}

tShaderLoader::tShaderLoader() : tSimpleChunkHandler(Pure3D::Shader::SHADER)
{
}

static void DrawInventory(int index = -1)
{
    tInventory::Iterator<tEntity> it;
    tEntity* obj = it.First();
    p3d::print("inventory dump:\n");
    while(obj)
    {
        char cls[128];
        p3d::ClassName(obj, cls, 128);
#ifdef P3D_ALLOW_ENTITY_GETNAME
        p3d::printf("\t'%s' (%s)\n", obj->GetName(), cls);
#endif
        obj = it.Next();            
    }
}

// Round 106: glass detection at load time, the only moment the
// authored shader/texture names exist as strings in release.
static bool IsVehicleGlassName(const char* name)
{
    if(!name) return false;
    char lower[256];
    int i = 0;
    for(; name[i] && i < 255; ++i)
    {
        char c = name[i];
        lower[i] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    }
    lower[i] = '\0';
    return strstr(lower, "glass") || strstr(lower, "window") ||
           strstr(lower, "windshield") || strstr(lower, "windscreen") ||
           strstr(lower, "windsheild");
}

tEntity* tShaderLoader::LoadObject(tChunkFile* f, tEntityStore* store)
{
    char name[128];
    char shaderName[128];
    
    
    char pure [ ]= "pure3";
    char tempname[8];
    char lambert[ ] ="lambe";
    char buffer [255];

    
    f->GetString(name);

    strncpy(tempname,name,5);    
    tempname[5]='\0';

#ifndef RAD_RELEASE 
     //Chuck: adding this to SO no shaders called pure3dsimpleshader and lambert ever get loaded into our game
    if (strcmp(tempname,pure)==0)
    {
        sprintf(buffer,"Error: A Shader with %s in the name found in File %s \n",name,f->GetFilename()); 
        rReleasePrintf(buffer);

        //rTuneAssertMsg(0,buffer);
        rAssertMsg(0,buffer);
        return NULL;
    }

    if (strcmp(tempname,lambert) ==0)
    {
        sprintf(buffer,"Error: A Shader with %s in the name found in File %s \n",name,f->GetFilename());
        rReleasePrintf(buffer);

        //rTuneAssertMsg(0,buffer);
        rAssertMsg(0,buffer);
        return NULL;
    }
    
#endif

    int version = f->GetInt();
    P3DASSERT(version == 0);
    f->GetString(shaderName);

    // Gamecube soln to having chainlink and gate_chlink fence shaders that 
    // become solid at certain mipmap levels
#ifdef RAD_GAMECUBE
    const char* s_HighThresholdNames[] = 
    {
        "gate_chlink_m",
        "chainlink_m"
    };
    const int NUM_HIGH_THRESHOLD_NAMES = sizeof( s_HighThresholdNames ) / sizeof( s_HighThresholdNames[0] );
    const float HIGH_ALPHA_THRESHOLD = 0.8f;
    bool useHighAlphaThreshold = false;
    for ( int i = 0 ; i < NUM_HIGH_THRESHOLD_NAMES ; i++ )
    {
        if ( strcmp( name, s_HighThresholdNames[i] ) == 0 )
        {
            useHighAlphaThreshold = true;          
            break;
        }             
    }
#endif


    bool     HasTranslucency = (f->GetLong() != 0);
    bool     glassTexture = false; // round 106
    unsigned VertexNeeds = f->GetLong();
    unsigned VertexMask = f->GetLong();

    // nv: hack to fix badly mipmapped chainlink fence
    bool foundEvilChainlink = false;

    int count = f->GetInt();


    tShader* shader = NULL;

    while(f->ChunksRemaining())
    {
        f->BeginChunk();

        switch(f->GetCurrentID())
        {
            case Pure3D::Shader::SHADER_DEFINITION:
                {
                    P3DASSERT(!shader);
                    char defName[256];
                    f->GetString(defName); // not used when embeded
                    int size = f->GetInt();
                    char* buffer = (char*)p3d::MallocTemp(size+1);
                    f->GetData(buffer, size, tFile::BYTE);
                    buffer[size] = 0;
                    shader = new tShader(shaderName, buffer);
                    p3d::FreeTemp(buffer);
                }
                break;

            case Pure3D::Shader::TEXTURE_PARAM:
                {
                    char texName[256];

                    if(!shader)
                        shader = new tShader(shaderName);

                    unsigned param = f->GetInt();
                    f->GetPString(texName);
                    if(IsVehicleGlassName(texName)) glassTexture = true;

                    // Round 44: VideoTextureSupport. Open the Bink
                    // file as an animated texture; on any failure
                    // fall through to the normal lookup, which binds
                    // NULL and the round-43 transparent placeholder
                    // keeps the material invisible instead of white.
                    if(IsVideoTexturePath(texName) && VideoTexture_Open)
                    {
                        int vw = 0, vh = 0;
                        void* handle = VideoTexture_Open(texName, &vw, &vh);
                        if(handle && vw > 0 && vh > 0)
                        {
                            tTexture* vtex = new tTexture();
                            if(vtex->Create(vw, vh, 32, 8, 0) && vtex->GetTexture()
                               && shader->AddVideoTexture(vtex))
                            {
                                ((pglTexture*)vtex->GetTexture())->SetVideoTexture(handle);
                                shader->SetTextureByName(param, texName, vtex);
                                SHADER_DIAG("[Shader] video texture '%s' for shader '%s' %dx%d",
                                            texName, name, vw, vh);
                                break;
                            }
                            if(VideoTexture_Close)
                                VideoTexture_Close(handle);
                            vtex->Release();
                        }
                    }

                    // oct15/2002 amb - todo fix this
                    tTexture* tex = p3d::find<tTexture>(store, texName);
                    if(!tex)
                    {                        // try a global find.
                        tex = p3d::find<tTexture>(texName);
                    }
                    
                    // nv:  If this shader uses the chainlink texture, I'm going to turn off mipmapping
                    if( strstr(texName, "chainlink") )
                    {
                        foundEvilChainlink = true;
                    }

                    if(tex && !tex->GetTexture())
                    {
                        // Round 33: empty shadow - look for a usable
                        // same-named texture in any section.
                        tTexture* usable = p3d::findAllSections<tTexture>(
                            texName, &AcceptUsableTexture, NULL);
                        if(usable)
                            tex = usable;
                    }
                    if(!tex)
                    {
                        // e.g. EnvMap.bmp reflection map not in inventory yet:
                        // material renders without reflection (flat/grey paint).
                        // Round 32: no longer permanent - SetTextureByName
                        // late-binds it once it reaches the inventory.
                        SHADER_DIAG("[Shader] texture '%s' for shader '%s' not found in '%s' (late binding)",
                                    texName, name, f->GetFilename());
                    }
                    else if(!tex->GetTexture())
                    {
                        SHADER_DIAG("[Shader] texture '%s' for shader '%s' found but empty in '%s' (late binding)",
                                    texName, name, f->GetFilename());
                    }
                    shader->SetTextureByName(param, texName, tex);
                }
                break;

            case Pure3D::Shader::INT_PARAM:
                {
                    if(!shader)
                        shader = new tShader(shaderName);

                    unsigned param = f->GetInt();
                    unsigned val = f->GetInt();

                    shader->SetInt(param, val);
                }
                break;

            case Pure3D::Shader::FLOAT_PARAM:
                {
                    if(!shader)
                        shader = new tShader(shaderName);

                    unsigned param = f->GetInt();
                    float val = f->GetFloat();

#ifdef RAD_GAMECUBE
                    // MKR - we are forcing the alpha compare threshold to a higher level
                    // to fix the problem with chainlink fences
                    if ( useHighAlphaThreshold && param == PDDI_SP_ALPHACOMPARE_THRESHOLD )
                    {
                        val = HIGH_ALPHA_THRESHOLD;
                    }
#endif

                    shader->SetFloat(param, val);
                }
                break;

            case Pure3D::Shader::COLOUR_PARAM:
                {
                    if(!shader)
                        shader = new tShader(shaderName);

                    unsigned param = f->GetInt();
                    unsigned val = f->GetInt();

                    if(param != PDDI_SP_AMBIENT)
                    {
                        shader->SetColour(param, pddiColour(val));
                    }

                    if(param == PDDI_SP_DIFFUSE)
                    {
                        shader->SetColour(PDDI_SP_AMBIENT, pddiColour(val));
                    }

                }
                break;

            case Pure3D::Shader::VECTOR_PARAM:
                {
                    if(!shader)
                        shader = new tShader(shaderName);

                    unsigned param = f->GetInt();

                    pddiVector v;
                    v.x = f->GetFloat();
                    v.y = f->GetFloat();
                    v.z = f->GetFloat();

                    shader->SetVector(param, v);
                }
                break;

            case Pure3D::Shader::MATRIX_PARAM:
                {
                    if(!shader)
                        shader = new tShader(shaderName);

                    unsigned param = f->GetInt();

                    pddiMatrix m;
                    f->GetData(&m, 16, tFile::DWORD);
                    shader->SetMatrix(param, m);
                }
                break;

        }

        f->EndChunk();
    }
    if(!shader)
        shader = new tShader(shaderName);

    // nv:  fix the solid chainlink fences
    if( foundEvilChainlink )
    {
        shader->SetFloat( PDDI_SP_MIPMAP_SHARPNESS, 0.0f );
    }
    shader->mTranslucent = HasTranslucency;
    shader->mVehicleGlass = glassTexture || IsVehicleGlassName(name);
    shader->SetName(name);
    return shader;
}


bool tShaderDefinitionLoader::CheckChunkID(unsigned i)
{
    return i == Pure3D::Shader::SHADER_DEFINITION;
}

tLoadStatus tShaderDefinitionLoader::Load(tChunkFile* f, tEntityStore* store)
{
    P3DASSERT(f->GetCurrentID() == Pure3D::Shader::SHADER_DEFINITION);

    char defName[256];
    f->GetString(defName);

    int size = f->GetInt();
    char* buffer = (char*)p3d::MallocTemp(size+1);
    f->GetData(buffer, size, tFile::BYTE);
    buffer[size] = 0;

    p3d::device->AddCustomShader(defName, buffer);

    p3d::FreeTemp(buffer);

    return LOAD_OK;
}

