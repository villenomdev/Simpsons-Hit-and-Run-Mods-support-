//=============================================================================
// Copyright (c) 2002 Radical Games Ltd.  All rights reserved.
//=============================================================================

#include <pddi/gles/gl.hpp>
#include <pddi/gles/glcon.hpp>
#include <pddi/gles/gldev.hpp>
#include <pddi/gles/gldisplay.hpp>
#include <pddi/gles/gltex.hpp>
#include <pddi/gles/glmat.hpp>
#include <pddi/gles/glprog.hpp>

#include <pddi/base/debug.hpp>
#include <math.h>
#include <string.h>
#include <SDL.h>
#include <vector>

#include <microprofile.h>

// Round 40/41: draw-time GL state was never logged at the white
// moment; count-based caps exhausted in the frontend/m7sd. Round 41
// logs first draw per material uid / first Display per prim buffer.
extern "C" __attribute__((weak)) void GameLog_Recordf(const char* tag, const char* fmt, ...);
static int s_drawDiagCall = 0;
static int s_drawDiagLoggedLit = 0;
static int s_drawDiagLoggedUnlit = 0;
// Round 42: uid is a version stamp (mutated materials churn it) and
// firstForBuffer burned 94.5% of the round 41 cap before l2z1 loaded.
// Dedup by (material ptr, texture ptr) identity, with a separate
// budget for unlit (terrain) draws so lit props cannot starve it.
static unsigned long long s_seenDrawKey[16384]; // 0 = empty

// Round 55: the round-41/46 state verification only checked
// program, blend enable, depth mask and polygon offset. A
// cached material could still draw with stale blend factors
// or a stale bound texture left by another material/pass.
// Compare those too; alphaBlendTable lives in glmat.cpp.
extern GLenum alphaBlendTable[8][3];
static bool MaterialStateMismatch(pglContext* context, const pglTextureEnv* env,
                                  pglProgram* expected, pglProgram* current)
{
    if(current != expected)
        return true;
    bool blendOn = glIsEnabled(GL_BLEND) == GL_TRUE;
    bool blendWanted = env->alphaBlendMode != PDDI_BLEND_NONE;
    if(blendOn != blendWanted)
        return true;
    if(blendWanted)
    {
        int mode = (int)env->alphaBlendMode;
        if(mode < 0) mode = 0;
        if(mode > 7) mode = 7;
        GLint eq = 0, src = 0, dst = 0;
        glGetIntegerv(GL_BLEND_EQUATION_RGB, &eq);
        glGetIntegerv(GL_BLEND_SRC_RGB, &src);
        glGetIntegerv(GL_BLEND_DST_RGB, &dst);
        if(eq != (GLint)alphaBlendTable[mode][0]
           || src != (GLint)alphaBlendTable[mode][1]
           || dst != (GLint)alphaBlendTable[mode][2])
            return true;
    }
    GLboolean depthMask = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
    bool depthWanted = (env->alphaBlendMode != PDDI_BLEND_NONE
                        && env->texture && env->texture->IsVideoTexture())
        ? false : context->GetZWrite();
    if((depthMask == GL_TRUE) != depthWanted)
        return true;
    if(glIsEnabled(GL_POLYGON_OFFSET_FILL) == GL_TRUE)
        return true;
    if(env->texture && env->texture->GetValid() && env->texture->GetGLTexture())
    {
        GLint bound = 0;
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
        if(bound != (GLint)env->texture->GetGLTexture())
            return true;
    }
    return false;
}

// vertex arrays rendering
GLenum primTypeTable[5] =
{
    GL_TRIANGLES, //PDDI_PRIM_TRIANGLES
    GL_TRIANGLE_STRIP, //PDDI_PRIM_TRISTRIP
    GL_LINES, //PDDI_PRIM_LINES
    GL_LINE_STRIP, // PDDI_PRIM_LINESTRIP
    GL_POINTS, //PDDI_PRIM_POINTS
};

static inline void FillGLColour(pddiColour c, float* f)
{
    f[0] = float(c.Red()) / 255;
    f[1] = float(c.Green()) / 255;
    f[2] = float(c.Blue()) / 255;
    f[3] = float(c.Alpha()) / 255;
}

// extensions
class pglExtContext : public pddiExtGLContext 
{
public:
    pglExtContext(pglDisplay* d) : display(d) {}

    void BeginContext()
    {
        display->BeginContext();
    }

    void EndContext()
    {
        display->EndContext();
    }

private:
    pglDisplay* display;
};

class pglExtGamma : public pddiExtGammaControl
{
public:
    pglExtGamma(pglDisplay* d) { display = d;}

    void SetGamma(float r, float g, float b)     {display->SetGamma(r,g,b);}
    void GetGamma(float *r, float *g, float *b)  {display->GetGamma(r,g,b);}

protected:
    pglDisplay* display;
};

pglContext::pglContext(pglDevice* dev, pglDisplay* disp) : pddiBaseContext((pddiDisplay*)disp,(pddiDevice*)dev)
{
    device = dev;
    display = disp;
    currentProgram = nullptr;

    device->AddRef();
    display->AddRef();
    disp->SetContext(this);

    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTexSize);
    DefaultState();
    contextID = 0;

    extContext = new pglExtContext(display);
    extGamma = new pglExtGamma(display);

#ifdef RAD_CG
    CGprogram vertexShader = pglProgram::CompileShader(GL_VERTEX_SHADER,
        "typedef struct {\n"
        "    int enabled;\n"
        "    float4 position;\n"
        "    float4 colour;\n"
        "    float3 attenuation;\n"
        "} LightParams;\n"

        "float3 direction(float4 p1, float4 p2) { return normalize(p2.xyz * sign(p1.w) - p1.xyz * sign(p2.w)); }\n"
        "float power(float x, float y) { return y != 0.0 ? pow(x,y) : 1.0; }\n"
        "float product(float3 x, float3 y) { return max(dot(x,y), 0.0); }\n"

        "void main(float3 position      : ATTR0,\n"
        "          float3 normal        : ATTR1,\n"
        "          float2 texcoord      : ATTR2,\n"
        "          float4 color         : ATTR3,\n"
        "          out float4 oPosition : POSITION,\n"
        "          out float2 tc        : TEXCOORD0,\n"
        "          out float2 envtc     : TEXCOORD1,\n"
        "          out float4 cpri      : COLOR0,\n"
        "          out float4 csec      : COLOR1,\n"
        "          uniform float4x4 projection,\n"
        "          uniform float4x4 modelview,\n"
        "          uniform float4x4 normalmatrix,\n"
        "          uniform float4 acs,\n"
        "          uniform float4 acm,\n"
        "          uniform float4 dcm,\n"
        "          uniform float4 scm,\n"
        "          uniform float4 ecm,\n"
        "          uniform float srm,\n"
        "          uniform LightParams lights[" PDDI_STRINGIZE( PDDI_MAX_LIGHTS ) "]) {\n"
        "    float4 V = mul(modelview, float4(position, 1.0));\n"
        "    float3 n = normalize(mul(float3x3(normalmatrix), normal));\n"

        "    float3 diff = ecm.rgb + acm.rgb * acs.rgb;\n"
        "    float3 spec = float3(0.0);\n"
        "    for (int i = 0; i < " PDDI_STRINGIZE(PDDI_MAX_LIGHTS) "; i++) {\n"
        "        if (lights[i].enabled == 0) continue;\n"

        "        float3 VP = direction(V, lights[i].position);\n"
        "        float f = product(n,VP) != 0.0 ? 1.0 : 0.0;\n"
        "        float3 h = normalize(VP + float3(0.0, 0.0, 1.0));\n"

        "        float3 k = lights[i].attenuation;\n"
        "        float d = distance(V.xyz, lights[i].position.xyz);\n"
        "        float att = lights[i].position.w != 0.0 ? 1.0 / (k[0] + k[1] * d + k[2] * d * d) : 1.0;\n"

        "        diff += att * product(n,VP) * dcm.rgb * lights[i].colour.rgb;\n"
        "        spec += att * f * power(product(n,h),srm) * scm.rgb * lights[i].colour.rgb;\n"
        "    }\n"

        "    tc = texcoord;\n"
        "    { float3 en = normalize(mul(float3x3(normalmatrix), normal));"
        "      float3 er = reflect(normalize(V.xyz), en);"
        "      envtc = float2(0.5 + 0.5 * er.x, 0.5 - 0.5 * er.y); }\n"
        "    cpri = color * float4(diff, dcm.a);\n"
        "    csec = float4(spec, 0.0);\n"
        "    oPosition = mul(projection, V);\n"
        "}\n"
    );

    CGprogram fragmentShader = pglProgram::CompileShader( GL_FRAGMENT_SHADER,
        "void main(float2 tc        : TEXCOORD0,\n"
        "          float4 cpri      : COLOR0,\n"
        "          float4 csec      : COLOR1,\n"
        "          out float4 color : COLOR) {\n"
        "    color = cpri + csec;\n"
        "}\n"
    );

    CGprogram textureShader = pglProgram::CompileShader(GL_FRAGMENT_SHADER,
        "void main(float2 tc : TEXCOORD0,\n"
        "          float4 cpri : COLOR0,\n"
        "          float4 csec : COLOR1,\n"
        "          out float4 color : COLOR,\n"
        "          uniform sampler2D tex) {\n"
        "    color = tex2D(tex, tc) * cpri + csec;\n"
        "}\n"
    );

    CGprogram alphaTestShader = pglProgram::CompileShader(GL_FRAGMENT_SHADER,
        "void main(float2 tc : TEXCOORD0,\n"
        "          float4 cpri : COLOR0,\n"
        "          float4 csec : COLOR1,\n"
        "          out float4 color : COLOR,\n"
        "          uniform float alpharef,\n"
        "          uniform sampler2D tex) {\n"
        "    float4 c = tex2D(tex, tc) * cpri + csec;\n"
        "    if (c.a < alpharef) discard;\n"
        "    color = c;\n"
        "}\n"
    );
#else
    GLuint vertexShader = pglProgram::CompileShader(GL_VERTEX_SHADER,
        "precision highp float;\n"

        "attribute vec3 position;\n"
        "attribute vec3 normal;\n"
        "attribute vec2 texcoord;\n"
        "attribute vec4 color;\n"

        "uniform mat4 projection;\n"
        "uniform mat4 modelview;\n"
        "uniform mat4 normalmatrix;\n"

        // Lights
        "uniform struct LightParams {\n"
        "    int enabled;\n"
        "    vec4 position;\n"
        "    vec4 colour;\n"
        "    vec3 attenuation;\n"
        "} lights[" PDDI_STRINGIZE(PDDI_MAX_LIGHTS) "];\n"

        // Scene
        "uniform vec4 acs;\n"

        // Material
        "uniform vec4 acm;\n"
        "uniform vec4 dcm;\n"
        "uniform vec4 scm;\n"
        "uniform vec4 ecm;\n"
        "uniform float srm;\n"

        #ifdef RAD_ANDROID
        // Indica si el material debe recibir iluminación.
        "uniform int lit;\n"
        #endif

        "varying vec2 tc;\n"
        "varying vec2 envtc;\n"
        "varying vec4 cpri;\n"
        "varying vec4 csec;\n"

        "vec3 direction(vec4 p1, vec4 p2) { return normalize(p2.xyz * sign(p1.w) - p1.xyz * sign(p2.w)); }\n"
        "float power(float x, float y) { return y != 0.0 ? pow(x,y) : 1.0; }\n"
        "float product(vec3 x, vec3 y) { return max(dot(x,y), 0.0); }\n"

                "void main() {\n"
                "    vec4 V = modelview * vec4(position, 1.0);\n"
                 

    #ifdef RAD_ANDROID
            "    vec3 diff;\n"
    #else
            "    vec3 n = normalize(mat3(normalmatrix) * normal);\n"
            "    vec3 diff = ecm.rgb + acm.rgb * acs.rgb;\n"
    #endif

            "    vec3 spec = vec3(0.0);\n"

    #ifdef RAD_ANDROID
            // Los materiales no iluminados deben conservar directamente
            // el color del vértice, sin luz ambiental, difusa o especular.
            "    if (lit == 0) {\n"
            "        diff = vec3(1.0);\n"
            "    } else {\n"
            "        vec3 n = normalize(mat3(normalmatrix) * normal);\n"
            "        diff = ecm.rgb + acm.rgb * acs.rgb;\n"
    #endif

            "        for (int i = 0; i < " PDDI_STRINGIZE(PDDI_MAX_LIGHTS) "; i++) {\n"
            "            if (lights[i].enabled == 0) continue;\n"

            "            vec3 VP = direction(V, lights[i].position);\n"
            "            float f = product(n,VP) != 0.0 ? 1.0 : 0.0;\n"
            "            vec3 h = normalize(VP + vec3(0.0, 0.0, 1.0));\n"

            "            vec3 k = lights[i].attenuation;\n"
            "            float d = distance(V.xyz, lights[i].position.xyz);\n"
            "            float att = lights[i].position.w != 0.0 ? 1.0 / (k[0] + k[1] * d + k[2] * d * d) : 1.0;\n"

            "            diff += att * product(n,VP) * dcm.rgb * lights[i].colour.rgb;\n"
            "            spec += att * f * power(product(n,h),srm) * scm.rgb * lights[i].colour.rgb;\n"
            "        }\n"

        #ifdef RAD_ANDROID
                // Visibility floor for lit materials in dark scenes.
                // Scale the whole colour up instead of clamping each
                // channel: a per-channel max() desaturates untextured
                // diffuse-colour materials (e.g. a yellow 'yellow'
                // character shader becomes neutral grey at exactly
                // the floor value), while scaling preserves the hue.
                // Black materials (diff == 0) stay black.
                "        float diffMax = max(max(diff.r, diff.g), diff.b);\n"
                "        if (diffMax > 0.001 && diffMax < 0.35) {\n"
                "            diff *= 0.35 / diffMax;\n"
                "        }\n"
                "    }\n"
        #endif

        "    tc = texcoord;\n"
        // Environment reflection coords, mirroring DX8
        // D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR + texture matrix
        // (u = 0.5 + 0.5*rx, v = 0.5 - 0.5*ry).
        "    { vec3 en = normalize(mat3(normalmatrix) * normal);\n"
        "      vec3 er = reflect(normalize(V.xyz), en);\n"
        "      envtc = vec2(0.5 + 0.5 * er.x, 0.5 - 0.5 * er.y); }\n"
        "    cpri = color * vec4(diff, dcm.a);\n"
        "    csec = vec4(spec, 0.0);\n"
        "    gl_Position = projection * V;\n"
        "}\n"
    );

    GLuint fragmentShader = pglProgram::CompileShader( GL_FRAGMENT_SHADER,
        "precision mediump float;\n"
        "varying vec2 tc;\n"
        "varying vec2 envtc;\n"
        "varying vec4 cpri;\n"
        "varying vec4 csec;\n"

        "void main() {\n"
        "    gl_FragColor = cpri + csec;\n"
        "}\n"
    );

    GLuint textureShader = pglProgram::CompileShader(GL_FRAGMENT_SHADER,
        "precision mediump float;\n"
        "varying vec2 tc;\n"
        "varying vec2 envtc;\n"
        "varying vec4 cpri;\n"
        "varying vec4 csec;\n"

        "uniform sampler2D tex;\n"
        "uniform sampler2D refl;\n"
        "uniform vec4 envblend;\n"

        "void main() {\n"
        "    vec4 c = texture2D(tex, tc) * cpri + csec;\n"
        // Round 41: terrain has no normal, envtc comes from
        // normalize(0) (UB); NaN * 0 envblend is still NaN on some
        // drivers. Skip the sample entirely when envblend is zero.
        "    if (dot(envblend.rgb, envblend.rgb) > 0.0) { c.rgb += texture2D(refl, envtc).rgb * envblend.rgb; }\n"
        "    gl_FragColor = c;\n"
        "}\n"
    );

    GLuint alphaTestShader = pglProgram::CompileShader(GL_FRAGMENT_SHADER,
        "precision mediump float;\n"
        "varying vec2 tc;\n"
        "varying vec2 envtc;\n"
        "varying vec4 cpri;\n"
        "varying vec4 csec;\n"

        "uniform float alpharef;\n"
        "uniform sampler2D tex;\n"
        "uniform sampler2D refl;\n"
        "uniform vec4 envblend;\n"

        "void main() {\n"
        "    vec4 c = texture2D(tex, tc) * cpri + csec;\n"
        // Round 41: terrain has no normal, envtc comes from
        // normalize(0) (UB); NaN * 0 envblend is still NaN on some
        // drivers. Skip the sample entirely when envblend is zero.
        "    if (dot(envblend.rgb, envblend.rgb) > 0.0) { c.rgb += texture2D(refl, envtc).rgb * envblend.rgb; }\n"
        "    if (c.a < alpharef) discard;\n"
        "    gl_FragColor = c;\n"
        "}\n"
    );
#endif

    colorProgram = pglProgram::CreateProgram(vertexShader, fragmentShader);

    textureProgram = pglProgram::CreateProgram(vertexShader, textureShader);

    alphaTestProgram = pglProgram::CreateProgram(vertexShader, alphaTestShader);

    // Don't leak shaders
#ifdef RAD_CG
    cgDestroyProgram(vertexShader);
    cgDestroyProgram(fragmentShader);
    cgDestroyProgram(textureShader);
    cgDestroyProgram(alphaTestShader);
#else
    glDeleteShader(vertexShader);
    glDeleteShader(fragmentShader);
    glDeleteShader(textureShader);
    glDeleteShader(alphaTestShader);
#endif

    defaultShader = new pglMat(this);
    defaultShader->AddRef();
    SetShaderProgram(colorProgram);
}

pglContext::~pglContext()
{
    defaultShader->Release();
    currentProgram->Release();
    colorProgram->Release();
    textureProgram->Release();
    alphaTestProgram->Release();

    delete extContext;
    delete extGamma;

    display->SetContext(NULL);
    display->Release();
    device->Release();
}

// frame synchronisation
void pglContext::BeginFrame()
{
    pddiBaseContext::BeginFrame();

    // Round 40: the material cache (uid == currentUID) skips SetPass
    // entirely, so any GL state changed outside SetMaterial (FMV,
    // GUI, loading, shadow wash) leaves a stale program/texture bound
    // for the next draw of the same material. GLES never cleared it
    // (DX8 does). Clear once per frame; first draw re-sets state.
    pddiBaseShader::ClearCurrentShader();
    glDisable(GL_POLYGON_OFFSET_FILL); // round 46: no offset leak across frames
    glDepthMask(GL_TRUE); // round 55: no depth-mask leak across frames

    SDL_GL_SetSwapInterval(display->GetForceVSync() ? 1 : 0);

    if(display->HasReset())
    {
        contextID++;

        glEnable(GL_CULL_FACE);
        glCullFace(GL_FRONT);
#ifndef RAD_VITAGL
        glEnable(GL_DITHER);
#endif

        SyncState(0xffffffff);
    }

    projection.Identity();
}

void pglContext::EndFrame()
{
    pddiBaseContext::EndFrame();
}

// buffer clearing
void pglContext::Clear(unsigned bufferMask)
{
    pddiBaseContext::Clear(bufferMask);

    int myClearMask = 0;
    myClearMask |= (bufferMask & PDDI_BUFFER_COLOUR) ? GL_COLOR_BUFFER_BIT : 0;
    myClearMask |= (bufferMask & PDDI_BUFFER_DEPTH) ? GL_DEPTH_BUFFER_BIT : 0;
    //myClearMask |= (bufferMask & PDDI_BUFFER_STENCIL) ? GL_STENCIL_BUFFER_BIT : 0;

    glClearDepthf(state.viewState->clearDepth);
    glClearColor(float(state.viewState->clearColour.Red())/255.0f, 
                     float(state.viewState->clearColour.Green())/255.0f, 
                     float(state.viewState->clearColour.Blue())/255.0f,
                     float(state.viewState->clearColour.Alpha())/255.0f);
    glClearStencil(state.viewState->clearStencil);
    // Round 46: glClear respects the depth writemask; a frame
    // ending on a video material left it false and the next
    // depth clear silently did nothing.
    GLboolean depthMask = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
    if(myClearMask & GL_DEPTH_BUFFER_BIT)
        glDepthMask(GL_TRUE);
    glClear(myClearMask);
    glDepthMask(depthMask);
}

void pglContext::SetupHardwareProjection(void)
{
    switch(state.viewState->projectionMode)
    {
        case PDDI_PROJECTION_DEVICE :
            projection.Identity();
            projection.SetOrthographic(0, display->GetWidth(),
                      display->GetHeight(), 0,
                      (state.viewState->camera.nearPlane),(state.viewState->camera.farPlane));
            glViewport(0, 0, display->GetWidth(), display->GetHeight());
            break;

        case PDDI_PROJECTION_ORTHOGRAPHIC :
            projection.Identity();
            projection.SetOrthographic(-0.5,  0.5,
                      -((1/state.viewState->camera.aspect)/2),  ((1/state.viewState->camera.aspect)/2),
                      (state.viewState->camera.nearPlane),(state.viewState->camera.farPlane));
            glViewport(int(state.viewState->viewWindow.left * display->GetWidth()), 
                              int((1.0f - state.viewState->viewWindow.bottom) * display->GetHeight() ),
                              int((state.viewState->viewWindow.right - state.viewState->viewWindow.left) * display->GetWidth()), 
                              int((state.viewState->viewWindow.bottom - state.viewState->viewWindow.top) * display->GetHeight()));
            break;

        case PDDI_PROJECTION_PERSPECTIVE :
            projection.Identity();
            projection.SetPerspective(state.viewState->camera.fov,state.viewState->camera.aspect,state.viewState->camera.nearPlane,state.viewState->camera.farPlane);
            glViewport(int(state.viewState->viewWindow.left * display->GetWidth()), 
                            int((1.0f - state.viewState->viewWindow.bottom) * display->GetHeight() ),
                            int((state.viewState->viewWindow.right - state.viewState->viewWindow.left) * display->GetWidth()), 
                            int((state.viewState->viewWindow.bottom - state.viewState->viewWindow.top) * display->GetHeight()));
            break;
        default:
            PDDIASSERTMSG(0, "Bad projection mode","");
            break;
    }

    if(currentProgram)
        currentProgram->SetProjectionMatrix(&projection);
}

void pglContext::LoadHardwareMatrix(pddiMatrixType id)
{
    switch(id)
    {
        case PDDI_MATRIX_MODELVIEW :
        {
            if(currentProgram)
                currentProgram->SetModelViewMatrix(state.matrixStack[id]->Top());
        }
        break;
        default :
            PDDIASSERTMSG(0, "Invalid matrix load","");
            break;
    }
}

// viewport clipping
void pglContext::SetScissor(pddiRect* rect)
{
    pddiBaseContext::SetScissor(rect);
    if(!rect)
    {
        glDisable(GL_SCISSOR_TEST);
    }
    else
    {
        glScissor(rect->left, display->GetHeight() - rect->bottom, rect->right - rect->left, rect->bottom - rect->top);
        glEnable(GL_SCISSOR_TEST);
    }
}

#include <vector>
class pglPrimStream : public pddiPrimStream
{
public:
    std::vector<pddiVector> coords;
    std::vector<pddiVector> normals;
    std::vector<GLubyte> colours;
    std::vector<pddiVector2> uvs;

    GLenum primitive;
    unsigned vertexType;

    void Coord(float x, float y, float z)  
    {
        coords.push_back( pddiVector{ x, y, z } );
    }

    void Normal(float x, float y, float z) 
    {
        normals.push_back( pddiVector{ x, y, z } );
    }

    void Colour(pddiColour colour, int channel = 0)
    {
        colours.push_back( colour.Red() );
        colours.push_back( colour.Green() );
        colours.push_back( colour.Blue() );
        colours.push_back( colour.Alpha() );
    }

    void UV(float u, float v, int channel = 0) 
    { 
        if(channel == 0)
        {
            uvs.push_back( pddiVector2{ u, v } );
        }
    }

    void Specular(pddiColour colour) 
    {
        //
    }

    void Vertex(pddiVector* v, pddiColour c) 
    {
        colours.push_back( c.Red() );
        colours.push_back( c.Green() );
        colours.push_back( c.Blue() );
        colours.push_back( c.Alpha() );
        coords.push_back( *v );
    }

    void Vertex(pddiVector* v, pddiVector* n)
    {
        normals.push_back( *n );
        coords.push_back( *v );
    }

    void Vertex(pddiVector* v, pddiVector2* uv)
    {
        uvs.push_back( *uv );
        coords.push_back( *v );
    }

    void Vertex(pddiVector* v, pddiColour c, pddiVector2* uv)
    {
        colours.push_back( c.Red() );
        colours.push_back( c.Green() );
        colours.push_back( c.Blue() );
        colours.push_back( c.Alpha() );
        uvs.push_back( *uv );
        coords.push_back( *v );
    }

    void Vertex(pddiVector* v, pddiVector* n, pddiVector2* uv)
    {
        normals.push_back( *n );
        uvs.push_back( *uv );
        coords.push_back( *v );
    }

} thePrimStream;

pddiPrimStream* pglContext::BeginPrims(pddiShader* mat, pddiPrimType primType, unsigned vertexType, int vertexCount, unsigned pass)
{
    if(!mat)
        mat = defaultShader;

    pddiBaseContext::BeginPrims(mat, primType, vertexType, vertexCount);
    pddiBaseShader* material = (pddiBaseShader*)mat;
    ADD_STAT( PDDI_STAT_MATERIAL_OPS, !material->IsCurrent() );
    material->SetMaterial();
    // Round 46: BeginPrims (blob shadows, fades, headlight glow)
    // had no state verification at all; a cached material could
    // draw with program/blend/depth-mask changed outside it.
    {
        const pglTextureEnv* env = ((pglMat*)material)->GetTexEnv();
        pglProgram* expected = env->texture
            ? (env->alphaTest ? alphaTestProgram : textureProgram)
            : colorProgram;
        if(MaterialStateMismatch(this, env, expected, currentProgram))
            ((pglMat*)material)->SetPass(0);
    }
    thePrimStream.primitive = primTypeTable[primType];
    thePrimStream.vertexType = vertexType;
    return &thePrimStream;
}

void pglContext::EndPrims(pddiPrimStream* stream)
{
    MICROPROFILE_SCOPEI("SRR2", "pglContext::EndPrims", MP_RED);

    pddiBaseContext::EndPrims(stream);
    pglPrimStream* glstream = (pglPrimStream*)stream;

    glBindVertexArrayOES( 0 );
    glBindBuffer( GL_ARRAY_BUFFER, 0 );
    glBindBuffer( GL_ELEMENT_ARRAY_BUFFER, 0 );
    glEnableVertexAttribArray( 0 );
    glVertexAttribPointer( 0, 3, GL_FLOAT, GL_FALSE, 0, glstream->coords.data() );

    if( !glstream->normals.empty() )
    {
        glEnableVertexAttribArray( 1 );
        glVertexAttribPointer( 1, 3, GL_FLOAT, GL_FALSE, 0, glstream->normals.data() );
    }
    else
    {
        glDisableVertexAttribArray( 1 );
        glVertexAttrib3f( 1, 0.0f, 0.0f, 0.0f );
    }

    if( !glstream->uvs.empty() )
    {
        glEnableVertexAttribArray( 2 );
        glVertexAttribPointer( 2, 2, GL_FLOAT, GL_FALSE, 0, glstream->uvs.data() );
    }
    else
    {
        glDisableVertexAttribArray( 2 );
        glVertexAttrib2f( 2, 0.0f, 0.0f );
    }

    if( !glstream->colours.empty() )
    {
        glEnableVertexAttribArray( 3 );
        glVertexAttribPointer( 3, 4, GL_UNSIGNED_BYTE, GL_TRUE, 0, glstream->colours.data() );
    }
    else
    {
        glDisableVertexAttribArray( 3 );
        glVertexAttrib4f( 3, 1.0f, 1.0f, 1.0f, 1.0f );
    }

    glDrawArrays( glstream->primitive, 0, glstream->coords.size() );

    glstream->coords.clear();
    glstream->normals.clear();
    glstream->colours.clear();
    glstream->uvs.clear();
}

class pglPrimBufferStream : public pddiPrimBufferStream
{
public:
    pglPrimBuffer* buffer;

    pglPrimBufferStream(pglPrimBuffer* b)
    {
        buffer = b;
    }

    void Next(void)  
    {
        if(buffer->coord)
            buffer->coord = (float*)((char*)buffer->coord + buffer->stride);

        if(buffer->normal)
            buffer->normal = (float*)((char*)buffer->normal + buffer->stride);

        if(buffer->uv)
            buffer->uv = (float*)((char*)buffer->uv + buffer->stride);

        if(buffer->colour)
            buffer->colour += buffer->stride;

        buffer->total++;
        PDDIASSERT(buffer->total <= buffer->allocated);
    }

    void Position(float x, float y, float z)  
    { 
        buffer->coord[0] = x;
        buffer->coord[1] = y;
        buffer->coord[2] = z;
        Next();
    }

    void Normal(float x, float y, float z) 
    { 
        buffer->normal[0] = x;
        buffer->normal[1] = y;
        buffer->normal[2] = z;
    }

    void Colour(pddiColour colour, int channel = 0)         
    {
        // HBW: Multiple CBVs not yet implemented.  For now just ignore channel.
        buffer->colour[0] = colour.Red();
        buffer->colour[1] = colour.Green();
        buffer->colour[2] = colour.Blue();
        buffer->colour[3] = colour.Alpha();
    }

    void TexCoord1(float u, int channel = 0) {}

    void TexCoord2(float u, float v, int channel = 0) 
    { 
        if(channel == 0)
        {
            buffer->uv[0] = u;
            buffer->uv[1] = v;
        }
    }

    void TexCoord3(float u, float v, float s, int channel = 0) {}
    void TexCoord4(float u, float v, float s, float t, int channel = 0) {}

    void Specular(pddiColour colour) 
    {
        //
    }

    void SkinIndices(unsigned, unsigned, unsigned, unsigned)
    {
    }

    void SkinWeights(float, float, float)
    {
    }

    void Vertex(pddiVector* v, pddiColour c) 
    {
        buffer->colour[0] = c.Red();
        buffer->colour[1] = c.Green();
        buffer->colour[2] = c.Blue();
        buffer->colour[3] = c.Alpha();
        buffer->coord[0] = v->x;
        buffer->coord[1] = v->y;
        buffer->coord[2] = v->z;
        Next();
    }

    void Vertex(pddiVector* v, pddiVector* n)
    {
        buffer->normal[0] = n->x;
        buffer->normal[1] = n->y;
        buffer->normal[2] = n->z;
        buffer->coord[0] = v->x;
        buffer->coord[1] = v->y;
        buffer->coord[2] = v->z;
        Next();
    }

    void Vertex(pddiVector* v, pddiVector2* uv)
    {
        buffer->uv[0] = uv->u;
        buffer->uv[1] = uv->v;
        buffer->coord[0] = v->x;
        buffer->coord[1] = v->y;
        buffer->coord[2] = v->z;
        Next();
    }

    void Vertex(pddiVector* v, pddiColour c, pddiVector2* uv)
    {
        buffer->colour[0] = c.Red();
        buffer->colour[1] = c.Green();
        buffer->colour[2] = c.Blue();
        buffer->colour[3] = c.Alpha();
        buffer->uv[0] = uv->u;
        buffer->uv[1] = uv->v;
        buffer->coord[0] = v->x;
        buffer->coord[1] = v->y;
        buffer->coord[2] = v->z;
        Next();
    }

    void Vertex(pddiVector* v, pddiVector* n, pddiVector2* uv)
    {
        buffer->normal[0] = n->x;
        buffer->normal[1] = n->y;
        buffer->normal[2] = n->z;
        buffer->uv[0] = uv->u;
        buffer->uv[1] = uv->v;
        buffer->coord[0] = v->x;
        buffer->coord[1] = v->y;
        buffer->coord[2] = v->z;
        Next();
    }

    bool CheckMemImageVersion(int version) { return false; }
    void* GetMemImagePtr()                 { return NULL; }
    unsigned GetMemImageLength()           { return 0; }

};

pglPrimBuffer::pglPrimBuffer(pglContext* c, pddiPrimType type, unsigned vertexFormat, int nVertex, int nIndex) : context(c)
{
    stream = new pglPrimBufferStream(this);

    total = allocated = stride = nStrips = 0;
    coord = normal = uv = NULL;
    colour = NULL;
    strips = NULL;
    indices = NULL;

    valid = false;
    vertexBuffer = indexBuffer = vertexArray = 0;

    primType = type;
    vertexType = vertexFormat;

    allocated = nVertex;
    
    stride = 36;

    mem = stride * nVertex;
    buffer = new unsigned char[mem];
    // Round 41: a partial vertex list must not upload heap garbage
    // as UV/colour (white 0xFF colour region is one white suspect).
    memset(buffer, 0, mem);
    bufferContextID = 0;

    unsigned char* ptr = buffer;
    coord = (float*)ptr;
    ptr += 12;
    
    if(vertexFormat & PDDI_V_NORMAL)
    {
        normal = (float*)ptr;
        ptr += 12;
    }
    
    if(vertexFormat & 0xf)
    {
        uv = (float*)ptr;
        ptr += 8;
    }
    
    if(vertexFormat & PDDI_V_COLOUR)
    {
        colour = ptr;
        ptr += 4;
    }

    indexCount = nIndex;
    hasIndices = false;
    indices = NULL;
    if(indexCount) 
    {
        indices = new unsigned short[indexCount];
        for(unsigned int i = 0; i < indexCount; i++)
        {
            indices[i] = (unsigned short)i;
        }
    }

    nStrips = 0;
    strips = NULL;

    context->ADD_STAT(PDDI_STAT_BUFFERED_COUNT, 1);
    context->ADD_STAT(PDDI_STAT_BUFFERED_ALLOC, mem / 1024.0f);
}

pglPrimBuffer::~pglPrimBuffer()
{
    delete stream;

    delete [] strips;
    delete [] indices;
    delete [] buffer;

    context->ADD_STAT(PDDI_STAT_BUFFERED_COUNT, -1);
    context->ADD_STAT(PDDI_STAT_BUFFERED_ALLOC, -mem / 1024.0f);

    // Round 41: ids from a dead context may name live objects in
    // the current one; only delete when still in that context.
    if(context && context->contextID == bufferContextID)
    {
        GLuint buffers[] = { vertexBuffer, indexBuffer };
        glDeleteBuffers(2, buffers);
        glDeleteVertexArraysOES(1, &vertexArray);
    }
}

pddiPrimBufferStream* pglPrimBuffer::Lock()
{
    total = 0;
    return stream;
}

void pglPrimBuffer::Unlock(pddiPrimBufferStream* stream)
{
    if(coord)
        coord = (float*)((char*)coord - total * stride);

    if(normal)
        normal = (float*)((char*)normal - total * stride);

    if(uv)
        uv = (float*)((char*)uv - total * stride);

    if(colour)
        colour -= total * stride;

    valid = false;
}

unsigned char* pglPrimBuffer::LockIndexBuffer()
{
    PDDIASSERT(0);
    return NULL;
}

void pglPrimBuffer::UnlockIndexBuffer(int count)
{
    PDDIASSERT(0);
}

void pglPrimBuffer::SetIndices(unsigned short* i, int count)
{
    PDDIASSERT(count <= (int)indexCount);
    if(count > 0 && indices && i)
    {
        memcpy(indices, i, count * sizeof(unsigned short));
        indexCount = count;
        hasIndices = true;
    }
    else
    {
        hasIndices = false;
    }
    valid = false;
}

void pglPrimBuffer::Display(void)
{
    MICROPROFILE_SCOPEI("PDDI", "pglPrimBuffer::Display", MP_RED);

    // Round 41: mirror pglTexture context handling. A VAO/VBO from
    // a dead context can alias another object's state (position
    // right, UV/colour attribs wrong) instead of failing cleanly.
    if(context && context->contextID != bufferContextID)
    {
        bufferContextID = context->contextID;
        valid = false;
        vertexArray = vertexBuffer = indexBuffer = 0;
    }

    if(!valid)
    {
        if(!vertexArray)
            glGenVertexArraysOES(1, &vertexArray);
        glBindVertexArrayOES(vertexArray);

        if(!vertexBuffer)
            glGenBuffers(1, &vertexBuffer);
        glBindBuffer(GL_ARRAY_BUFFER, vertexBuffer);
        glBufferData(GL_ARRAY_BUFFER, mem, buffer, GL_STATIC_DRAW);

        if(indexCount && indices && hasIndices)
        {
            if(!indexBuffer)
                glGenBuffers(1, &indexBuffer);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,indexBuffer);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER,indexCount*sizeof(unsigned short),indices,GL_STATIC_DRAW);
        }
        else
        {
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,0);
        }

        GLintptr offset = 0;
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,stride,(void*)offset);
        offset += 12;

        if(vertexType & PDDI_V_NORMAL)
        {
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,stride,(void*)offset);
            offset += 12;
        }
        else
        {
            glDisableVertexAttribArray(1);
            glVertexAttrib3f(1, 0.0f, 0.0f, 0.0f);
        }

        if(vertexType & 0xf)
        {
            glEnableVertexAttribArray(2);
            glVertexAttribPointer(2,2,GL_FLOAT,GL_FALSE,stride,(void*)offset);
            offset += 8;
        }
        else
        {
            glDisableVertexAttribArray(2);
            glVertexAttrib2f(2, 0.0f, 0.0f);
        }

        if(vertexType & PDDI_V_COLOUR)
        {
            glEnableVertexAttribArray(3);
            glVertexAttribPointer(3,4,GL_UNSIGNED_BYTE,GL_TRUE,stride,(void*)offset);
            offset += 4;
        }
        else
        {
            glDisableVertexAttribArray(3);
            glVertexAttrib4f(3, 1.0f, 1.0f, 1.0f, 1.0f);
        }
        valid = true;
    }
    else
    {
        glBindVertexArrayOES(vertexArray);
    }

    if(indexCount && indices && hasIndices)
    {
        glDrawElements(primTypeTable[primType],indexCount,GL_UNSIGNED_SHORT,0);
    }
    else
    {
        glDrawArrays(primTypeTable[primType], 0, total ? total : allocated);
    }
}

/*
protected:
    float* coord;
    float* normal;
    float* uv;
    unsigned char* colour;

    unsigned allocated;
    unsigned total;

};
*/

// Round 41: UV/colour ranges of the CPU vertex buffer, proving
// what was uploaded to the VBO. Offsets mirror the ctor/Display
// layout (pos, normal?, uv?, colour?; stride 36).
void pglPrimBuffer::DiagRanges(float* uvMin, float* uvMax, unsigned* colMin, unsigned* colMax) const
{
    uvMin[0] = uvMin[1] = uvMax[0] = uvMax[1] = 0.0f;
    *colMin = 0xffffffffu; *colMax = 0;
    if(!buffer || !allocated) { *colMin = 0; return; }
    unsigned off = 12;
    if(vertexType & PDDI_V_NORMAL) off += 12;
    unsigned uvOff = (vertexType & 0xf) ? off : 0;
    if(vertexType & 0xf) off += 8;
    unsigned colOff = (vertexType & PDDI_V_COLOUR) ? off : 0;
    unsigned n = total ? total : allocated;
    if(n > allocated) n = allocated;
    bool first = true;
    for(unsigned v = 0; v < n; v++)
    {
        const unsigned char* rec = buffer + v * stride;
        if(uvOff)
        {
            float u, w;
            memcpy(&u, rec + uvOff, 4);
            memcpy(&w, rec + uvOff + 4, 4);
            if(first) { uvMin[0] = uvMax[0] = u; uvMin[1] = uvMax[1] = w; }
            else
            {
                if(u < uvMin[0]) uvMin[0] = u;
                if(u > uvMax[0]) uvMax[0] = u;
                if(w < uvMin[1]) uvMin[1] = w;
                if(w > uvMax[1]) uvMax[1] = w;
            }
        }
        if(colOff)
        {
            unsigned c;
            memcpy(&c, rec + colOff, 4);
            if(c < *colMin) *colMin = c;
            if(c > *colMax) *colMax = c;
        }
        first = false;
    }
    if(!colOff) *colMin = 0;
}

void pglContext::DrawPrimBuffer(pddiShader* mat, pddiPrimBuffer* buffer)
{
    if(!mat)
        mat = defaultShader;

    pddiBaseShader* material = (pddiBaseShader*)mat;
    ADD_STAT(PDDI_STAT_MATERIAL_OPS, !material->IsCurrent());

    // Round 41: round 40 sampled every 997th draw with a 400 cap,
    // which exhausted 2 s before l2z1 even loaded -- again zero GL
    // evidence at the white moment. Log the FIRST draw of each
    // material uid and the first Display of each prim buffer
    // instead: finite, identity-deduplicated, and it necessarily
    // captures m7 terrain the first time it is drawn.
    s_drawDiagCall++;
    bool wasCurrent = material->IsCurrent();
    unsigned uidBefore = material->GetUID();
    unsigned curBefore = pddiBaseShader::GetCurrentUID();
    const pglTextureEnv* envBefore = ((pglMat*)material)->GetTexEnv();
    bool diagUnlit = !envBefore->lit;
    bool diagBudget = diagUnlit ? (s_drawDiagLoggedUnlit < 3000)
                                : (s_drawDiagLoggedLit < 3000);
    unsigned long long diagKey =
        ((unsigned long long)(unsigned long)material >> 4) * 1099511628211ull ^
        ((unsigned long long)(unsigned long)envBefore->texture >> 4);
    bool firstForMat = false;
    if(diagBudget && diagKey)
    {
        unsigned slot = (unsigned)(diagKey * 2654435761ull >> 32) & 16383;
        for(int k = 0; k < 16384; k++)
        {
            unsigned t = (slot + k) & 16383;
            if(s_seenDrawKey[t] == diagKey) break;
            if(s_seenDrawKey[t] == 0) { s_seenDrawKey[t] = diagKey; firstForMat = true; break; }
        }
    }
    pglPrimBuffer* prim = (pglPrimBuffer*)buffer;
    bool firstForBuffer = prim && !prim->IsValid();

    material->SetMaterial();

    // Round 41 fix: the material cache is only cleared at
    // BeginFrame. If anything changed program/blend outside
    // SetMaterial within the frame (FMV, GUI, shadow, another
    // pass) and this material was already current, SetPass was
    // skipped and the draw runs with stale program/lit/envblend/
    // blend. Verify the two cheap invariants and force the pass
    // on mismatch; the cache still serves the common case.
    {
        const pglTextureEnv* env = ((pglMat*)material)->GetTexEnv();
        pglProgram* expected = env->texture
            ? (env->alphaTest ? alphaTestProgram : textureProgram)
            : colorProgram;
        if(MaterialStateMismatch(this, env, expected, currentProgram))
        {
            static int s_forcedPass = 0;
            if(GameLog_Recordf && s_forcedPass < 200)
            {
                s_forcedPass++;
                GameLog_Recordf("Shader",
                    "[Shader] forced SetPass uid=%u wasCurrent=%d progMismatch=%d blend=%d wanted=%d",
                    uidBefore, wasCurrent ? 1 : 0,
                    currentProgram != expected ? 1 : 0,
                    glIsEnabled(GL_BLEND) == GL_TRUE ? 1 : 0,
                    env->alphaBlendMode != PDDI_BLEND_NONE ? 1 : 0);
            }
            ((pglMat*)material)->SetPass(0);
        }
    }

    prim->Display();

    if(GameLog_Recordf && firstForMat)
    {
        if(diagUnlit) s_drawDiagLoggedUnlit++; else s_drawDiagLoggedLit++;
        const pglTextureEnv* env = ((pglMat*)material)->GetTexEnv();
        GLint prog = 0, bind0 = 0, bind1 = 0, active = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &bind0);
        GLint minF = 0, magF = 0, wrapS = 0, wrapT = 0, lvlW = -1, lvlH = -1;
        if(bind0)
        {
            glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &minF);
            glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, &magF);
            glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, &wrapS);
            glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, &wrapT);
            // Not core GLES2: only call when glad resolved it.
            if(glad_glGetTexLevelParameteriv)
            {
                glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &lvlW);
                glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &lvlH);
            }
        }
        glActiveTexture(GL_TEXTURE1);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &bind1);
        glActiveTexture(GL_TEXTURE0);
        GLint lit = -1, texUnit = -1, reflUnit = -1;
        float envBlend[4] = {0,0,0,0};
        GLint loc;
        if(prog && (loc = glGetUniformLocation(prog, "lit")) >= 0)
            glGetUniformiv(prog, loc, &lit);
        if(prog && (loc = glGetUniformLocation(prog, "tex")) >= 0)
            glGetUniformiv(prog, loc, &texUnit);
        if(prog && (loc = glGetUniformLocation(prog, "refl")) >= 0)
            glGetUniformiv(prog, loc, &reflUnit);
        if(prog && (loc = glGetUniformLocation(prog, "envblend")) >= 0)
            glGetUniformfv(prog, loc, envBlend);
        GLint blendSrc = 0, blendDst = 0, blendEq = 0;
        glGetIntegerv(GL_BLEND_SRC_RGB, &blendSrc);
        glGetIntegerv(GL_BLEND_DST_RGB, &blendDst);
        glGetIntegerv(GL_BLEND_EQUATION_RGB, &blendEq);
        // VAO is still bound after Display: prove attrib state.
        GLint atEn[4] = {0,0,0,0}, atSize[4] = {0,0,0,0};
        GLint atStride[4] = {0,0,0,0}, atBuf[4] = {0,0,0,0};
        for(int a = 0; a < 4; a++)
        {
            glGetVertexAttribiv(a, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &atEn[a]);
            glGetVertexAttribiv(a, GL_VERTEX_ATTRIB_ARRAY_SIZE, &atSize[a]);
            glGetVertexAttribiv(a, GL_VERTEX_ATTRIB_ARRAY_STRIDE, &atStride[a]);
            glGetVertexAttribiv(a, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &atBuf[a]);
        }
        float uvMin[2] = {0,0}, uvMax[2] = {0,0};
        unsigned colMin = 0, colMax = 0;
        if(prim) prim->DiagRanges(uvMin, uvMax, &colMin, &colMax);
        // Round 65: material colours + depth/cull/colour-mask state,
        // so a drawn-but-invisible interior mesh can be separated
        // into black material vs depth/cull/colour-write rejection.
        GLint depthFunc = 0, cullFace = 0;
        GLboolean colourMask[4] = {0,0,0,0};
        glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
        glGetIntegerv(GL_CULL_FACE_MODE, &cullFace);
        glGetBooleanv(GL_COLOR_WRITEMASK, colourMask);
        GLboolean depthMask = 0;
        glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
        const char* kind = (currentProgram == colorProgram) ? "color" :
                           (currentProgram == textureProgram) ? "texture" :
                           (currentProgram == alphaTestProgram) ? "alpha" : "other";
        GameLog_Recordf("Shader",
            "[Shader] draw1 call=%d uid=%u cur=%u wasCurrent=%d firstMat=%d firstBuf=%d "
            "tex=%p gltex=%u valid=%d type=%d %dx%d lvl=%dx%d filt=%d/%d wrap=%x/%x "
            "prog=%s glprog=%d bind0=%d bind1=%d units=%d/%d active=0x%x ctx=%u "
            "envLit=%d lit=%d envb=%.2f,%.2f,%.2f blendMode=%d blendOn=%d eq=0x%x src=0x%x dst=0x%x "
            "vtype=0x%x alloc=%u idx=%u uv=%.2f..%.2f,%.2f..%.2f col=%08x..%08x "
            "atEn=%d%d%d%d atSize=%d,%d,%d,%d atStride=%d,%d,%d,%d atBuf=%d,%d,%d,%d glErr=0x%x "
            "diff=%08x amb=%08x emis=%08x twoSided=%d cullEn=%d cullFace=0x%x depthEn=%d depthMask=%d depthFunc=0x%x colourMask=%d%d%d%d",
            s_drawDiagCall, uidBefore, curBefore, wasCurrent ? 1 : 0,
            firstForMat ? 1 : 0, firstForBuffer ? 1 : 0,
            (void*)env->texture,
            env->texture ? env->texture->GetGLTexture() : 0,
            env->texture ? (env->texture->GetValid() ? 1 : 0) : 0,
            env->texture ? env->texture->GetType() : -1,
            env->texture ? env->texture->GetWidth() : 0,
            env->texture ? env->texture->GetHeight() : 0,
            lvlW, lvlH, minF, magF, wrapS, wrapT,
            kind, prog, bind0, bind1, texUnit, reflUnit, active, contextID,
            env->lit ? 1 : 0, lit, envBlend[0], envBlend[1], envBlend[2],
            (int)env->alphaBlendMode, glIsEnabled(GL_BLEND) == GL_TRUE ? 1 : 0,
            blendEq, blendSrc, blendDst,
            prim ? prim->GetVertexType() : 0,
            prim ? prim->GetAllocated() : 0,
            prim ? prim->GetIndexCount() : 0,
            uvMin[0], uvMax[0], uvMin[1], uvMax[1], colMin, colMax,
            atEn[0], atEn[1], atEn[2], atEn[3],
            atSize[0], atSize[1], atSize[2], atSize[3],
            atStride[0], atStride[1], atStride[2], atStride[3],
            atBuf[0], atBuf[1], atBuf[2], atBuf[3],
            (unsigned)glGetError(),
            (unsigned)env->diffuse.c, (unsigned)env->ambient.c,
            (unsigned)env->emissive.c, env->twoSided ? 1 : 0,
            glIsEnabled(GL_CULL_FACE) == GL_TRUE ? 1 : 0, (unsigned)cullFace,
            glIsEnabled(GL_DEPTH_TEST) == GL_TRUE ? 1 : 0,
            depthMask ? 1 : 0,
            (unsigned)depthFunc,
            colourMask[0] ? 1 : 0, colourMask[1] ? 1 : 0,
            colourMask[2] ? 1 : 0, colourMask[3] ? 1 : 0);
    }
}

// lighting

int pglContext::GetMaxLights(void)
{
    return PDDI_MAX_LIGHTS;
}

void pglContext::SetupHardwareLight(int handle)
{
    if(currentProgram)
        currentProgram->SetLightState(handle, &state.lightingState->light[handle]);
}

void pglContext::SetAmbientLight(pddiColour col)
{
    pddiBaseContext::SetAmbientLight(col);
    if(currentProgram)
        currentProgram->SetAmbientLight(col);
}


// backface culling
GLenum cullModeTable[3] =
{
    GL_FRONT, // PDDI_CULL_NONE (disabled using glDisable())
    GL_FRONT, // PDDI_CULL_NORMAL
    GL_BACK   // PDDI_CULL_INVERTED
};
    
void pglContext::SetCullMode(pddiCullMode mode)
{
    pddiBaseContext::SetCullMode(mode);

    if(mode == PDDI_CULL_NONE)
    {
        glDisable(GL_CULL_FACE);
    }
    else
    {
        glEnable(GL_CULL_FACE);
        glCullFace(cullModeTable[mode]);
    }
}

// z-buffer control
GLenum compTable[8] = {
    GL_NEVER,
    GL_ALWAYS,  
    GL_LESS,
    GL_LEQUAL,
    GL_GREATER,    
    GL_GEQUAL,  
    GL_EQUAL,
    GL_NOTEQUAL,
};

void pglContext::SetColourWrite( bool red, bool green, bool blue, bool alpha )
{
    pddiBaseContext::SetColourWrite(red, green, blue, alpha);
    glColorMask(red, green, blue, alpha);
}

void pglContext::EnableZBuffer(bool enable)
{
    pddiBaseContext::EnableZBuffer(enable);
    if(enable)
    {
        glEnable(GL_DEPTH_TEST);
    }
    else
    {
        glDisable(GL_DEPTH_TEST);
    }
}


void pglContext::SetZCompare(pddiCompareMode compareMode)
{
    pddiBaseContext::SetZCompare(compareMode);
    glDepthFunc(compTable[compareMode]);
}

void pglContext::SetZWrite(bool b)
{
    pddiBaseContext::SetZWrite(b);
    glDepthMask(b);
}

void pglContext::SetZBias(float bias)
{
    pddiBaseContext::SetZBias(bias);
//TODO : Figure out how ro do this
}

void pglContext::SetZRange(float n, float f)
{
    pddiBaseContext::SetZRange(n,f);
    glDepthRangef(n,f);
}

// stencil buffer control
GLenum stencilTable[6] = {
    GL_KEEP,
    GL_ZERO,
    GL_REPLACE,
    GL_INCR,
    GL_DECR,
    GL_INVERT
};

void pglContext::EnableStencilBuffer(bool enable)
{
    pddiBaseContext::EnableStencilBuffer(enable);
    if(enable)
        glEnable(GL_STENCIL_TEST);
    else
        glDisable(GL_STENCIL_TEST);
}
        
void pglContext::SetStencilCompare(pddiCompareMode compare)
{
    pddiBaseContext::SetStencilCompare(compare);
    glStencilFunc(compTable[compare], state.stencilState->ref, state.stencilState->mask);
}

void pglContext::SetStencilRef(int ref)
{
    pddiBaseContext::SetStencilRef(ref);
    glStencilFunc(compTable[state.stencilState->compare], ref, state.stencilState->mask);
}

void pglContext::SetStencilMask(unsigned mask)
{
    pddiBaseContext::SetStencilMask(mask);
    glStencilFunc(compTable[state.stencilState->compare], state.stencilState->ref, mask);
}

void pglContext::SetStencilWriteMask(unsigned mask)
{
    pddiBaseContext::SetStencilWriteMask(mask);
    glStencilMask(mask);
}

void pglContext::SetStencilOp(pddiStencilOp failOp, pddiStencilOp zFailOp, pddiStencilOp zPassOp)
{
    pddiBaseContext::SetStencilOp(failOp, zFailOp, zPassOp);
    glStencilOp(stencilTable[failOp],stencilTable[zFailOp],stencilTable[zPassOp]);
}

void pglContext::SetFillMode(pddiFillMode mode)
{
    pddiBaseContext::SetFillMode(mode);
}

// fog
void pglContext::EnableFog(bool enable)
{
    pddiBaseContext::EnableFog(enable);
}

void pglContext::SetFog(pddiColour colour, float start, float end)
{
    pddiBaseContext::SetFog(colour,start,end);

    float fog[4];
    fog[0] = float(colour.Red()) / 255;
    fog[1] = float(colour.Green()) / 255;
    fog[2] = float(colour.Blue()) / 255;
    fog[3] = float(colour.Alpha()) / 255;
}

int pglContext::GetMaxTextureDimension(void)
{
    return maxTexSize;
}

pddiExtension* pglContext::GetExtension(unsigned extID)
{ 
    switch(extID)
    {
        case PDDI_EXT_GL_CONTEXT :
            return extContext;
        case PDDI_EXT_GAMMACONTROL :
            return extGamma;
    }

    return pddiBaseContext::GetExtension(extID);
}

bool pglContext::VerifyExtension(unsigned extID)
{ 
    switch(extID)
    {
        case PDDI_EXT_GL_CONTEXT :
        case PDDI_EXT_GAMMACONTROL :
            return true;
    }

    return pddiBaseContext::VerifyExtension(extID);
}

void  pglContext::BeginTiming(void)
{
    display->BeginTiming();
}

float pglContext::EndTiming(void)
{
    return display->EndTiming();
}

void pglContext::SetShaderProgram(pglProgram* program)
{
    if(program == currentProgram)
        return;

    if(currentProgram)
        currentProgram->Release();
    currentProgram = program;
    if(!currentProgram)
        return;

    currentProgram->AddRef();
    currentProgram->UseProgram();
    currentProgram->SetProjectionMatrix(&projection);

    LoadHardwareMatrix(PDDI_MATRIX_MODELVIEW);
    if(currentProgram->SupportsLighting())
    {
        for (int i = 0; i < PDDI_MAX_LIGHTS; i++)
            SetupHardwareLight(i);
        SetAmbientLight(state.lightingState->ambient);
    }
}

void pglContext::SetTextureEnvironment(const pglTextureEnv* texEnv)
{
    if(texEnv->texture)
        SetShaderProgram(texEnv->alphaTest ? alphaTestProgram : textureProgram);
    else
        SetShaderProgram(colorProgram);
    currentProgram->SetTextureEnvironment(texEnv);
}
