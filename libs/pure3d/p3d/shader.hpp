//=============================================================================
// Copyright (c) 2002 Radical Games Ltd.  All rights reserved.
//=============================================================================


#ifndef _SHADER_HPP_
#define _SHADER_HPP_

#include <p3d/entity.hpp>
#include <p3d/loadmanager.hpp>
#include <pddi/pddi.hpp>
#include <p3d/texture.hpp>

class pddiShader;

class tShader : public tEntity
{
public:
    tShader();
    tShader(const char* shaderName, char* definition = NULL);

    // Round 32: resolves any texture that was missing at load time
    // before handing the shader out (late binding, see below).
    pddiShader* GetShader(void) const;

    const char* GetType(void) const {return shader->GetType();} 

    void  SetTexture(unsigned paramName, tTexture* v) {shader->SetTexture(paramName, v ? v->GetTexture() : NULL);}
    // Round 32 late binding: if v is NULL (or has no pddi texture yet)
    // remember the texture name and retry resolution in GetShader()
    // instead of binding NULL forever. Zone files reference most of
    // their textures from the TERRA bank in another inventory section;
    // a one-shot miss at parse time rendered terrain/buildings white
    // for the whole mission with no way to recover.
    void  SetTextureByName(unsigned paramName, const char* texName, tTexture* v);
    // Round 44: keep video textures (VideoTextureSupport) alive for
    // the shader's lifetime; released in the destructor.
    bool  AddVideoTexture(tTexture* v);
    void  SetInt(unsigned paramName, int v) {shader->SetInt(paramName, v);}
    void  SetFloat(unsigned paramName, float v) {shader->SetFloat(paramName, v);}
    void  SetColour(unsigned paramName, pddiColour v) {shader->SetColour(paramName, v);}
    void  SetVector(unsigned paramName, const pddiVector& v) {shader->SetVector(paramName, v);}
    void  SetMatrix(unsigned paramName, const pddiMatrix& v) {shader->SetMatrix(paramName, v);}

    bool mTranslucent;
    // Round 106: authored as vehicle glass (shader or base texture
    // name contains glass/window/windshield/windsheild), marked at
    // load time while the name string still exists. Release builds
    // strip entity names (GetName() == "NO_NAME_TEXT"), so matching
    // by name at draw time found zero glass shaders on every car.
    bool mVehicleGlass;
protected:
    ~tShader();
    pddiShader* shader;

private:
    struct PendingTexture
    {
        unsigned param;
        char     name[128];
        // Round 34: bound pddi texture at last validation. Kept for
        // pointer comparison only; never dereferenced, so a texture
        // freed by a section dump cannot be called through.
        void*    bound;
    };
    static const int MAX_PENDING_TEXTURES = 4;
    mutable PendingTexture pendingTextures[MAX_PENDING_TEXTURES];
    mutable int            nPendingTextures;
    mutable unsigned       pendingRetryCounter;
    static const int MAX_VIDEO_TEXTURES = 4;
    tTexture* videoTextures[MAX_VIDEO_TEXTURES];
    int       nVideoTextures;
    void ResolvePendingTextures(void) const;

};

class tShaderLoader : public tSimpleChunkHandler
{
public:
    tShaderLoader();
    tEntity* LoadObject(tChunkFile* file, tEntityStore* store);

protected:
    ~tShaderLoader() {}

};

class tShaderDefinitionLoader : public tChunkHandler
{
public:
    bool CheckChunkID(unsigned);
    tLoadStatus Load(tChunkFile* file, tEntityStore* store);

protected:
    ~tShaderDefinitionLoader() {}

};

#endif

