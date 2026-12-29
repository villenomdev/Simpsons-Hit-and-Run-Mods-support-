//=============================================================================
// Copyright (c) 2002 Radical Games Ltd.  All rights reserved.
//=============================================================================


//=============================================================================
//
// File:        movieplayer.cpp
//
// Subsystem:	Foundation Technologies - Movie
//
// Description:	This file contains the implementation of the Foundation 
//              Technologies movie player
//
// Date:    	May 16, 2002
//
//=============================================================================

//=============================================================================
// Include Files
//=============================================================================

#include <radoptions.hpp>
#ifdef RAD_ANDROID
    #include <string>
    #include <errno.h>
    #include <cstdio>
    #include <cstdarg>
    #include <cctype>
    #include <chrono>
    #include <mutex>
#endif
#ifndef RAD_MOVIEPLAYER_USE_BINK

#include <raddebug.hpp>
#include <radmath/radmath.hpp>
#include "radmoviefile.hpp"
#include "ffmpegmovieplayer.hpp"
#include "audiodatasource.hpp"

#include <vector>
#include <cstring>
#include <cstddef>


#if defined(RAD_ANDROID)
  #include <android/log.h>
  #define LOG_TAG "SimpsonsHitAndRun"
  #define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  LOG_TAG, __VA_ARGS__)
  #define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

#elif defined(RAD_VITA)
  #include <psp2/kernel/clib.h>
  #define LOGI(...) do { sceClibPrintf(__VA_ARGS__); sceClibPrintf("\n"); } while(0)
  #define LOGE(...) do { sceClibPrintf(__VA_ARGS__); sceClibPrintf("\n"); } while(0)

#else
  #include <cstdio>
  #define LOGI(...) do { std::printf(__VA_ARGS__); std::printf("\n"); std::fflush(stdout); } while(0)
  #define LOGE(...) do { std::printf(__VA_ARGS__); std::printf("\n"); std::fflush(stdout); } while(0)
#endif

extern "C"
{
    #include <libavcodec/avcodec.h>
    #include <libavformat/avformat.h>
    #include <libswscale/swscale.h>
    #include <libswresample/swresample.h>
}

//=============================================================================
// Constants
//=============================================================================

const char * radMovieDebugChannel2 = "radMovie";
unsigned int const radMovie_NoAudioTrack = 0xFFFFFFFF;

//=============================================================================
// Local Definitions
//=============================================================================

//
// If the video of the movie player starts falling behind the audio,
// the movie player will not render frames until it catches up.  This
// value controls how many milliseconds the video can fall behind before
// the catch-up process begins
//

#define RAD_MOVIE_PLAYER_VIDEO_LAG 10

// DESPUÉS (bien)
#define AV_CHK(x) do { \
    int error = (x); \
    if (error < 0) { \
        char str[AV_ERROR_MAX_STRING_SIZE]; \
        av_strerror(error, str, AV_ERROR_MAX_STRING_SIZE); \
        rDebugPrintf("FFMPEG error=%d (%s) at %s:%d\n", error, str, __FILE__, __LINE__); \
        SetState(IRadMoviePlayer2::NoData); \
        return; \
    } \
} while(0)

//=============================================================================
// Static Members
//=============================================================================

template<> radMoviePlayer* radLinkedClass< radMoviePlayer >::s_pLinkedClassHead = NULL;
template<> radMoviePlayer* radLinkedClass< radMoviePlayer >::s_pLinkedClassTail = NULL;

//=============================================================================
// Public Member Functions
//=============================================================================

//=============================================================================
// radMoviePlayer::radMoviePlayer
//=============================================================================

radMoviePlayer::radMoviePlayer( void )
    :
    radRefCount( 0 ),
    m_refIRadMovieRenderStrategy( NULL ),
    m_refIRadMovieRenderLoop( NULL ),
    m_refIRadStopwatch( NULL ),
    m_State( IRadMoviePlayer2::NoData ),
    m_VideoFrameState( VideoFrame_Unlocked ),
    m_VideoTrackIndex( 0 ),
    m_AudioTrackIndex( 0 ),
    m_PresentationTime( 0 ),
    m_PresentationDuration( 0 ),
    m_pFormatCtx( NULL ),
    m_pVideoCtx( NULL ),
    m_pAudioCtx( NULL ),
    m_pSwsCtx( NULL ),
    m_pSwrCtx( NULL ),
    m_pPacket( NULL ),
    m_pVideoFrame( NULL ),
    m_pAudioFrame( NULL ),
    m_AudioSource( 0 ),
	
	// --- ANDROID timing fixes ---
    m_HasPtsBase( false ),
    m_PtsBase( 0 ),
    m_DefaultFrameDurationMs( 33 ),   // ~30fps fallback
    m_ClockSynced(false),
    m_ClockOffsetMs(0),
    m_RenderedFirstEarly(false),
    m_OutputWidth(0),
    m_OutputHeight(0),
    m_LoggedDest(false)
{
    radTimeCreateStopwatch( &m_refIRadStopwatch, radTimeUnit_Millisecond, GetThisAllocator( ) );
}

//=============================================================================
// radMoviePlayer::~radMoviePlayer
//=============================================================================

radMoviePlayer::~radMoviePlayer( void )
{
}

//=============================================================================
// radMoviePlayer::Initialize
//=============================================================================

void radMoviePlayer::Initialize
( 
    IRadMovieRenderLoop * pIRadMovieRenderLoop, 
    IRadMovieRenderStrategy * pIRadMovieRenderStrategy
)
{
    rAssert( pIRadMovieRenderStrategy != NULL );

    // Hang on to the loop and strategy

    m_refIRadMovieRenderLoop = pIRadMovieRenderLoop;
    m_refIRadMovieRenderStrategy = pIRadMovieRenderStrategy;

    //
    // Update the state
    //

    SetState( IRadMoviePlayer2::NoData );
}

//=============================================================================
// radMoviePlayer::Render
//=============================================================================

bool radMoviePlayer::Render( void )
{
    rAssert( m_refIRadMovieRenderStrategy != NULL );
    rAssert( m_pVideoFrame != NULL );

    if( m_refIRadMovieRenderStrategy == NULL )
    {
        return false;
    }

    if( m_pVideoFrame == NULL )
    {
        m_VideoFrameState = VideoFrame_Unlocked;
        return false;
    }

    bool ret = m_refIRadMovieRenderStrategy->Render( );

    ALint state;
    alGetSourcei( m_AudioSource, AL_SOURCE_STATE, &state );
    if( state != AL_PLAYING )  // have we fallen behind, if so reset
    {
        alSourcePlay( m_AudioSource );
    }

    FlushAudioQueue();

    //
    // The video frame has been used.  The next can be decoded
    //

    m_VideoFrameState = VideoFrame_Unlocked;

    return ret;
}

// Version que ya he comprobado que funciona en in-game y tambien en el menu 
/*
#ifdef RAD_ANDROID
#include <SDL_system.h>
#include <string>

// Round 35: FMV was the one asset path bypassing mod resolution.
// Weak symbols avoid a hard radmovie->radcore link dependency; when
// present they implement launcher order: occluded, mod, vanilla.
extern bool __attribute__((weak)) radSdlDriveIsOccluded(const char* rawFileName);
extern bool __attribute__((weak)) radSdlDriveFindModFile(const char* rawFileName, char* outPath, size_t outSize);
extern "C" __attribute__((weak)) void GameLog_Recordf(const char* tag, const char* fmt, ...);

static std::string RadMakeAbsoluteGamePath(const char* path)
{
    if (!path || !path[0]) return {};

    std::string p(path);
    for (char& c : p) if (c == '\\') c = '/';

    // Si ya es absoluta, devolver tal cual
    if (p[0] == '/' || (p.size() >= 2 && p[1] == ':') || p.find("://") != std::string::npos)
        return p;

    const char* ext = SDL_AndroidGetExternalStoragePath();

    // Fallback seguro
    std::string base = (ext && ext[0]) ? std::string(ext) : std::string("/storage/emulated/0");

    // Normaliza por si ext trae '\'
    for (char& c : base) if (c == '\\') c = '/';

    // Si ext YA apunta al root de tu app (contiene "/Android/data/<pkg>/files")
    // entonces NO volvemos a añadirlo.
    if (base.find("/Android/data/") == std::string::npos)
    {
        base += "/Android/data/org.libsdl.app/files";
    }

    // Asegurar '/' final
    if (!base.empty() && base.back() != '/')
        base.push_back('/');

    return base + p;
}
#endif
*/


// Ahora pongo una nueva version que no hardcodea el paquete org.libsdl y se supone que nos ofrecera mismo comportamiento correcto que la funcion de arriba
#ifdef RAD_ANDROID
#include <SDL_system.h>
#include <string>
#include <unistd.h>

// Round 35: FMV was the one asset path bypassing mod resolution.
// Weak symbols avoid a hard radmovie->radcore link dependency; when
// present they implement launcher order: occluded, mod, vanilla.
extern bool __attribute__((weak)) radSdlDriveIsOccluded(const char* rawFileName);
extern bool __attribute__((weak)) radSdlDriveFindModFile(const char* rawFileName, char* outPath, size_t outSize);
extern "C" __attribute__((weak)) void GameLog_Recordf(const char* tag, const char* fmt, ...);

static std::string RadMakeAbsoluteGamePath(const char* path)
{
    if (!path || !path[0]) return {};

    std::string p(path);
    for (char& c : p) if (c == '\\') c = '/';

    if (p[0] == '/' || (p.size() >= 2 && p[1] == ':') || p.find("://") != std::string::npos)
        return p;

    while (!p.empty() && p[0] == '/')
    {
        p.erase(0, 1);
    }

    if(radSdlDriveIsOccluded && radSdlDriveIsOccluded(p.c_str()))
    {
        if(GameLog_Recordf) GameLog_Recordf("Movie", "[Movie] occluded '%s'", p.c_str());
        return {};
    }
    if(radSdlDriveFindModFile)
    {
        char modPath[1024];
        if(radSdlDriveFindModFile(p.c_str(), modPath, sizeof(modPath)) && modPath[0])
        {
            if(GameLog_Recordf) GameLog_Recordf("Movie", "[Movie] mod file '%s' -> '%s'", p.c_str(), modPath);
            return std::string(modPath);
        }
    }

    // 1. Check in primary public folder: /storage/emulated/0/Simpsons Hit and Run/files/
    std::string primary = std::string("/storage/emulated/0/Simpsons Hit and Run/files/") + p;
    if (access(primary.c_str(), R_OK) == 0)
    {
        return primary;
    }

    // 2. Check in SDL external storage path (Android/data/com.c4rlox.simpsons/files/)
    const char* ext = SDL_AndroidGetExternalStoragePath();
    if (ext && ext[0])
    {
        std::string base = ext;
        for (char& c : base) if (c == '\\') c = '/';
        if (!base.empty() && base.back() != '/') base.push_back('/');
        std::string secondary = base + p;
        if (access(secondary.c_str(), R_OK) == 0)
        {
            return secondary;
        }
    }

    // Default to primary public path
    return primary;
}
#endif


//=============================================================================
// radMoviePlayer::Load
//=============================================================================
/*
void radMoviePlayer::Load( const char * pVideoFileName, unsigned int audioTrackIndex )
{   
    rAssert( m_State == IRadMoviePlayer2::NoData );
    rAssert( pVideoFileName != NULL );

    rDebugPrintf( "radMoviePlayer: Loading %s\n", pVideoFileName );
rDebugPrintf("FFMPEG config: %s\n", avcodec_configuration());
rDebugPrintf("FFMPEG versions: avformat=%u avcodec=%u avutil=%u\n",
             avformat_version(), avcodec_version(), avutil_version());
    m_refIRadStopwatch->Stop( );
    m_refIRadStopwatch->Reset( );

    //
    // Reset the variables
    //

    m_VideoFrameState = VideoFrame_Unlocked;

    SetState( IRadMoviePlayer2::Loading );

    m_pFormatCtx = avformat_alloc_context();
	// --- DEBUG: comprobar que el archivo realmente existe ---
	FILE* f = fopen(pVideoFileName, "rb");
	if(!f) {
    rDebugPrintf("MOVIE fopen FAILED path='%s' errno=%d\n", pVideoFileName, errno);
    SetState(IRadMoviePlayer2::NoData);
    return;
}
else {
    rDebugPrintf("MOVIE fopen OK path='%s'\n", pVideoFileName);
    fclose(f);
}
// ---------------------------------------------------------
    AV_CHK( avformat_open_input( &m_pFormatCtx, pVideoFileName, NULL, NULL ) );
    AV_CHK( avformat_find_stream_info( m_pFormatCtx, NULL ) );

    const AVCodec* pVideoCodec = NULL;
    m_VideoTrackIndex = av_find_best_stream( m_pFormatCtx, AVMEDIA_TYPE_VIDEO, -1, -1, &pVideoCodec, 0 );
    AVCodecParameters* pVideoParams = m_pFormatCtx->streams[m_VideoTrackIndex]->codecpar;
    m_pVideoCtx = avcodec_alloc_context3( pVideoCodec );
    AV_CHK( avcodec_parameters_to_context( m_pVideoCtx, pVideoParams ) );
    AV_CHK( avcodec_open2( m_pVideoCtx, pVideoCodec, NULL ) );

#ifndef RAD_VITAGL
   m_pSwsCtx = sws_getContext(
    pVideoParams->width,
    pVideoParams->height,
    m_pVideoCtx->pix_fmt,   // usar formato real
    pVideoParams->width,
    pVideoParams->height,
    AV_PIX_FMT_BGRA,
    SWS_BILINEAR,
    NULL, NULL, NULL
);
#endif

    if( audioTrackIndex != radMovie_NoAudioTrack )
    {
        const AVCodec* pAudioCodec = NULL;
        m_AudioTrackIndex = av_find_best_stream( m_pFormatCtx, AVMEDIA_TYPE_AUDIO, audioTrackIndex + 1, -1, &pAudioCodec, 0 );
        AVCodecParameters* pAudioParams = m_pFormatCtx->streams[m_AudioTrackIndex]->codecpar;
        m_pAudioCtx = avcodec_alloc_context3( pAudioCodec );
        AV_CHK( avcodec_parameters_to_context( m_pAudioCtx, pAudioParams ) );
        AV_CHK( avcodec_open2( m_pAudioCtx, pAudioCodec, NULL ) );

        AVChannelLayout layout = { AV_CHANNEL_ORDER_NATIVE, 2, AV_CH_LAYOUT_STEREO };
        AV_CHK( swr_alloc_set_opts2( &m_pSwrCtx,
            &layout,
            AV_SAMPLE_FMT_S16,
            pAudioParams->sample_rate,
            &pAudioParams->ch_layout,
            (AVSampleFormat)pAudioParams->format,
            pAudioParams->sample_rate,
            0,
            NULL ) );
        swr_init( m_pSwrCtx );
    }
    else
    {
        m_AudioTrackIndex = 0;
    }

    m_pPacket = av_packet_alloc();
    m_pVideoFrame = av_frame_alloc();
    m_pAudioFrame = av_frame_alloc();

    alGenSources( 1, &m_AudioSource );
    alSourcei( m_AudioSource, AL_SOURCE_RELATIVE, AL_TRUE );

    //
    // Initialize the render strategy & and pass the file to
    // the decoder to deal with
    //

    m_refIRadMovieRenderStrategy->ChangeParameters( pVideoParams->width, pVideoParams->height );

    //
    // Print out some helpful information
    //
    rDebugPrintf( "\nradMoviePlayer: Summary\n" \
                  "     * Resolution         [%dx%d]\n" \
                  "     * Format             [%d]\n" \
                  "     * Audio Track        [%d]\n\n",
        pVideoParams->width, pVideoParams->height,
        pVideoParams->format, m_AudioTrackIndex );

    // The buffered data source's input must be set before the stream player's

    SetState( IRadMoviePlayer2::ReadyToPlay );

    Service( );
}
*/
//=============================================================================
// radMoviePlayer::Unload
//=============================================================================


// NEW LOAD FOR ANDROID 
void radMoviePlayer::Load( const char * pVideoFileName, unsigned int audioTrackIndex )
{
    rAssert( m_State == IRadMoviePlayer2::NoData );
    rAssert( pVideoFileName != NULL );

#ifdef RAD_ANDROID
    std::string resolved = RadMakeAbsoluteGamePath( pVideoFileName );
    const char* moviePath = resolved.c_str();
#else
    const char* moviePath = pVideoFileName;
#endif

    m_refIRadStopwatch->Stop( );
    m_refIRadStopwatch->Reset( );

    // Reset variables
    m_VideoFrameState = VideoFrame_Unlocked;

    SetState( IRadMoviePlayer2::Loading );

    m_pFormatCtx = avformat_alloc_context();

    FILE* f = moviePath[0] ? fopen( moviePath, "rb" ) : NULL;
    if( !f )
    {
#ifdef RAD_ANDROID
        if(GameLog_Recordf) GameLog_Recordf("Movie", "[Movie] open failed '%s' resolved='%s'", pVideoFileName, moviePath);
#endif
        SetState( IRadMoviePlayer2::NoData );
        return;
    }
#ifdef RAD_ANDROID
    if(GameLog_Recordf) GameLog_Recordf("Movie", "[Movie] open ok '%s' resolved='%s'", pVideoFileName, moviePath);
#endif
    fclose( f );

    AV_CHK( avformat_open_input( &m_pFormatCtx, moviePath, NULL, NULL ) );
    AV_CHK( avformat_find_stream_info( m_pFormatCtx, NULL ) );

    const AVCodec* pVideoCodec = NULL;
    m_VideoTrackIndex = av_find_best_stream( m_pFormatCtx, AVMEDIA_TYPE_VIDEO, -1, -1, &pVideoCodec, 0 );
    AVCodecParameters* pVideoParams = m_pFormatCtx->streams[m_VideoTrackIndex]->codecpar;

    m_pVideoCtx = avcodec_alloc_context3( pVideoCodec );
    AV_CHK( avcodec_parameters_to_context( m_pVideoCtx, pVideoParams ) );
    AV_CHK( avcodec_open2( m_pVideoCtx, pVideoCodec, NULL ) );

    // timing base reset
    m_HasPtsBase = false;
    m_PtsBase = 0;
    m_ClockSynced = false;
    m_ClockOffsetMs = 0;
    m_RenderedFirstEarly = false;
    m_LoggedDest = false;

    // default duration fallback based on stream FPS
    m_DefaultFrameDurationMs = 33; // default ~30fps
    AVRational fr = m_pFormatCtx->streams[m_VideoTrackIndex]->avg_frame_rate;
    if( fr.num > 0 && fr.den > 0 )
    {
        double fps = av_q2d( fr );
        if( fps > 1.0 && fps < 240.0 )
        {
            m_DefaultFrameDurationMs = (unsigned int)( 1000.0 / fps + 0.5 );
        }
    }

    // Round 37: the render strategy has ONE 1024x1024 tile
    // (RMV_MAX_NUM_TILES=1, RMV_TEXTURE_MAX_TEX_DIM=1024). Vanilla
    // movies fit, but mod FMV can be 1280x720 (Some Law intro):
    // ChangeParameters then computed 2 tiles and wrote past
    // m_pTile[1], and sws_scale wrote 1280-wide rows into a
    // 1024-wide tile -- heap corruption, SIGABRT right after
    // "[Movie] open ok" on build 134. Downscale decoded output to
    // fit the tile, preserving aspect; display scaling stretches
    // it back to full screen in Render().
    m_OutputWidth = pVideoParams->width;
    m_OutputHeight = pVideoParams->height;
    if( m_OutputWidth > 1024 || m_OutputHeight > 1024 )
    {
        double scale = 1024.0 / m_OutputWidth;
        double scaleY = 1024.0 / m_OutputHeight;
        if( scaleY < scale ) scale = scaleY;
        m_OutputWidth = (int)( m_OutputWidth * scale ) & ~1;
        m_OutputHeight = (int)( m_OutputHeight * scale ) & ~1;
        if( m_OutputWidth < 2 ) m_OutputWidth = 2;
        if( m_OutputHeight < 2 ) m_OutputHeight = 2;
    }
#ifdef RAD_ANDROID
    if(GameLog_Recordf) GameLog_Recordf("Movie", "[Movie] size %dx%d -> output %dx%d", pVideoParams->width, pVideoParams->height, m_OutputWidth, m_OutputHeight);
#endif

#ifndef RAD_VITAGL
    m_pSwsCtx = sws_getContext(
        pVideoParams->width,
        pVideoParams->height,
        m_pVideoCtx->pix_fmt,
        m_OutputWidth,
        m_OutputHeight,
        AV_PIX_FMT_BGRA,
        SWS_BILINEAR,
        NULL, NULL, NULL
    );
#endif

    if( audioTrackIndex != radMovie_NoAudioTrack )
    {
        const AVCodec* pAudioCodec = NULL;

        m_AudioTrackIndex = av_find_best_stream(
            m_pFormatCtx,
            AVMEDIA_TYPE_AUDIO,
            audioTrackIndex + 1,
            -1,
            &pAudioCodec,
            0
        );

        AVCodecParameters* pAudioParams = m_pFormatCtx->streams[m_AudioTrackIndex]->codecpar;

        m_pAudioCtx = avcodec_alloc_context3( pAudioCodec );
        AV_CHK( avcodec_parameters_to_context( m_pAudioCtx, pAudioParams ) );
        AV_CHK( avcodec_open2( m_pAudioCtx, pAudioCodec, NULL ) );

        AVChannelLayout layout = { AV_CHANNEL_ORDER_NATIVE, 2, AV_CH_LAYOUT_STEREO };
        AV_CHK( swr_alloc_set_opts2(
            &m_pSwrCtx,
            &layout,
            AV_SAMPLE_FMT_S16,
            pAudioParams->sample_rate,
            &pAudioParams->ch_layout,
            (AVSampleFormat)pAudioParams->format,
            pAudioParams->sample_rate,
            0,
            NULL
        ) );

        swr_init( m_pSwrCtx );
    }
    else
    {
        m_AudioTrackIndex = 0;
    }

    m_pPacket = av_packet_alloc();
    m_pVideoFrame = av_frame_alloc();
    m_pAudioFrame = av_frame_alloc();

    alGenSources( 1, &m_AudioSource );
    alSourcei( m_AudioSource, AL_SOURCE_RELATIVE, AL_TRUE );

    m_refIRadMovieRenderStrategy->ChangeParameters( m_OutputWidth, m_OutputHeight );

    SetState( IRadMoviePlayer2::ReadyToPlay );

    Service();
}

void radMoviePlayer::Unload( void )
{
    if( m_State != IRadMoviePlayer2::NoData )
    {
        alSourceStop( m_AudioSource );
        FlushAudioQueue();
        alDeleteSources( 1, &m_AudioSource );

#ifndef RAD_VITAGL
        sws_freeContext( m_pSwsCtx );
#endif
        swr_free( &m_pSwrCtx );
        av_packet_free( &m_pPacket );
        av_frame_free( &m_pVideoFrame );
        av_frame_free( &m_pAudioFrame );
        avcodec_free_context( &m_pVideoCtx );
        avcodec_free_context( &m_pAudioCtx );
        avformat_close_input( &m_pFormatCtx );
        avformat_free_context( m_pFormatCtx );

        m_refIRadStopwatch->Stop( );
        m_refIRadStopwatch->Reset( );

        m_VideoFrameState = VideoFrame_Unlocked;

        SetState( IRadMoviePlayer2::NoData );
    }
}

//=============================================================================
// radMoviePlayer::Play
//=============================================================================

void radMoviePlayer::Play( void )
{
    
    if( m_State == IRadMoviePlayer2::ReadyToPlay )
    {
        SetState( IRadMoviePlayer2::Playing );
        InternalPlay( );
    }
    else if( m_State == IRadMoviePlayer2::Loading )
    {
        SetState( IRadMoviePlayer2::LoadToPlay );
    }
}

//=============================================================================
// radMoviePlayer::Pause
//=============================================================================

void radMoviePlayer::Pause( void )
{
    if( m_State == IRadMoviePlayer2::Playing )
    {
        m_refIRadStopwatch->Stop( );
        SetState( IRadMoviePlayer2::ReadyToPlay );
    }
    else if( m_State == IRadMoviePlayer2::LoadToPlay )
    {
        SetState( Loading );
    }
}

//=============================================================================
// radMoviePlayer::SetPan
//=============================================================================

void radMoviePlayer::SetPan( float pan )
{
    // Not supported
}

//=============================================================================
// radMoviePlayer::GetPan
//=============================================================================

float radMoviePlayer::GetPan( void )
{
    return 0.0f;
}

//=============================================================================
// radMoviePlayer::SetVolume
//=============================================================================

void radMoviePlayer::SetVolume( float volume )
{
    // Not supported
}

//=============================================================================
// radMoviePlayer::GetVolume
//=============================================================================

float radMoviePlayer::GetVolume( void )
{
    return 1.0f;
}

//=============================================================================
// radMoviePlayer::GetState
//=============================================================================

IRadMoviePlayer2::State radMoviePlayer::GetState( void )
{
    return m_State;
}

//=============================================================================
// radMoviePlayer::GetVideoFrameInfo
//=============================================================================

bool radMoviePlayer::GetVideoFrameInfo( VideoFrameInfo * frameInfo)
{
    rAssert( frameInfo != NULL );

    if( m_State == IRadMoviePlayer2::Playing ||
        m_State == IRadMoviePlayer2::ReadyToPlay )
    {

        // NEW LINES FOR ANDROID
        if( m_pVideoFrame == NULL )
        {
            return false;
        }
        // END NEW LINES FOR ANDROID


        ( * frameInfo ).Width = m_OutputWidth > 0 ? m_OutputWidth : m_pVideoFrame->width;
        ( * frameInfo ).Height = m_OutputHeight > 0 ? m_OutputHeight : m_pVideoFrame->height;
        return true;
    }
    else
    {
        return false;
    }
}

//=============================================================================
// radMoviePlayer::GetFrameRate
//=============================================================================

float radMoviePlayer::GetFrameRate( void )
{
    // Sweet little lies, frame number is in milliseconds
    return 1000.0f;
}

//=============================================================================
// radMoviePlayer::GetCurrentFrameNumber
//=============================================================================

unsigned int radMoviePlayer::GetCurrentFrameNumber( void )
{
    return m_PresentationTime;
}

//=============================================================================
// radMoviePlayer::Service
//=============================================================================

void radMoviePlayer::Service( void ) {
    //
    // Start off by letting the decoder figure out where it is
    //

    //
    // Now figure out where we are.
    //



    if (m_State == IRadMoviePlayer2::NoData) {
        // Nothing to do
    } else if (m_State == IRadMoviePlayer2::Playing) {
        //
        // If the video frame is unlocked, we can issue the next decode request.
        //

        if (m_VideoFrameState == VideoFrame_Unlocked) {
            //
            // Keep an eye on the states of things to detect the end of the movie
            //

            if (av_read_frame(m_pFormatCtx, m_pPacket) >= 0) {
                if (m_pPacket->stream_index == m_VideoTrackIndex) {
                    AV_CHK(avcodec_send_packet(m_pVideoCtx, m_pPacket));

                    //
                    // Decompress all pending video frames
                    //

                    while (avcodec_receive_frame(m_pVideoCtx, m_pVideoFrame) >= 0) {
                        // Reset the list of render destinations

                        m_refIRadMovieRenderStrategy->ResetDestinations();

                        // Now go through the list destinations until we've filled 
                        // them all up with the freshly decoded data

                        IRadMovieRenderStrategy::LockedDestination dest;

                        while (m_refIRadMovieRenderStrategy->LockNextDestination(&dest) > 0) {
                            uint8_t *pDest = (uint8_t *) dest.m_pDest;

#ifdef RAD_VITAGL
                            memcpy( pDest, m_pVideoFrame->data[0], m_pVideoFrame->linesize[0] * m_pVideoFrame->height );
                            pDest += m_pVideoFrame->linesize[0] * m_pVideoFrame->height;
                            memcpy( pDest, m_pVideoFrame->data[1], m_pVideoFrame->linesize[1] * m_pVideoFrame->height / 2 );
                            pDest += m_pVideoFrame->linesize[1] * m_pVideoFrame->height / 2;
                            memcpy( pDest, m_pVideoFrame->data[2], m_pVideoFrame->linesize[2] * m_pVideoFrame->height / 2 );
#else

                            // Round 38: the tile Lock pitch is NEGATIVE
                            // (bits points at the last texture row, pitch
                            // -4096 for the 1024 tile). Build 135 crashed
                            // inside libswscale (NEON hScale, PC at
                            // exec+0x42f0) scaling 1280x720 straight into
                            // that bottom-up destination, and the round 37
                            // guard compared the signed pitch against
                            // +output*4. Scale into our own positive-stride
                            // buffer instead, then copy rows into the tile
                            // honouring its signed pitch. This also keeps
                            // vanilla-size movies on the same safe path.
                            int destPitchAbs = dest.m_DestPitch < 0 ? -dest.m_DestPitch : dest.m_DestPitch;
                            bool scaled = false;
                            if (dest.m_pDest && m_OutputWidth > 0 && m_OutputHeight > 0 &&
                                dest.m_Width >= (unsigned int)m_OutputWidth &&
                                dest.m_Height >= (unsigned int)m_OutputHeight &&
                                destPitchAbs >= m_OutputWidth * 4)
                            {
                                int bufPitch = m_OutputWidth * 4;
                                size_t bufSize = (size_t)bufPitch * (size_t)m_OutputHeight;
                                if (m_ScaleBuffer.size() < bufSize)
                                    m_ScaleBuffer.resize(bufSize);
                                uint8_t* bufDest = m_ScaleBuffer.data();
                                if (sws_scale(m_pSwsCtx,
                                              m_pVideoFrame->data, m_pVideoFrame->linesize,
                                              dest.m_SrcPosY, m_pVideoFrame->height - dest.m_SrcPosY,
                                              &bufDest, &bufPitch) >= 0)
                                {
                                    for (int row = 0; row < m_OutputHeight; row++)
                                    {
                                        memcpy(pDest + (ptrdiff_t)row * dest.m_DestPitch,
                                               m_ScaleBuffer.data() + (size_t)row * bufPitch,
                                               (size_t)m_OutputWidth * 4);
                                    }
                                    scaled = true;
                                }
#ifdef RAD_ANDROID
                                if (!m_LoggedDest)
                                {
                                    m_LoggedDest = true;
                                    if (GameLog_Recordf) GameLog_Recordf("Movie", "[Movie] dest %ux%u pitch=%d output %dx%d scaled=%d",
                                        dest.m_Width, dest.m_Height, dest.m_DestPitch,
                                        m_OutputWidth, m_OutputHeight, scaled ? 1 : 0);
                                }
#endif
                            }
                            if (scaled)
#endif
                            {
                                AVRational tb = m_pFormatCtx->streams[m_VideoTrackIndex]->time_base;

// elegir PTS robusto
                                int64_t pts = (m_pVideoFrame->best_effort_timestamp !=
                                               AV_NOPTS_VALUE)
                                              ? m_pVideoFrame->best_effort_timestamp
                                              : m_pVideoFrame->pts;

// fijar base del primer PTS para que el tiempo empiece en 0
                                if (!m_HasPtsBase && pts != AV_NOPTS_VALUE) {
                                    m_PtsBase = pts;
                                    m_HasPtsBase = true;
                                }

                                int64_t relPts = (m_HasPtsBase && pts != AV_NOPTS_VALUE) ? (pts -
                                                                                            m_PtsBase)
                                                                                         : 0;

// presentation time en ms relativo
                                m_PresentationTime = (unsigned int) av_rescale_q(relPts, tb,
                                                                                 AVRational{1,
                                                                                            1000});

// duration en ms (con fallback si FFmpeg da 0)
                                unsigned int durMs = 0;
                                int64_t dur = m_pVideoFrame->duration;

                                if (dur > 0) {
                                    durMs = (unsigned int) av_rescale_q(dur, tb,
                                                                        AVRational{1, 1000});
                                }

                                if (durMs == 0) {
                                    durMs = m_DefaultFrameDurationMs;
                                }

                                m_PresentationDuration = durMs;


                                m_VideoFrameState = VideoFrame_Locked;
                            }

                            m_refIRadMovieRenderStrategy->UnlockDestination();
                        }
                    }
                } else if (m_AudioTrackIndex > 0 && m_pPacket->stream_index == m_AudioTrackIndex) {
                    AV_CHK(avcodec_send_packet(m_pAudioCtx, m_pPacket));

                    //
                    // Decompress all pending audio frames
                    //

                    while (avcodec_receive_frame(m_pAudioCtx, m_pAudioFrame) >= 0) {
                        uint8_t *output;
                        int outSamples = swr_get_out_samples(m_pSwrCtx, m_pAudioFrame->nb_samples);
                        av_samples_alloc(&output, NULL, 2, outSamples,
                                         AV_SAMPLE_FMT_S16, 0);
                        outSamples = swr_convert(m_pSwrCtx, &output, outSamples,
                                                 (const uint8_t **) m_pAudioFrame->data,
                                                 m_pAudioFrame->nb_samples);
                        int bufferSize = av_samples_get_buffer_size(NULL, 2,
                                                                    outSamples, AV_SAMPLE_FMT_S16,
                                                                    0);

                        // TODO: Add buffer queuing support to radsound and move this code to that module.
                        ALuint buffer;
                        alGenBuffers(1, &buffer);
                        alBufferData(buffer, AL_FORMAT_STEREO16, output, bufferSize,
                                     m_pAudioFrame->sample_rate);
                        alSourceQueueBuffers(m_AudioSource, 1, &buffer);
                        av_freep(&output);
                    }
                }

                av_packet_unref(m_pPacket);
            } else {
                rDebugChannelPrintf(radMovieDebugChannel2,
                                    "radMoviePlayer: Out of data at [%lld]\n", m_pVideoFrame->pts);

                // We've hit the end of the movie.  Unload!

                Unload();
                return;
            }
        }

        if (m_VideoFrameState == VideoFrame_Locked) {
            //
            // We will render the frame at the appropriate time.  We know that the 
            // image will be presented on a vsync.  As long as the time between now
            // and the presentation time is less than a vsync period, we can begin
            // rendering
            //

            if (m_refIRadMovieRenderLoop != NULL) {
                // If the client gave us a render loop, initiate a render of the new frame.
                // It's okay for us to fall a little behind the presentation time.  We might
                // catch up without dropping frames.  If we do fall far enough behind, throw
                // away frames until we're all the way caught up

                // Tiempo actual del stopwatch
                // Tiempo actual del stopwatch (alineado con PTS)
                unsigned int sw = m_refIRadStopwatch->GetElapsedTime();

                if (!m_ClockSynced && m_HasPtsBase) {
                    // Alinea el reloj al PTS actual (más robusto que asumir 0)
                    m_ClockOffsetMs = sw - m_PresentationTime;
                    m_ClockSynced = true;
                }

                unsigned int currentTime = m_ClockSynced ? (sw - m_ClockOffsetMs) : sw;
// Ventana válida de render
                unsigned int startTime = m_PresentationTime;
                unsigned int endTime =
                        m_PresentationTime + m_PresentationDuration + RAD_MOVIE_PLAYER_VIDEO_LAG;

// --- CASO NORMAL: estamos dentro de la ventana ---
                if (currentTime >= startTime && currentTime <= endTime) {
                    m_refIRadMovieRenderLoop->IterateLoop(this);
                }
// --- CASO ATRASADO: nos hemos pasado ---
                else if (currentTime > endTime) {
                    // Solo desbloqueamos el frame, pero NO paramos audio (esto estaba causando estados raros)
                    m_VideoFrameState = VideoFrame_Unlocked;
                }
// --- CASO ADELANTADO (muy importante para Android) ---
                else {
                    // ADELANTADO: aún no toca presentar este frame.
                    // Para evitar negro inicial, renderiza SOLO la primera vez (primer frame),
                    // luego espera a su tiempo normal.
                    if (!m_RenderedFirstEarly) {
                        m_RenderedFirstEarly = true;
                        m_refIRadMovieRenderLoop->IterateLoop(this);
                    }
                    // Si ya renderizamos el primero, no hacemos nada: esperamos a startTime.
                }
            }
        }
    }
}


//=============================================================================
// radMoviePlayer::SetState
//=============================================================================

void radMoviePlayer::SetState( IRadMoviePlayer2::State state )
{
    if( state != m_State )
    {
        rDebugChannelPrintf( radMovieDebugChannel2, "radMoviePlayer::SetState [%d]\n", state );
        m_State = state;
    }
}

//=============================================================================
// radMoviePlayer::InternalPlay
//=============================================================================

void radMoviePlayer::InternalPlay( void )
{
    m_refIRadStopwatch->Start( );
    Service( );
}

//=============================================================================
// radMoviePlayer::FlushAudioQueue
//=============================================================================

void radMoviePlayer::FlushAudioQueue( void )
{
    // Flush the queue, deleting processed buffers
    ALint processed = 0;
    alGetSourcei( m_AudioSource, AL_BUFFERS_PROCESSED, &processed );
    if( processed > 0 )
    {
        std::vector<ALuint> buffers( processed );
        alSourceUnqueueBuffers( m_AudioSource, processed, buffers.data() );
        alDeleteBuffers( processed, buffers.data() );
    }
}

//=============================================================================
// Function:    radMoviePlayerCreate2
//=============================================================================

IRadMoviePlayer2 * radMoviePlayerCreate2( radMemoryAllocator alloc )
{
	return new( alloc )radMoviePlayer( );
}

//=============================================================================
// Function:    radMovieInitialize2
//=============================================================================

void radMovieInitialize2( radMemoryAllocator alloc )
{
}

//=============================================================================
// Function:    radMovieTerminate2
//=============================================================================

void radMovieTerminate2( void )
{
}

//=============================================================================
// Function:    radMovieService2
//=============================================================================

void radMovieService2( void )
{
    ref< radMoviePlayer > refRadMoviePlayer = radMoviePlayer::GetLinkedClassHead( );

    while( refRadMoviePlayer != NULL )
    {
        refRadMoviePlayer->Service( );

        refRadMoviePlayer = refRadMoviePlayer->GetLinkedClassNext( );
    }
}


//=============================================================================
// Round 44: VideoTextureSupport (Lucas hack). A shader TEX parameter
// that is a VFS path to a Bink file ("/GameData/movies/l2m7_fire.rmv")
// becomes an animated texture: decoded here with FFmpeg (this TU
// already links it for FMV), looped by wall clock, alpha preserved
// (yuva420p -> RGBA/BGRA). The shader loader (pure3d) and the GLES
// texture call these through weak symbols, so no new link dependency
// is introduced; if they are absent or Open fails, the material keeps
// the round-43 transparent placeholder instead of a white wash.
//
// Performance bounds: at most 8 distinct videos open, output capped
// at 1024x1024 power-of-two, decode only when the texture is drawn
// and a new frame is due, at most 16 frames decoded per poll (a long
// stall resyncs the clock instead of spiralling), one cached RGBA
// frame per video shared by every material using the same path.
// Audio tracks are ignored: video textures are silent.
//=============================================================================
#ifdef RAD_ANDROID
namespace
{

struct VideoTexture
{
    std::string key;      // normalized VFS path (registry key)
    std::string path;     // resolved filesystem path
    AVFormatContext* fmt;
    AVCodecContext* dec;
    SwsContext* sws;
    AVFrame* frame;
    AVPacket* pkt;
    int stream;
    int srcW, srcH;
    int outW, outH;
    double fps;
    long totalFrames;     // 0 = unknown
    long curIndex;        // frame index currently in rgba, -1 = none
    unsigned seq;         // increments per decoded frame
    int refs;
    bool started;
    bool broken;          // reopen failed: freeze on last frame
    bool restarted;       // EOF loop restart happened in DecodeNext
    int64_t startMs;
    std::vector<uint8_t> rgba;
    int rgbaBgra;         // -1 = empty, 0 = RGBA, 1 = BGRA

    VideoTexture() : fmt(NULL), dec(NULL), sws(NULL), frame(NULL),
        pkt(NULL), stream(-1), srcW(0), srcH(0), outW(0), outH(0),
        fps(30.0), totalFrames(0), curIndex(-1), seq(0), refs(1),
        started(false), broken(false), restarted(false), startMs(0), rgbaBgra(-1) {}
};

std::vector<VideoTexture*> s_videoTextures;
std::mutex s_videoMutex;
const size_t MAX_VIDEO_TEXTURES = 8;
int s_videoLogCount = 0;

int64_t VideoNowMs()
{
    return (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

void VideoLog(const char* fmt, ...)
{
    if(!GameLog_Recordf || s_videoLogCount >= 64)
        return;
    s_videoLogCount++;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    GameLog_Recordf("Movie", "%s", buf);
}

int Pow2FloorCap(int v)
{
    int p = 32;
    while(p * 2 <= v && p < 1024)
        p *= 2;
    return p;
}

void VideoCloseStream(VideoTexture* vt)
{
    if(vt->sws) { sws_freeContext(vt->sws); vt->sws = NULL; }
    if(vt->dec) { avcodec_free_context(&vt->dec); }
    if(vt->fmt) { avformat_close_input(&vt->fmt); }
    vt->stream = -1;
    vt->rgbaBgra = -1;
}

bool VideoOpenStream(VideoTexture* vt)
{
    // Any failure leaves the stream fully closed, never half-open:
    // a later poll must not seek/flush/receive on a dead context.
    if(avformat_open_input(&vt->fmt, vt->path.c_str(), NULL, NULL) < 0)
        return false;
    if(avformat_find_stream_info(vt->fmt, NULL) < 0)
    {
        VideoCloseStream(vt);
        return false;
    }
    const AVCodec* codec = NULL;
    vt->stream = av_find_best_stream(vt->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if(vt->stream < 0 || !codec)
    {
        VideoCloseStream(vt);
        return false;
    }
    AVCodecParameters* par = vt->fmt->streams[vt->stream]->codecpar;
    vt->dec = avcodec_alloc_context3(codec);
    if(!vt->dec)
    {
        VideoCloseStream(vt);
        return false;
    }
    if(avcodec_parameters_to_context(vt->dec, par) < 0 ||
       avcodec_open2(vt->dec, codec, NULL) < 0)
    {
        VideoCloseStream(vt);
        return false;
    }
    vt->srcW = par->width;
    vt->srcH = par->height;
    if(vt->srcW <= 0 || vt->srcH <= 0)
    {
        VideoCloseStream(vt);
        return false;
    }
    if(vt->outW <= 0)
    {
        // Lucas requires power-of-two video textures; scale down to
        // the largest power of two that fits, capped at 1024.
        vt->outW = Pow2FloorCap(vt->srcW);
        vt->outH = Pow2FloorCap(vt->srcH);
    }
    AVRational fr = vt->fmt->streams[vt->stream]->avg_frame_rate;
    if(fr.num <= 0 || fr.den <= 0)
        fr = vt->fmt->streams[vt->stream]->r_frame_rate;
    double fps = (fr.num > 0 && fr.den > 0) ? av_q2d(fr) : 30.0;
    if(fps < 1.0 || fps > 120.0)
        fps = 30.0;
    vt->fps = fps;
    int64_t nb = vt->fmt->streams[vt->stream]->nb_frames;
    if(nb > 0)
        vt->totalFrames = (long)nb;
    else if(vt->fmt->duration > 0)
        vt->totalFrames = (long)((vt->fmt->duration / (double)AV_TIME_BASE) * fps + 0.5);
    return true;
}

bool VideoRestart(VideoTexture* vt)
{
    if(vt->broken)
        return false;
    // Learn the true frame count at the loop point: nb_frames /
    // duration can overstate it, and chasing an unreachable desired
    // index would decode at full speed for part of every cycle.
    if(vt->curIndex >= 0)
        vt->totalFrames = vt->curIndex + 1;
    // Loop back to the first frame. Bink seeks are usually fine;
    // reopening the file is the reliable fallback.
    if(vt->fmt && vt->dec &&
       av_seek_frame(vt->fmt, vt->stream, 0, AVSEEK_FLAG_BACKWARD) >= 0)
    {
        avcodec_flush_buffers(vt->dec);
    }
    else
    {
        VideoCloseStream(vt);
        if(!VideoOpenStream(vt))
        {
            vt->broken = true;
            VideoLog("[Movie] video texture '%s' loop reopen failed, freezing",
                     vt->key.c_str());
            return false;
        }
    }
    vt->curIndex = -1;
    vt->restarted = true;
    return true;
}

// Decode the next frame into vt->frame. Returns false only on a
// hard failure (caller keeps showing the previous frame).
bool VideoDecodeNext(VideoTexture* vt)
{
    if(vt->broken || !vt->fmt || !vt->dec)
        return false;
    for(int guard = 0; guard < 256; guard++)
    {
        int r = avcodec_receive_frame(vt->dec, vt->frame);
        if(r >= 0)
        {
            vt->curIndex++;
            vt->seq++;
            vt->rgbaBgra = -1;
            return true;
        }
        if(r != AVERROR(EAGAIN) && r != AVERROR_EOF)
            return false;
        if(r == AVERROR_EOF)
        {
            // End of stream: loop. Restart resets curIndex to -1,
            // then keep decoding so this call yields frame 0.
            if(!VideoRestart(vt))
                return false;
            continue;
        }
        r = av_read_frame(vt->fmt, vt->pkt);
        if(r < 0)
        {
            // Flush the decoder; the receive above will then either
            // yield trailing frames or AVERROR_EOF, which loops.
            avcodec_send_packet(vt->dec, NULL);
            continue;
        }
        if(vt->pkt->stream_index == vt->stream)
            avcodec_send_packet(vt->dec, vt->pkt);
        av_packet_unref(vt->pkt);
    }
    return false;
}

bool VideoConvert(VideoTexture* vt, int bgra)
{
    if(vt->rgbaBgra == bgra && !vt->rgba.empty())
        return true;
    if(vt->sws)
    {
        sws_freeContext(vt->sws);
        vt->sws = NULL;
    }
    vt->sws = sws_getContext(vt->srcW, vt->srcH, vt->dec->pix_fmt,
                             vt->outW, vt->outH,
                             bgra ? AV_PIX_FMT_BGRA : AV_PIX_FMT_RGBA,
                             SWS_BILINEAR, NULL, NULL, NULL);
    if(!vt->sws)
        return false;
    vt->rgba.resize((size_t)vt->outW * vt->outH * 4);
    uint8_t* dst[4] = { vt->rgba.data(), NULL, NULL, NULL };
    int dstStride[4] = { vt->outW * 4, 0, 0, 0 };
    // Positive stride into our own buffer only; scaling straight
    // into a negative-pitch destination crashed libswscale in
    // round 38. The caller flips rows while copying out.
    if(sws_scale(vt->sws, vt->frame->data, vt->frame->linesize,
                 0, vt->srcH, dst, dstStride) <= 0)
        return false;
    vt->rgbaBgra = bgra;
    return true;
}

} // namespace

extern "C" void* VideoTexture_Open(const char* vfsPath, int* outW, int* outH)
{
    if(!vfsPath || !vfsPath[0])
        return NULL;
    std::string p(vfsPath);
    for(size_t i = 0; i < p.size(); i++)
        if(p[i] == '\\') p[i] = '/';
    while(!p.empty() && p[0] == '/')
        p.erase(0, 1);
    // "/GameData/..." is the Custom Files VFS root, i.e. the files/
    // folder the mod resolver already knows about.
    const char* gameData = "gamedata/";
    if(p.size() > 9)
    {
        bool match = true;
        for(int i = 0; i < 9; i++)
            if(tolower((unsigned char)p[i]) != gameData[i])
                match = false;
        if(match)
            p.erase(0, 9);
    }

    // Stay inside the VFS: no parent escapes, drives or URLs.
    if(p.empty() || p[0] == '/' ||
       p.find("..") != std::string::npos ||
       p.find(':') != std::string::npos)
        return NULL;

    std::lock_guard<std::mutex> lock(s_videoMutex);
    for(size_t i = 0; i < s_videoTextures.size(); i++)
    {
        if(s_videoTextures[i]->key == p)
        {
            s_videoTextures[i]->refs++;
            if(outW) *outW = s_videoTextures[i]->outW;
            if(outH) *outH = s_videoTextures[i]->outH;
            return s_videoTextures[i];
        }
    }
    if(s_videoTextures.size() >= MAX_VIDEO_TEXTURES)
    {
        VideoLog("[Movie] video texture '%s' refused: %u already open",
                 p.c_str(), (unsigned)s_videoTextures.size());
        return NULL;
    }

    VideoTexture* vt = new VideoTexture();
    vt->key = p;
    vt->path = RadMakeAbsoluteGamePath(p.c_str());
    vt->frame = av_frame_alloc();
    vt->pkt = av_packet_alloc();
    if(vt->path.empty() || !vt->frame || !vt->pkt || !VideoOpenStream(vt))
    {
        VideoLog("[Movie] video texture '%s' failed to open (resolved='%s')",
                 p.c_str(), vt->path.c_str());
        VideoCloseStream(vt);
        if(vt->frame) av_frame_free(&vt->frame);
        if(vt->pkt) av_packet_free(&vt->pkt);
        delete vt;
        return NULL;
    }
    s_videoTextures.push_back(vt);
    if(outW) *outW = vt->outW;
    if(outH) *outH = vt->outH;
    VideoLog("[Movie] video texture '%s' -> '%s' %dx%d -> %dx%d fps=%.2f frames=%ld",
             p.c_str(), vt->path.c_str(), vt->srcW, vt->srcH,
             vt->outW, vt->outH, vt->fps, vt->totalFrames);
    return vt;
}

// Advance by wall clock and, if the current frame is newer than
// *seqInOut, copy it to dst (dstStride may be negative for the
// bottom-up pglTexture storage; the copy is row-wise memcpy, never
// sws_scale). Returns 1 when a frame was copied.
extern "C" int VideoTexture_Poll(void* handle, unsigned char* dst,
                                 int dstStride, int bgra,
                                 unsigned* seqInOut)
{
    if(!handle || !dst || !seqInOut)
        return 0;
    std::lock_guard<std::mutex> lock(s_videoMutex);
    VideoTexture* vt = (VideoTexture*)handle;
    if(vt->broken && vt->seq == *seqInOut)
        return 0;
    int64_t now = VideoNowMs();
    if(!vt->started)
    {
        vt->started = true;
        vt->startMs = now;
        if(vt->curIndex < 0 && !VideoDecodeNext(vt))
            return 0;
    }
    int64_t elapsed = now - vt->startMs;
    if(elapsed < 0)
        elapsed = 0;
    long desired = (long)(elapsed * vt->fps / 1000.0);
    if(vt->totalFrames > 0)
        desired %= vt->totalFrames;
    if(desired < vt->curIndex)
    {
        if(!VideoRestart(vt))
            return 0;
    }
    int steps = 0;
    while(vt->curIndex < desired && steps < 16)
    {
        if(!VideoDecodeNext(vt))
            break;
        steps++;
        if(vt->restarted)
        {
            // Looped during this poll: resync the clock to the
            // frame we have instead of chasing the pre-loop target.
            vt->restarted = false;
            vt->startMs = now - (int64_t)(vt->curIndex * 1000.0 / vt->fps);
            break;
        }
    }
    if(vt->curIndex < desired)
    {
        // Fell far behind (stall, pause, off-screen): resync the
        // clock to the frame we have instead of decoding a burst.
        vt->startMs = now - (int64_t)(vt->curIndex * 1000.0 / vt->fps);
    }
    if(vt->curIndex < 0 || vt->seq == *seqInOut)
        return 0;
    if(!VideoConvert(vt, bgra))
        return 0;
    const unsigned char* src = vt->rgba.data();
    int rowBytes = vt->outW * 4;
    for(int y = 0; y < vt->outH; y++)
        memcpy(dst + (ptrdiff_t)y * dstStride, src + (size_t)y * rowBytes, rowBytes);
    *seqInOut = vt->seq;
    return 1;
}

extern "C" void VideoTexture_Close(void* handle)
{
    if(!handle)
        return;
    std::lock_guard<std::mutex> lock(s_videoMutex);
    VideoTexture* vt = (VideoTexture*)handle;
    if(--vt->refs > 0)
        return;
    for(size_t i = 0; i < s_videoTextures.size(); i++)
    {
        if(s_videoTextures[i] == vt)
        {
            s_videoTextures.erase(s_videoTextures.begin() + i);
            break;
        }
    }
    VideoCloseStream(vt);
    if(vt->frame) av_frame_free(&vt->frame);
    if(vt->pkt) av_packet_free(&vt->pkt);
    delete vt;
}
#else
extern "C" void* VideoTexture_Open(const char*, int*, int*) { return NULL; }
extern "C" int VideoTexture_Poll(void*, unsigned char*, int, int, unsigned*) { return 0; }
extern "C" void VideoTexture_Close(void*) {}
#endif // RAD_ANDROID

#endif // ! RAD_MOVIEPLAYER_USE_BINK
