//===========================================================================
// Copyright (C) 2000 Radical Entertainment Ltd.  All rights reserved.
//
// Component:   Scrooby Runtime Component
//
// Description: this object coordinates the Pure3dObject widget
//
// Authors:     Wilkin Ng, Ian Gipson, Mike Perzel
//
// Revisions        Date            Author    Revision
//                    2000/03/29        WNG        Created
//                    2000/12/22        IJG        Revised Big Time
//                  2001/01/07      MP      Altered for new loading/rendering methods
//
//===========================================================================
#include <p3d/anim/multicontroller.hpp>
#include <p3d/camera.hpp>
#include <p3d/drawable.hpp>
#include <p3d/matrixstack.hpp>
#include <p3d/utility.hpp>
#include <p3d/view.hpp>
#include <p3d/scenegraph/scenegraph.hpp>
#include <p3d/light.hpp>
#include "utility/debugMessages.h"
#include "FeApp.h"
#include "FePure3dObject.h"
#include "FeResourceEntry.h"
#include "FeScreen.h"
#include <radmath/radmath.hpp>
#include <cstring>
#include "ResourceManager/FeResourceManager.h"

// TC [HACK]: Override camera settings.
//
//#define OVERRIDE_CAMERA_SETTINGS

// Implemented in libs/radcore modloader_lua.cpp: true when the active
// mod requires the NoMainMenuCameraAnimations hack.
extern "C" int ModLoader_NoMainMenuCameraAnimations( void );

namespace
{
    // Entity text names are not stored in release builds:
    // tEntity::GetName() always returns "NO_NAME_TEXT" there
    // (see p3d/entity.hpp). Compare UIDs instead, which are
    // always present and are what inventory lookup uses.
    bool IsFrontendCameraController( tMultiController* controller )
    {
        static const tUID cameraControllerUID =
            tEntity::MakeUID( "FE_CameraController" );
        return controller != NULL &&
               controller->GetUID() == cameraControllerUID;
    }

    bool HasFrontendCameraTrack( tMultiController* controller )
    {
        static const tUID cameraTrackUID =
            tEntity::MakeUID( "CAM_FE_Camera" );
        if( controller == NULL )
        {
            return false;
        }
        for( unsigned i = 0; i < controller->GetNumTracks(); ++i )
        {
            tFrameController* track = controller->GetTrack( i );
            if( track != NULL && track->GetUID() == cameraTrackUID )
            {
                return true;
            }
        }
        return false;
    }

    const char* KnownFrontendEntityName( tEntity* entity,
                                         const char* knownName )
    {
        if( entity == NULL )
        {
            return "(null)";
        }
        return entity->GetUID() == tEntity::MakeUID( knownName )
            ? knownName : "(other)";
    }
}
#if defined(RAD_ANDROID)
extern "C" void RadSdlDrive_LogModMessage( const char* fmt, ... );
#endif

namespace Scrooby
{
    float g_CameraNearPlane = 1.0f;
    float g_CameraFarPlane = 1000.0f;
}

//===========================================================================
// FePure3dObject::FePure3dObject
//===========================================================================
// Description: Constructor.
//
// Parameters:    name - the name assinged to this object in the builder
//              x - x position (left)
//              y - y position (bottom)
//
//===========================================================================
FePure3dObject::FePure3dObject
( 
    const tName& name,
    int x,
    int y
)
:   FeBoundedDrawable( name ),
    m_View( NULL ),
    m_Camera( NULL ),
    m_MultiController( NULL ),
    m_RuntimeDrawable( NULL ),
    m_DefaultLight( NULL ),
    m_numLightsAdded( 0 ),
    m_alias( NULL ),
    m_CameraNearPlane( 1.0f ),
    m_CameraFarPlane( 1000.0f ),
    m_drawableTranslateX( 0.0f ),
    m_drawableTranslateY( 0.0f ),
    m_drawableTranslateZ( 0.0f ),
    m_drawableScale( 1.0f ),
    m_drawableRotationY( 0.0f ),
    m_alreadyRendered( false ),
    m_colourWriteEnabled( true ),
    m_clearDepthBufferEnabled( false ),
    m_zbufferEnabled( true ),
    m_isWideScreenCorrectionEnabled( false )
{
    NormalizeCoord( x, y, mPosX, mPosY );
/*
    // un-do aspect ratio factor in y-coord
    float width = FeApp::GetInstance()->GetScreenWidth();
    float height = FeApp::GetInstance()->GetScreenHeight();
    mPosY *= width / height;
*/
    Reset();
    m_alias = new PascalCString();
}



//===========================================================================
// FePure3dObject::~FePure3dObject
//===========================================================================
// Description: Destructor.
//
//===========================================================================
FePure3dObject::~FePure3dObject()
{
    // remove all lights that were added to view
    //
    for( unsigned int i = 0; i < m_numLightsAdded; i++ )
    {
        if( m_View != NULL && m_lightsAdded[ i ] < MAX_NUM_LIGHTS )
        {
            m_View->RemoveLight( m_lightsAdded[ i ] );
        }
    }
    m_numLightsAdded = 0;

    if( m_DefaultLight != NULL )
    {
        m_DefaultLight->Release();
        m_DefaultLight = NULL;
    }

    if( m_View != NULL )
    {
        m_View->Release();
        m_View = NULL;
    }

    if( m_Camera != NULL )
    {
        m_Camera->Release();
        m_Camera = NULL;
    }

    if( m_MultiController != NULL )
    {
        m_MultiController->Release();
        m_MultiController = NULL;
    }

    if( m_RuntimeDrawable != NULL )
    {
        m_RuntimeDrawable->Release();
        m_RuntimeDrawable = NULL;
    }

    delete m_alias;
}


//===========================================================================
// FePure3dObject::Reset
//===========================================================================
// Description: resets the object to where it started, with default colors, 
//              etc
//
//===========================================================================
void FePure3dObject::Reset()
{
    FeBoundedDrawable::Reset();
    SetAlpha( 1.0f );
    tColour t( 255, 255, 255 );
    SetColour( t );
    mViewTranslateX = mViewTranslateY = 0.0f;
}

//===========================================================================
// FePure3dObject::SetupCamera
//===========================================================================
// Description: Sets up the camera internally - handles reference counting
//
//===========================================================================
void FePure3dObject::SetupCamera()
{
    tCamera* oldCamera = m_Camera;
    m_Camera = GetCamera();
    if( m_Camera != NULL )
    {
        m_Camera->AddRef();
    }
    if( oldCamera != NULL )
    {
        oldCamera->Release();
    }
}

//===========================================================================
// FePure3dObject::SetupMultiController
//===========================================================================
// Description: Sets up the multicontroller internally - handles reference 
//              counting
//
//===========================================================================
void FePure3dObject::SetupMultiController()
{
    tMultiController* oldController = m_MultiController;
    m_MultiController = GetMultiController();
    if( m_MultiController != NULL )
    {
        m_MultiController->AddRef();
    }
    if( oldController != NULL )
    {
        oldController->Release();
    }
}


//===========================================================================
// FePure3dObject::Update
//===========================================================================
// Description: Renders the pure3d object to the screen
//
//===========================================================================
void FePure3dObject::Update( float elapsedTime )
{
    AdvanceAnimation( elapsedTime );
}


//===========================================================================
// FePure3dObject::Display
//===========================================================================
// Description: Renders the pure3d object to the screen
//
//===========================================================================
void FePure3dObject::Display()
{
    Render();
}

//===========================================================================
// FePure3dObject::Add3dModel
//===========================================================================
// Description: Sets the resource entry for the pure3d object
//
// Constraints:   NONE
//
// Parameters:    resourceID - the index of the resource in the ResourceManager
//
//===========================================================================
void FePure3dObject::Add3dModel( const char* alias )
{
    *m_alias = alias;
}

//===========================================================================
// FePure3dObject::SetCameraZ
//===========================================================================
// Description: allows you to set the camera that the P3D object uses when
//              rendering
//
// Parameters:    camera - tPointCamera* to the camera that we're using
//
//===========================================================================
void FePure3dObject::SetCamera( tCamera* camera )
{
    if( m_Camera )
    {
        m_Camera->Release();
    }
    m_Camera = camera;
    if( m_Camera )
    {
        m_Camera->AddRef();

        m_CameraNearPlane = m_Camera->GetNearPlane();
        m_CameraFarPlane = m_Camera->GetFarPlane();
    }
}

//===========================================================================
// FePure3dObject::GetCamera
//===========================================================================
// Description: get the pointer to the camera we're using to draw this thing
//
// Return:      the pointer to the camera
//
//===========================================================================
tCamera* FePure3dObject::GetCamera()
{
    return m_Camera;
}

//===========================================================================
// FePure3dObject::GetMultiController
//===========================================================================
// Description: get the pointer to the underlying MultiController
//
// Return:      the pointer to the underlying MultiController
//
//===========================================================================
tMultiController* FePure3dObject::GetMultiController()
{
    return m_MultiController;
}

//===========================================================================
// FePure3dObject::AdvanceAnimation
//===========================================================================
// Description: Sends a time to the animation controller to allow it to advance
//
// Parameters: deltaTime - time elapsed
//
//===========================================================================
void FePure3dObject::AdvanceAnimation( float deltaTime )
{
    if( m_MultiController != NULL )
    {
        // NoMainMenuCameraAnimations: mods that require this hack
        // author a static frontend scene; the vanilla FE camera
        // animation sweeps through the gag scene in close-up and
        // ruins it. Hold the camera at its first frame, which is
        // the authored wide establishing pose (the animation cuts
        // back to exactly that pose several times).
        //
        // SetFrame() alone only records the frame; the pose is
        // applied by Advance()/Update(). Rounds 23-24 called
        // SetFrame(0) and returned, so the camera pose was never
        // applied at all and the menu rendered black. Advance the
        // scene normally (props/visibility tracks keep animating),
        // then re-apply frame 0 on just the camera track.
        //
        // There is only one CAM_FE_Camera track in the frontend:
        // in camset.p3d's FE_CameraController (21 tracks). The
        // gag/TV/racecar/homer/glow controllers have 1-2 pose or
        // visibility tracks and no camera track (round 26 log
        // frozen=0 for them is expected, not a missed hold), and
        // FeResourceManager::GetCamera() resolves "FE_Camera" by
        // inventory lookup, so every object renders through the
        // one shared camera that this track animates.
        //
        // Round 26 still showed a huge close-up because the hold
        // never reached frame 0: screen transitions run the
        // FE_CameraController over a frame range (intro
        // 721..770, options 530..560, ...), and
        // StartTransitionAnimation's SetFrameRange() propagates
        // that range to every track. tBlendFrameController::
        // SetFrame() passes through tAnimation::MakeValidFrame(),
        // which clamps a frame below the range to the range
        // minimum, so SetFrame(0) during the intro actually
        // applied frame 721 -- build 103's glowhomr first-render
        // camPos (1.090,0.254,1.489) is exactly the frame-721
        // pose. After the transition the controller is detached
        // (CGuiScreen sets it to NULL), leaving the shared
        // camera parked at that close-up pose. Widen the camera
        // track's range back to the full animation before
        // holding frame 0; the next transition's SetFrameRange()
        // re-imposes its range on all tracks, so nothing else
        // is affected.
        // Round 27 held only the CAM track at frame 0 while the
        // other 20 FE_CameraController tracks ran the 721..770
        // intro transition and parked at frame 770. Camera pose
        // at 0 and 770 is identical, but the visibility tracks
        // are not: PVIS_joint9 (the camera-attached backdrop /
        // black iris cylinder mods author as their menu
        // background, visible only frames 0..79) is hidden at
        // 770, and the EXP close/group2 tracks differ too.
        // Build 104 therefore had the correct camera but no
        // backdrop: cyan clear colour with floating vanilla gag
        // objects behind the logo. The authored static menu
        // state is the whole controller at frame 0, so hold
        // every track of the FE_CameraController there. Other
        // frontend objects (gag/TV/racecar/homer/glow) keep
        // animating normally behind/in front of the backdrop.
        //
        // Round 28 held the tracks but never advanced the
        // multicontroller itself, which froze the frontend
        // state machine: CGuiScreenIntroTransition starts the
        // 721..770 transition with the foreground layers (logo
        // and menu text) at alpha 0, fades them in over the
        // last 20 frames, and only completes -- detaching the
        // controller, decrementing the pending-transition
        // count and going to the main menu -- when
        // controller->GetFrame() >= controller->GetNumFrames().
        // GetFrame() is the multicontroller's own clock, so
        // with no Advance() it stayed at 0 of 49 forever:
        // build 105 showed only the backdrop, no logo/options,
        // and input never reached a running menu. The same
        // completion check gates every screen transition
        // (options, load game, new game, ...).
        //
        // So advance the multicontroller normally -- its clock
        // drives transition timing, fade-in and completion --
        // and only then override every track back to the
        // static frame-0 pose for rendering. When the
        // transition completes the screen detaches the
        // controller, leaving the tracks parked at frame 0.
        if( ModLoader_NoMainMenuCameraAnimations() )
        {
            if( IsFrontendCameraController( m_MultiController ) ||
                HasFrontendCameraTrack( m_MultiController ) )
            {
                m_MultiController->Advance( deltaTime );
                unsigned tracksHeld = 0;
                for( unsigned i = 0;
                     i < m_MultiController->GetNumTracks(); ++i )
                {
                    tFrameController* track =
                        m_MultiController->GetTrack( i );
                    if( track != NULL )
                    {
                        track->SetFrameRange(
                            0.0f, track->GetNumFrames() );
                        track->SetFrame( 0.0f );
                        track->Advance( 0.0f );
                        ++tracksHeld;
                    }
                }
#if defined(RAD_ANDROID)
                static int s_holdLogCount = 0;
                if( s_holdLogCount < 4 )
                {
                    ++s_holdLogCount;
                    rmt::Vector camPos( 0.0f, 0.0f, 0.0f );
                    if( m_Camera != NULL )
                    {
                        m_Camera->GetWorldPosition( &camPos );
                    }
                    RadSdlDrive_LogModMessage(
                        "[Frontend] NoMainMenuCameraAnimations "
                        "hold alias='%s' controllerUID=%llx "
                        "heldFrame=0.00 tracksHeld=%u/%u "
                        "transitionFrame=%.2f/%.2f "
                        "camPtr=%p camPos=(%.3f,%.3f,%.3f)",
                        m_alias
                            ? static_cast<const char*>( *m_alias )
                            : "(null)",
                        (unsigned long long)
                            m_MultiController->GetUID(),
                        tracksHeld,
                        m_MultiController->GetNumTracks(),
                        m_MultiController->GetFrame(),
                        m_MultiController->GetNumFrames(),
                        static_cast<void*>( m_Camera ),
                        camPos.x, camPos.y, camPos.z );
                }
#endif
            }
            else
            {
                m_MultiController->Advance( deltaTime );
            }
            return;
        }
        m_MultiController->Advance( deltaTime );
    }
}

//===========================================================================
// FePure3dObject::Render
//===========================================================================
// Description: Render the 3d object to the screen in our own view
//
//===========================================================================
void FePure3dObject::Render()
{
    // get the current view window
    //
    tView* currentView = p3d::context->GetView();
    if( currentView == NULL )
    {
        return;
    }
    rAssert( currentView );

    // get the original camera
    //
    tCamera* originalCamera = currentView->GetCamera();
    if( originalCamera == NULL )
    {
        return;
    }
    originalCamera->AddRef();

    if( !m_alreadyRendered )
    {
        m_alreadyRendered = true;

        // save reference to the rendering view
        //
        if( m_View == NULL )
        {
            m_View = currentView;
            m_View->AddRef();
        }

        // Try and set up the drawable, camera, and multi-controller
        //
        int index = FeApp::GetInstance()->GetFeResourceManager().GetIndex( static_cast< const char* >( *m_alias ) );

        tDrawable* drawable = GetDrawable();
        if( drawable == NULL )
        {
            SetDrawable( dynamic_cast<tDrawable*>( FeApp::GetInstance()->GetFeResourceManager().GetResource( index ) ) );
            drawable = GetDrawable();

            if( drawable != NULL )
            {
                tShaderIntBroadcast colourWrite(PDDI_SP_COLOURWRITE, m_colourWriteEnabled ? PDDI_WRITE_ALL : PDDI_WRITE_ALPHA);
                drawable->ProcessShaders(colourWrite);
            }
        }

        // rAssert( drawable != NULL );

        if( GetCamera() == NULL )
        {
            tCamera* camera = FeApp::GetInstance()->GetFeResourceManager().GetCamera( index );
            if( camera != NULL )
            {
                SetCamera( camera );
            }
        }

        if( GetMultiController() == NULL )
        {
            tMultiController* multiController = FeApp::GetInstance()->GetFeResourceManager().GetMultiController( index );
            if( multiController != NULL )
            {
                SetMultiController( multiController );
            }
        }
#if defined(RAD_ANDROID)
        float minFrame = 0.0f;
        float maxFrame = 0.0f;
        if( m_MultiController != NULL )
        {
            m_MultiController->GetFrameRange( minFrame, maxFrame );
        }
        rmt::Vector camPos( 0.0f, 0.0f, 0.0f );
        rmt::Vector camLook( 0.0f, 0.0f, 0.0f );
        if( m_Camera != NULL )
        {
            m_Camera->GetWorldPosition( &camPos );
            m_Camera->GetWorldLookAtDirection( &camLook );
        }
        RadSdlDrive_LogModMessage(
            "[Frontend] Pure3dObject '%s' camera='%s' cameraUID=%llx "
            "camPtr=%p controller='%s' controllerUID=%llx frame=%.2f "
            "range=%.2f..%.2f tracks=%u fovDeg=%.2f aspect=%.4f "
            "near=%.3f far=%.1f noMainMenuCameraAnimations=%d frozen=%d "
            "hasCamTrack=%d staticFrame=0 camPos=(%.3f,%.3f,%.3f) "
            "camLook=(%.3f,%.3f,%.3f)",
            m_alias ? static_cast<const char*>(*m_alias) : "(null)",
            KnownFrontendEntityName( m_Camera, "FE_Camera" ),
            m_Camera ? (unsigned long long)m_Camera->GetUID() : 0ULL,
            static_cast<void*>( m_Camera ),
            KnownFrontendEntityName( m_MultiController,
                                     "FE_CameraController" ),
            m_MultiController
                ? (unsigned long long)m_MultiController->GetUID() : 0ULL,
            m_MultiController ? m_MultiController->GetFrame() : -1.0f,
            minFrame, maxFrame,
            m_MultiController ? m_MultiController->GetNumTracks() : 0,
            m_Camera ? m_Camera->GetFieldOfView() * 57.2957795f : 0.0f,
            m_Camera ? m_Camera->GetAspectRatio() : 0.0f,
            m_Camera ? m_Camera->GetNearPlane() : 0.0f,
            m_Camera ? m_Camera->GetFarPlane() : 0.0f,
            ModLoader_NoMainMenuCameraAnimations(),
            ( ModLoader_NoMainMenuCameraAnimations() &&
              ( HasFrontendCameraTrack( m_MultiController ) ||
                IsFrontendCameraController( m_MultiController ) ) )
                ? 1 : 0,
            HasFrontendCameraTrack( m_MultiController ) ? 1 : 0,
            camPos.x, camPos.y, camPos.z,
            camLook.x, camLook.y, camLook.z );
#endif
    }

    if( m_RuntimeDrawable == NULL )
    {
        // nothing to draw, return
        //
        return;
    }

    // clear the depth buffer, if enabled
    //
    if( m_clearDepthBufferEnabled )
    {
        p3d::pddi->Clear( PDDI_BUFFER_DEPTH );
    }

    // push the view state
    //
    p3d::pddi->PushState( PDDI_STATE_VIEW );

    // set colour write
    //
    p3d::pddi->SetColourWrite( m_colourWriteEnabled,
                               m_colourWriteEnabled,
                               m_colourWriteEnabled,
                               true );

    // save z-buffer setting
    //
    bool oldZBufferEnabled = p3d::pddi->IsZBufferEnabled();
    p3d::pddi->EnableZBuffer( m_zbufferEnabled );

#ifdef RAD_XBOX
    // save cull mode setting
    //
    pddiCullMode oldCullMode = p3d::pddi->GetCullMode();
    p3d::pddi->SetCullMode( PDDI_CULL_NORMAL );
#endif

    p3d::stack->Push();

    // get the window, and the scissor region right
    float width;
    float height;
    FeDrawable::NormalizeCoord( m_width, m_height, width, height );

    // Aspect gets doublely assigned to the height, so we'll just make it proper
    height = (float)m_height / FeApp::GetInstance()->GetScreenHeight();

    // TC: Aspect also gets doubly assigned to the y-coord,
    //     so we'll just undo one of them
    float posY = mPosY * FeApp::GetInstance()->GetScreenWidth() /
                         FeApp::GetInstance()->GetScreenHeight();

    float posX = mPosX;

    // TC: Hack!! (for SRR2 HUD map)
    //
    static const float WIDE_SCREEN_CORRECTION_SCALE = (4.0f / 3.0f) * (9.0f / 16.0f);
    if( m_isWideScreenCorrectionEnabled && p3d::display->IsWidescreen() )
    {
        width *= WIDE_SCREEN_CORRECTION_SCALE;
        posX = (posX - 0.5f) * WIDE_SCREEN_CORRECTION_SCALE + 0.5f;
    }

    float l = posX + mViewTranslateX;
    float r = l + width;
    float b = 1.0f - (posY - mViewTranslateY);
    float t = b - height;  //Bottom and top are in reversed P3D coordinates

    // put the new camera on the stack
    
    p3d::stack->LoadIdentity();
    currentView->SetCamera( m_Camera );

    if( m_Camera )
    {
//        m_Camera->SetNearPlane( m_CameraNearPlane );
//        m_Camera->SetFarPlane( m_CameraFarPlane );

#ifdef OVERRIDE_CAMERA_SETTINGS
        m_Camera->SetNearPlane( Scrooby::g_CameraNearPlane );
        m_Camera->SetFarPlane( Scrooby::g_CameraFarPlane );
#endif
        m_Camera->SetState();
        p3d::context->LoadViewMatrix( m_Camera->GetWorldToCameraMatrix(), m_Camera->GetCameraToWorldMatrix() );
    }

    p3d::pddi->SetViewWindow(l, t, r, b);

    // TC [BUG FIX]: need to set 'm_rect' data first with FeDrawable::SetClip
    //               before calling pddi->SetScissor
    //
    FeDrawable::SetClip( l, b, r, t );
    p3d::pddi->SetScissor( &m_rect );

    // get the transform matrix
    // we dont want FeBoundedDrawable::GetMatrix() which have the extra offset
    // since can't justify 3d object

    // MIKE IMPROVE : is this Always just the identity?
    p3d::stack->Multiply( *FeDrawable::GetMatrix() );

    // apply any drawable transformations
    //
    p3d::stack->Scale( m_drawableScale );
    if( m_drawableRotationY != 0.0f )
    {
        // yaw about the model's own origin (ground offset below is
        // along Y, so it is unaffected by the rotation)
        //
        p3d::stack->RotateY( m_drawableRotationY );
    }
    p3d::stack->Translate( m_drawableTranslateX, m_drawableTranslateY, m_drawableTranslateZ );

    // draw the damn thing!
    //
    rAssert( m_RuntimeDrawable != NULL );
    if( m_RuntimeDrawable != NULL )
    {
        sg::Scenegraph* sgDrawable = dynamic_cast<sg::Scenegraph*>( m_RuntimeDrawable );
        if( sgDrawable == NULL || sgDrawable->GetRoot() != NULL )
        {
            tLight* activatedLights[ MAX_NUM_LIGHTS ];
            unsigned int numActivated = 0;

            if( sgDrawable != NULL )
            {
                sg::LightGroupIterator it( sgDrawable );
                for( it.First(); !it.IsDone() && numActivated < MAX_NUM_LIGHTS; it.Next() )
                {
                    if( it.GetLightGroup() != NULL )
                    {
                        tLightGroup* lightGroup = it.GetLightGroup()->GetLights();
                        if( lightGroup != NULL )
                        {
                            for( int i = 0; i < lightGroup->GetNumLights() && numActivated < MAX_NUM_LIGHTS; i++ )
                            {
                                tLight* pLight = lightGroup->GetLight( i );
                                if( pLight != NULL )
                                {
                                    pLight->Activate( numActivated );
                                    activatedLights[ numActivated++ ] = pLight;
                                }
                            }
                        }
                    }
                }
            }

            if( m_DefaultLight != NULL && numActivated < MAX_NUM_LIGHTS )
            {
                m_DefaultLight->Activate( numActivated );
                activatedLights[ numActivated++ ] = m_DefaultLight;
            }

            m_RuntimeDrawable->Display();

            for( unsigned int i = 0; i < numActivated; i++ )
            {
                if( activatedLights[ i ] != NULL )
                {
                    activatedLights[ i ]->Deactivate();
                }
            }
        }
    }

    // restore everything we changed
    //
    originalCamera->SetState();
    currentView->SetCamera( originalCamera );
    originalCamera->Release();

    p3d::stack->Pop();

#ifdef RAD_XBOX
	// restore cull mode
    //
    p3d::pddi->SetCullMode( oldCullMode );
#endif

    // restore z-buffer test
    //
    p3d::pddi->EnableZBuffer( oldZBufferEnabled );

    // restore colour write
    //
    p3d::pddi->SetColourWrite( true, true, true, true );

    // pop the view state
    //
    p3d::pddi->PopState( PDDI_STATE_VIEW );
}

//===========================================================================
// FePure3dObject::GetMatrix
//===========================================================================
// Description: returns the transformation matrix.  Overrides
//              FeBoundedDrawable::GetMatrix, because we don't need the overhead
//
// Return:      pointer to the transformation matrix
//
//===========================================================================
rmt::Matrix* FePure3dObject::GetMatrix()
{
    // Do we need to recalculate the view
    return &m_matrix; // not used since we render in our own view
}

//===========================================================================
// FePure3dObject::GetMatrix
//===========================================================================
// Description: returns the transformation matrix.  Overrides
//              FeBoundedDrawable::GetMatrix, because we don't need the overhead
//
// Return:      pointer to the transformation matrix
//
//===========================================================================
const rmt::Matrix* FePure3dObject::GetMatrix() const
{
    return &m_matrix;
}


//===========================================================================
// FePure3dObject::RecalcView
//===========================================================================
// Description: recalc view position and aspect ratio, reposition camera
//
//===========================================================================
void FePure3dObject::RecalcView()
{
    //alter the clip rectangle to reflect the new l/r/t/b of the bounding box
    float width;
    float height;
    FeDrawable::NormalizeCoord( m_width, m_height, width, height );
    FeDrawable::SetClip( mPosX, mPosY, mPosX + width, mPosY + height );
}

//===========================================================================
// FePure3dObject::Translate
//===========================================================================
// Description: Overrides FeDrawable::Translate so we don't modify the matrix
//              stack, just the view
//
// Parameters:    x,y - integral amounts to translate by (in screen coordinates)
//
//===========================================================================
void FePure3dObject::Translate( int x, int y )
{
    float transX, transY;
    FeDrawable::NormalizeCoord( x, y, transX, transY );

    mViewTranslateX += transX;
    mViewTranslateY += transY;
}

//===========================================================================
// FePure3dObject::SetTranslation
//===========================================================================
// Description: Overrides FeDrawable::SetTranslation so we don't modify the matrix
//              stack, just the view
//
// Parameters:    x,y - new integral translation amounts (in screen coordinates)
//
//===========================================================================
void FePure3dObject::SetTranslation( int x, int y )
{
    float transX, transY;
    FeDrawable::NormalizeCoord( x, y, transX, transY );
    mViewTranslateX = transX;
    mViewTranslateY = transY;
}

//===========================================================================
// FePure3dObject::ResetTransformation
//===========================================================================
// Description: Since the other translation methods are overridde, this one
//              must be too in order to compensate for them
//
//===========================================================================
void FePure3dObject::ResetTransformation()
{
    FeBoundedDrawable::ResetTransformation();
    mViewTranslateX = mViewTranslateY = 0.0f;
    
    m_isDirty = true;
}

//===========================================================================
// FePure3dObject::GetDrawable
//===========================================================================
// Description: Returns the current drawable object
//
// Returns:        pointer to tDrawable object
//
//===========================================================================
tDrawable* FePure3dObject::GetDrawable()
{
    return m_RuntimeDrawable;
}

//===========================================================================
// FePure3dObject::SetDrawable
//===========================================================================
// Description: Sets the new pure3d drawable this object will display
//
// Parameters:    drawable - pointer to tDrawable object
//
//===========================================================================
void FePure3dObject::SetDrawable( tDrawable* drawable )
{
    if( m_RuntimeDrawable )
    {
        m_RuntimeDrawable->Release();
    }
    m_RuntimeDrawable = drawable;
    if( m_RuntimeDrawable )
    {
        m_RuntimeDrawable->AddRef();
    }
    m_drawable = m_RuntimeDrawable;
}

//===========================================================================
// FePure3dObject::SetMultiController
//===========================================================================
// Description: Sets the new pure3d multi-controller for the pure3d object
//
// Parameters:    controller - pointer to tMultiController object
//
//===========================================================================
void FePure3dObject::SetMultiController( tMultiController* controller )
{
    if( m_MultiController )
    {
        m_MultiController->Release();
    }
    m_MultiController = controller;
    if( m_MultiController )
    {
        m_MultiController->AddRef();
        m_MultiController->Advance( 0.0f );
    }
}

//===========================================================================
// FePure3dObject::SetDefaultLight
//===========================================================================
// Description: Add a default light to the p3d object's rendering view
//
// Parameters:  pointer to a tLight object
//
//===========================================================================
void FePure3dObject::SetDefaultLight( tLight* light )
{
    if( m_DefaultLight != NULL )
    {
        m_DefaultLight->Release();
        m_DefaultLight = NULL;
    }

    if( light != NULL )
    {
        m_DefaultLight = light;
        m_DefaultLight->AddRef();
    }
}

