//=============================================================================
// Copyright (c) 2002 Radical Games Ltd.  All rights reserved.
//=============================================================================

#include <pddi/gles/gl.hpp>
#include <pddi/gles/gldisplay.hpp>
#include <pddi/gles/gltex.hpp>
#include <pddi/gles/glcon.hpp>
#include <pddi/gles/decompress.hpp>

#include <math.h>
#include <cstring>
#include <pddi/base/debug.hpp>
#include <radmemory.hpp>

#include <microprofile.h>
// Round 35 decisive texture-upload diagnostics.
extern "C" __attribute__((weak)) void GameLog_Recordf(const char* tag, const char* fmt, ...);
// Round 44: video texture decoder lives in radmovie (FFmpeg); weak
// symbols keep pure3d free of a hard radmovie link dependency.
extern "C" __attribute__((weak)) int VideoTexture_Poll(void* handle, unsigned char* dst, int dstStride, int bgra, unsigned* seqInOut);
extern "C" __attribute__((weak)) void VideoTexture_Close(void* handle);
static int s_texUploadSeq = 0; // round 41 anomaly-gated upload log

static inline GLenum PickPixelFormat(pddiPixelFormat format)
{
    switch (format)
    {
    case PDDI_PIXEL_RGB888:
    case PDDI_PIXEL_ARGB8888:
        return GL_RGBA;
    case PDDI_PIXEL_RGB565:
        return GL_RGB;
    case PDDI_PIXEL_ARGB1555:
    case PDDI_PIXEL_ARGB4444:
        return GL_RGBA;
#ifdef RAD_VITAGL
    case PDDI_PIXEL_DXT1: return GL_COMPRESSED_RGB_S3TC_DXT1_EXT;
    case PDDI_PIXEL_DXT3: return GL_COMPRESSED_RGBA_S3TC_DXT3_EXT;
    case PDDI_PIXEL_DXT5: return GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
#else
    case PDDI_PIXEL_DXT1:
    case PDDI_PIXEL_DXT3:
    case PDDI_PIXEL_DXT5:
        return GL_RGBA;
#endif
    default:
        break;
    }
    return GL_RGBA;
};

static inline pddiPixelFormat PickPixelFormat(pddiTextureType type, int bitDepth, int alphaDepth)
{
    switch (type)
    {
    case PDDI_TEXTYPE_RGB:
        switch (alphaDepth)
        {
        case 0:
            return (bitDepth <= 16) ? PDDI_PIXEL_RGB565 : PDDI_PIXEL_RGB888;
        case 1:
            return (bitDepth <= 16) ? PDDI_PIXEL_ARGB1555 : PDDI_PIXEL_ARGB8888;
        default:
            return (bitDepth <= 16) ? PDDI_PIXEL_ARGB4444 : PDDI_PIXEL_ARGB8888;
        }
        break;

    case PDDI_TEXTYPE_PALETTIZED:
        return PDDI_PIXEL_PAL8;

    case PDDI_TEXTYPE_LUMINANCE:
        return PDDI_PIXEL_LUM8;

    case PDDI_TEXTYPE_BUMPMAP:
        return PDDI_PIXEL_DUDV88;

    case PDDI_TEXTYPE_DXT1:
        return PDDI_PIXEL_DXT1;

    case PDDI_TEXTYPE_DXT2:
        return PDDI_PIXEL_DXT2;

    case PDDI_TEXTYPE_DXT3:
        return PDDI_PIXEL_DXT3;

    case PDDI_TEXTYPE_DXT4:
        return PDDI_PIXEL_DXT4;

    case PDDI_TEXTYPE_DXT5:
        return PDDI_PIXEL_DXT5;

    case PDDI_TEXTYPE_YUV:
        return PDDI_PIXEL_YUV;
    }
    PDDIASSERT(false);
    return PDDI_PIXEL_UNKNOWN;
};

void pglTexture::SetVideoTexture(void* handle)
{
    if(videoTex && VideoTexture_Close)
        VideoTexture_Close(videoTex);
    videoTex = handle;
    videoSeq = 0;
    valid = false;
}

void pglTexture::SetGLState(unsigned int textureUnit)
{
    // Round 44: advance the video only when drawn. Poll copies the
    // new frame into bits[0] bottom-up (negative stride row copy,
    // matching Lock pitch); upload it in place when the GL object
    // is live, otherwise let the normal upload path below run.
    if(videoTex && VideoTexture_Poll && bits && bits[0] && xSize > 0 && ySize > 0)
    {
        unsigned char* dst = (unsigned char*)bits[0] + (size_t)(ySize - 1) * xSize * 4;
        if(VideoTexture_Poll(videoTex, dst, -xSize * 4, lock.native ? 1 : 0, &videoSeq))
        {
            if(valid && gltexture && context->contextID == contextID)
            {
                glActiveTexture(GL_TEXTURE0 + textureUnit);
                glBindTexture(GL_TEXTURE_2D, gltexture);
                GLenum glFormat = lock.native ? GL_BGRA_EXT : GL_RGBA;
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, xSize, ySize,
                                glFormat, GL_UNSIGNED_BYTE, (GLvoid*)bits[0]);
            }
            else
            {
                valid = false;
            }
        }
    }

    if(context->contextID != contextID)
    {
        contextID = context->contextID;
        gltexture = 0;
        // Round 32 hardening: the GL object died with the old context;
        // without this, valid stayed true and texture 0 was bound
        // forever (black/incomplete, distinct from the white-map bug).
        valid = false;
    }

    MICROPROFILE_SCOPEI("PDDI", "pglTexture::SetGLState", MP_RED);

    glActiveTexture(GL_TEXTURE0 + textureUnit);

    if(!valid)
    {
        if(gltexture)
            glDeleteTextures(1, &gltexture);
        glGenTextures(1,&gltexture);
        glBindTexture(GL_TEXTURE_2D, gltexture);

        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

//      if(nMipMap == 0)
        if (type == PDDI_TEXTYPE_DXT1 || type == PDDI_TEXTYPE_DXT3 || type == PDDI_TEXTYPE_DXT5)
        {
#ifdef RAD_VITAGL
            unsigned int blocksize = lock.format == PDDI_PIXEL_DXT1 ? 8 : 16;
            GLenum internalFormat = lock.format == PDDI_PIXEL_DXT5 ? GL_COMPRESSED_RGBA_S3TC_DXT5_EXT :
                lock.format == PDDI_PIXEL_DXT3 ? GL_COMPRESSED_RGBA_S3TC_DXT3_EXT : GL_COMPRESSED_RGBA_S3TC_DXT1_EXT;
            glCompressedTexImage2D(GL_TEXTURE_2D, 0, internalFormat, xSize,
                ySize, 0, ceil(xSize/4.0)*ceil(ySize/4.0)*blocksize, (GLvoid*)bits[0]);
#else
            unsigned char* image = new unsigned char[xSize * ySize * 4];
            unsigned int blocksize = lock.format == PDDI_PIXEL_DXT1 ? 8 : 16;
            if (type == PDDI_TEXTYPE_DXT1)
                BlockDecompressImageBC1(xSize, ySize, (const uint8_t*)bits[0], image);
            else if (type == PDDI_TEXTYPE_DXT3)
                BlockDecompressImageBC2(xSize, ySize, (const uint8_t*)bits[0], image);
            else if( type == PDDI_TEXTYPE_DXT5)
                BlockDecompressImageBC3(xSize, ySize, (const uint8_t*)bits[0], image);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, xSize,
                ySize, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                image);
            delete [] image;
#endif
        }
#ifdef RAD_VITAGL
        else if (type == PDDI_TEXTYPE_YUV)
        {
            glCompressedTexImage2D(GL_TEXTURE_2D, 0, VGL_YUV420P_BT601, xSize,
                ySize, 0, (xSize * ySize * 3) / 2, (GLvoid *)bits[0]);
        }
#endif
        else
        {
            GLenum glFormat = lock.native ? GL_BGRA_EXT : GL_RGBA;
            glTexImage2D(GL_TEXTURE_2D, 0, glFormat, xSize,
                ySize, 0, glFormat, GL_UNSIGNED_BYTE,
                (GLvoid *)bits[0]);
        }
        /*
        else
        {

            int tmpMipMap = nMipMap;
            tmpMipMap--;
            if(tmpMipMap < 0)
                tmpMipMap = 0;

            int i = 0;
            int width = xSize;
            int height = ySize;
            bool bottomed = false;
            bool done = false;

            while(!done)
            {
                char* data = bits[i];
                if(i > tmpMipMap)
                    data = bits[tmpMipMap];

                glTexImage2D(GL_TEXTURE_2D, i, GL_RGBA8, xSize >> i,
                    ySize >> i, 0, lock.native ? GL_BGRA_EXT : GL_RGBA, GL_UNSIGNED_BYTE,
                    (GLvoid *)data);

                done = (width == 1) || (height == 1);

                width >>= 1;
                if(width < 1) 
                {
                    width = 1;
                    bottomed = true;
                }

                height >>= 1;
                if(height < 1) 
                {
                    height = 1;
                    bottomed = true;
                }

                i++;
            }
        }
        */

        GLenum uploadError = glGetError();
        valid = (uploadError == GL_NO_ERROR);
        // Round 41: anomaly-gated upload stats. The old 120 cap
        // exhausted in the frontend, before l2z1 loaded. Compute
        // stats on every upload, log only anomalies, errors and
        // every 64th control. Sampling is restricted to types
        // whose CPU allocation is exactly xSize*ySize*4:
        // palettized forces bpp=32 before allocation, RGB is
        // created at 32bpp. DXT/YUV/16bpp are never touched
        // (build 133 crash lesson).
        s_texUploadSeq++;
        bool safe32 = (type == PDDI_TEXTYPE_RGB || type == PDDI_TEXTYPE_PALETTIZED)
                   && lock.depth == 32 && bits && bits[0] && xSize > 0 && ySize > 0;
        unsigned white = 0, samples = 0;
        unsigned long long sum[4] = {0,0,0,0};
        unsigned fnv = 2166136261u;
        if(safe32)
        {
            const unsigned char* px0 = (const unsigned char*)bits[0];
            unsigned long long totalPx = (unsigned long long)xSize * (unsigned long long)ySize;
            unsigned long long step = totalPx > 4096 ? totalPx / 4096 : 1;
            for(unsigned long long px = 0; px < totalPx; px += step)
            {
                const unsigned char* q = px0 + px * 4; // px < totalPx: in bounds
                for(int c = 0; c < 4; c++) sum[c] += q[c];
                if(q[0] == 255 && q[1] == 255 && q[2] == 255) white++;
                unsigned word;
                memcpy(&word, q, 4);
                fnv = (fnv ^ word) * 16777619u;
                samples++;
            }
        }
        bool anomaly = safe32 && samples && (white * 10 > samples * 9);
        if(GameLog_Recordf && (anomaly || uploadError || (s_texUploadSeq % 64) == 0))
        {
            GameLog_Recordf("Shader", "[Shader] tex upload seq=%d ptr=%p gl=%u size=%dx%d type=%d depth=%d native=%d valid=%d glError=0x%x mean=%llu,%llu,%llu,%llu white=%u/%u fnv=%08x",
                            s_texUploadSeq, (void*)this, gltexture, xSize, ySize, (int)type,
                            lock.depth, lock.native ? 1 : 0, valid ? 1 : 0,
                            (unsigned)uploadError,
                            samples ? sum[0]/samples : 0, samples ? sum[1]/samples : 0,
                            samples ? sum[2]/samples : 0, samples ? sum[3]/samples : 0,
                            white, samples, fnv);
        }
    }
    else
    {
        glBindTexture(GL_TEXTURE_2D, gltexture);
    }
}

int fastlog2(int x)
{
    int r = 0;
    int tmp = x;
    while(tmp > 1)
    {
        r++;
        tmp = tmp >> 1;

        if((tmp << r) != x)
            // not power of 2
            return -1;
    }
    return r;
}

bool pglTexture::Create(int x, int y, int bpp, int alphaDepth, int nMip, pddiTextureType textureType, pddiTextureUsageHint usageHint)
{
    xSize = x;
    ySize = y;
    nMipMap = nMip;
    type = textureType;

    log2X = fastlog2(xSize);
    log2Y = fastlog2(ySize);

#ifndef RAD_VITA
    if((log2X == -1) || (log2Y == -1))
    {
        lastError = PDDI_TEX_NOT_POW_2;
        return false;
    }
#endif

    if ((xSize > context->GetMaxTextureDimension()) ||
        (ySize > context->GetMaxTextureDimension()))
    {
        lastError = PDDI_TEX_TOO_BIG;
        return false;
    }

    // TODO palletized
    if (textureType == PDDI_TEXTYPE_PALETTIZED)
    {
        textureType = PDDI_TEXTYPE_RGB;
        bpp = 32;
    }

    bits = new char* [nMipMap + 1];
    if (type == PDDI_TEXTYPE_DXT1 || type == PDDI_TEXTYPE_DXT3 || type == PDDI_TEXTYPE_DXT5)
    {
        unsigned int blocksize = type == PDDI_TEXTYPE_DXT1 ? 8 : 16;
        for(int i = 0; i < nMipMap+1; i++)
        {
            size_t bytes = size_t(ceil(double(xSize>>i)/4)*ceil(double(ySize>>i)/4)*blocksize);
            bits[i] = (char*)radMemoryAllocAligned(radMemoryGetCurrentAllocator(), bytes, 16);
            if(bits[i]) memset(bits[i], 0, bytes); // round 42: unwritten != recycled heap
        }
    }
    else
    {
        for(int i = 0; i < nMipMap+1; i++)
        {
            size_t bytes = size_t(((xSize>>i)*(ySize>>i)*bpp)/8);
            bits[i] = (char*)radMemoryAllocAligned(radMemoryGetCurrentAllocator(), bytes, 16);
            if(bits[i]) memset(bits[i], 0, bytes); // round 42: unwritten != recycled heap
        }
    }

    lock.depth = bpp;
    lock.format = PickPixelFormat(textureType, bpp, alphaDepth);

    if(context->GetDisplay()->ExtBGRA())
    {
        lock.native = true;
        lock.rgbaLShift[0] = lock.rgbaRShift[0] =
        lock.rgbaLShift[1] = lock.rgbaRShift[1] =
        lock.rgbaLShift[2] = lock.rgbaRShift[2] =
        lock.rgbaLShift[3] = lock.rgbaRShift[3] = 0;

        lock.rgbaMask[0] = 0x00ff0000;
        lock.rgbaMask[1] = 0x0000ff00;
        lock.rgbaMask[2] = 0x000000ff;
        lock.rgbaMask[3] = 0xff000000;
    }
    else
    {
        lock.native = false;
        lock.rgbaRShift[0] = 16;
        lock.rgbaLShift[2] = 16;

        lock.rgbaLShift[0] = 
        lock.rgbaLShift[1] = lock.rgbaRShift[1] =
        lock.rgbaRShift[2] =
        lock.rgbaLShift[3] = lock.rgbaRShift[3] = 0;

        lock.rgbaMask[0] = 0x000000ff;
        lock.rgbaMask[1] = 0x0000ff00;
        lock.rgbaMask[2] = 0x00ff0000;
        lock.rgbaMask[3] = 0xff000000;
    }

    context->ADD_STAT(PDDI_STAT_TEXTURE_ALLOC_32BIT, (float)((xSize * ySize * lock.depth) / 8192));
    context->ADD_STAT(PDDI_STAT_TEXTURE_COUNT_32BIT, 1);

    return true;
}

pglTexture::pglTexture(pglContext* c)
{
    context = c;
    contextID = c->contextID;
    bits = NULL;
    gltexture = 0;
    priority = 15;
    valid = false;
    videoTex = NULL;
    videoSeq = 0;
}

pglTexture::~pglTexture()
{
    if(videoTex && VideoTexture_Close)
        VideoTexture_Close(videoTex);
    videoTex = NULL;
    // Round 41: in a new context this id may belong to a live
    // texture; only delete in the context that created it.
    if(gltexture && context && context->contextID == contextID)
        glDeleteTextures(1, &gltexture);

    if(bits)
    {
        for(int i = 0; i < nMipMap + 1; i++)
            radMemoryFreeAligned(bits[i]);
        delete [] bits;
    }

    context->ADD_STAT(PDDI_STAT_TEXTURE_ALLOC_32BIT, -(float)((xSize * ySize * lock.depth) / 8192));
    context->ADD_STAT(PDDI_STAT_TEXTURE_COUNT_32BIT, -1);
}

pddiPixelFormat pglTexture::GetPixelFormat()
{
    return PDDI_PIXEL_ARGB8888;
}

int   pglTexture::GetWidth()
{
    return xSize;
}

int   pglTexture::GetHeight()
{
    return ySize;
}

int   pglTexture::GetDepth()
{
    return 32;
}

int   pglTexture::GetNumMipMaps()
{
    return nMipMap;
}

int pglTexture::GetAlphaDepth()
{
    return 8;
}

pddiLockInfo* pglTexture::Lock(int mipMap, pddiRect* rect)
{
    PDDIASSERT(mipMap <= nMipMap);

    lock.width = 1 << (log2X-mipMap);
    lock.height = 1 << (log2Y-mipMap);
    if (lock.format == PDDI_PIXEL_DXT1 || lock.format == PDDI_PIXEL_DXT3 || lock.format == PDDI_PIXEL_DXT5)
    {
        unsigned int blocksize = lock.format == PDDI_PIXEL_DXT1 ? 8 : 16;
        lock.pitch = ceil( double( xSize >> mipMap ) / 4 ) * blocksize;
        lock.bits = bits[mipMap];
    }
    else if (lock.format == PDDI_PIXEL_YUV)
    {
        lock.pitch = (lock.width * lock.depth) / 8;
        lock.bits = bits[mipMap];
    }
    else
    {
        lock.pitch = -(lock.width * 4);
        lock.bits = bits[mipMap] + (lock.width * (lock.height - 1) * 4);
    }

    return &lock;
}

void pglTexture::Unlock(int mipLevel)
{
    valid = false;
}

void pglTexture::SetPriority(int p)
{
    priority = p;
}

int pglTexture::GetPriority(void)
{
    return priority;
}

// paging control
void pglTexture::Prefetch(void)
{
}

void pglTexture::Discard(void)
{
}

// palette managment
int pglTexture::GetNumPaletteEntries(void)
{
    return 0;
}

void pglTexture::SetPalette(int nEntries, pddiColour* palette)
{
}

int pglTexture::GetPalette(pddiColour* palette)
{
    return 0;
}


