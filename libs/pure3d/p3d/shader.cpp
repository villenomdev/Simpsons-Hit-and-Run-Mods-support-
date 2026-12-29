//=============================================================================
// Copyright (c) 2002 Radical Games Ltd.  All rights reserved.
//=============================================================================


#include "p3d/shader.hpp"
#include "constants/chunks.h"
#include "constants/chunkids.hpp"
#include "p3d/utility.hpp"
#include "p3d/chunkfile.hpp"
#include "p3d/texture.hpp"
#include <string.h>

// Round 33: p3d::printf is a no-op in release, so round 32's shader
// diagnostics never reached gamelog.txt on device. Route them through
// the game's diagnostic log (extern "C" in code/debug/gamelog.cpp,
// same libmain.so). Capped so a broken mod cannot flood the log.
extern "C" __attribute__((weak)) void GameLog_Recordf(const char* tag, const char* fmt, ...);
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

tShader::tShader() : nPendingTextures(0), pendingRetryCounter(0)
{
    shader = p3d::device->NewShader("simple");
    shader->AddRef();
}

tShader::tShader(const char* shaderName, char* definition)
    : nPendingTextures(0), pendingRetryCounter(0)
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
    // Round 34: record EVERY named texture, not only misses. Build 131
    // proved zone shaders bind successfully at parse (zero misses) yet
    // terrain draws white later, so the binding must be revalidated
    // at draw time against the currently resident inventory.
    if(texName && texName[0] && nPendingTextures < MAX_PENDING_TEXTURES)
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
    // Throttle: GetShader() is called per primgroup draw. Retry at
    // most every 32nd call; a texture that truly does not exist in
    // the mod then costs one hash lookup per 32 draws, not per draw.
    if((++pendingRetryCounter & 31) != 0)
        return;
    for(int i = 0; i < nPendingTextures; i++)
    {
        tTexture* tex = p3d::findAllSections<tTexture>(pendingTextures[i].name,
                                                       &AcceptUsableTexture, NULL);
        void* current = (tex && tex->GetTexture()) ? (void*)tex->GetTexture() : NULL;
        if(current && current != pendingTextures[i].bound)
        {
            SHADER_DIAG("[Shader] revalidated texture '%s' bound=%p current=%p",
                        pendingTextures[i].name, pendingTextures[i].bound, current);
            shader->SetTexture(pendingTextures[i].param, (pddiTexture*)current);
            pendingTextures[i].bound = current;
        }
        else if(!current && pendingTextures[i].bound)
        {
            // Bound texture no longer resident (section dumped). Keep
            // the old pointer value for comparison; log once by
            // clearing it, and bind NULL rather than a dangling GL id.
            SHADER_DIAG("[Shader] texture '%s' no longer resident bound=%p",
                        pendingTextures[i].name, pendingTextures[i].bound);
            shader->SetTexture(pendingTextures[i].param, NULL);
            pendingTextures[i].bound = NULL;
        }
    }
}

pddiShader* tShader::GetShader(void) const
{
    ResolvePendingTextures();
    return shader;
}

tShader::~tShader()
{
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

