//=============================================================================
// Copyright (C) 2002 Radical Entertainment Ltd.  All rights reserved.
//
// File:        firstpersoncam.cpp
//
// Description: Implement FirstPersonCam
//
// History:     2/21/2003 + Created -- Cary Brisebois
//
//=============================================================================

//========================================
// System Includes
//========================================
// Foundation Tech
#include <raddebug.hpp>
#include <radmath/radmath.hpp>

//========================================
// Project Includes
//========================================
#include <camera/firstpersoncam.h>
#include <camera/isupercamtarget.h>
#include <camera/supercamcontroller.h>
#include <camera/supercamconstants.h>
#include <camera/supercammanager.h>

#include <input/inputmanager.h>
#include <debug/gamelog.h>
#include <worldsim/character/charactermanager.h>
#include <worldsim/character/character.h>
#include <modloader_lua.hpp>
#include <data/config/androidconfigurationmanager.h>
#include <string.h>
#include <stdio.h>
#if defined(RAD_ANDROID)
#include <input/touch/touchcameracontroller.h>
#endif

//*****************************************************************************
//
// Global Data, Local Data, Local Classes
//
//*****************************************************************************
#define DEFAULT_MAGNITUDE 5.0f
#define DEFAULT_ROTATION rmt::PI_BY2
#define DEFAULT_ELEVATION rmt::PI_BY2

#define MAX_ROT_ANGLE rmt::DegToRadian( 80.0f )
#define MAX_ELEV_ANGLE rmt::DegToRadian( 80.0f )

#ifdef DEBUGWATCH
float FIRST_PERSON_CAM_MIN_FOV = SUPERCAM_DEFAULT_MIN_FOV;
float FIRST_PERSON_CAM_MAX_FOV = SUPERCAM_DEFAULT_MAX_FOV;
float FIRST_PERSON_CAM_LOOK_LAG = 0.05f;
#else
const float FIRST_PERSON_CAM_MIN_FOV = SUPERCAM_DEFAULT_MIN_FOV;
const float FIRST_PERSON_CAM_MAX_FOV = SUPERCAM_DEFAULT_MAX_FOV;
const float FIRST_PERSON_CAM_LOOK_LAG = SUPERCAM_DEFAULT_FOV_LAG;
#endif


// Adjust First Person View state (round 107): entered from
// Pause > Options > Settings, live preview in the game with
// character/vehicle input suppressed (ACTIVE_ANIM_CAM, which
// only the camera controller accepts), saved per vehicle.
static bool sAdjustRequested = false;
static bool sAdjusting = false;
static bool sAdjustWaitRelease = false;
static float sAdjX = 0.0f, sAdjY = 0.0f, sAdjZ = 0.0f;
static char sAdjKey[ 64 ] = "";
static bool sPrevCameraToggle = false;
static bool sPrevSelect = false;
static char sLastLoadedKey[ 64 ] = "";

void FirstPersonCam::RequestAdjustView() { sAdjustRequested = true; }
bool FirstPersonCam::IsAdjustingView() { return sAdjusting || sAdjustRequested; }

static void SaveAdjustView( const char* why )
{
    GetAndroidConfigurationManager()->SetFirstPersonViewOffset(
        sAdjKey, sAdjX, sAdjY, sAdjZ );
    GetAndroidConfigurationManager()->Save();
    GameLog_Recordf( "Camera",
        "FP adjust saved (%s) vehicle=%s offset=(%.3f,%.3f,%.3f)",
        why, sAdjKey, sAdjX, sAdjY, sAdjZ );
}

//*****************************************************************************
//
// Public Member Functions
//
//*****************************************************************************

//=============================================================================
// FirstPersonCam::FirstPersonCam
//=============================================================================
// Description: Constructor.
//
// Parameters:  None.
//
// Return:      N/A.
//
//=============================================================================
FirstPersonCam::FirstPersonCam() :
    mTarget( NULL ),
    mTargetDirty( false ),
    mRotation( DEFAULT_ROTATION ),
    mElevation( DEFAULT_ELEVATION ),
    mRotationDelta( 0.0f ),
    mElevationDelta( 0.0f ),
    mFOVDelta( 0.0f ),
    mCollisionOffset( NULL ),
    mNumCollisions( 0 ),
    mYaw( 0.0f ),
    mPitch( 0.0f ),
    mIdleSeconds( 0.0f ),
    mHidCharacter( false ),
    mLastHeadingAngle( 0.0f ),
    mHeadingTracked( false ),
    mWasInCar( false )
{
    mTargetPositionOffset.Set( 0.0f, 0.0f, 0.0f );
}

//=============================================================================
// FirstPersonCam::~FirstPersonCam
//=============================================================================
// Description: Destructor.
//
// Parameters:  None.
//
// Return:      N/A.
//
//=============================================================================
FirstPersonCam::~FirstPersonCam()
{
}

//=============================================================================
// FirstPersonCam::Init
//=============================================================================
// Description: Comment
//
// Parameters:  ()
//
// Return:      void 
//
//=============================================================================
void FirstPersonCam::OnInit()
{
    InitMyController();
    // Eye-level view: the stock 1 m near plane cuts away the ground
    // at the player's feet and the dashboard. SuperCamCentral resets
    // the near plane on every camera activation, before Init().
    SetNearPlane( 0.1f );
    mYaw = 0.0f;
    mPitch = 0.0f;
    mIdleSeconds = 0.0f;
    mHeadingTracked = false;
    mWasInCar = false;
    GameLog_Recordf( "Camera",
        "FirstPersonCam active sensitivity=%d lookDegPerSec=%.0f",
        GetAndroidConfigurationManager()->GetFirstPersonSensitivity(),
        20.0f + 10.0f * (float)GetAndroidConfigurationManager()
            ->GetFirstPersonSensitivity() );
}

//=============================================================================
// FirstPersonCam::OnShutdown
//=============================================================================
// Description: Comment
//
// Parameters:  ()
//
// Return:      void 
//
//=============================================================================
void FirstPersonCam::OnShutdown()
{
    //Reset the controller state if we're not in a new state since we went in.
    //Switching to pause when in first person will cause this to fail.
    if ( GetInputManager()->GetGameState() == Input::ACTIVE_FIRST_PERSON )
    {
        GetInputManager()->SetGameState( Input::ACTIVE_GAMEPLAY );
    }
    if ( mHidCharacter )
    {
        Character* pc = GetCharacterManager()->GetCharacter( 0 );
        if ( pc )
        {
            pc->SetFadeAlpha( 255 );
        }
        mHidCharacter = false;
    }
    if ( sAdjusting )
    {
        SaveAdjustView( "camera shutdown" );
        sAdjusting = false;
    }
    GameLog_Recordf( "Camera", "FirstPersonCam inactive" );
}

//=============================================================================
// FirstPersonCam::Update
//=============================================================================
// Description: Comment
//
// Parameters:  ( unsigned int milliseconds )
//
// Return:      void 
//
//=============================================================================
void FirstPersonCam::Update( unsigned int milliseconds )
{
    if ( mTarget == NULL )
    {
        return;
    }

    // Recompute the eye offset every frame: on foot it follows the
    // animated head joint, in a car it is the seated driver's head
    // relative to the vehicle, which rotates with the car.
    mTarget->GetFirstPersonPosition( &mTargetPositionOffset );
    mTargetDirty = false;

    if ( GetInputManager()->GetGameState() == Input::ACTIVE_GAMEPLAY || GetInputManager()->GetGameState() == Input::ACTIVE_ALL )
    {
        GetInputManager()->SetGameState( Input::ACTIVE_FIRST_PERSON );
    }

    if ( GetFlag((Flag)FIRST_TIME) || GetFlag((Flag)CUT) )
    {
        mYaw = 0.0f;
        mPitch = 0.0f;
        mIdleSeconds = 0.0f;
        mHeadingTracked = false;
        SetFlag( (Flag)FIRST_TIME, false );
        SetFlag( (Flag)CUT, false );
    }

    FirstPersonCameraConfig cfg;
    bool declared = ModLoaderLua::GetInstance().GetFirstPersonCameraConfig( cfg );
    bool inCar = mTarget->IsCar();
    float dt = milliseconds / 1000.0f;
    if ( dt > 0.1f ) dt = 0.1f;

    // Saved eye offset for this vehicle (name is stable across
    // sessions and includes mod vehicles). Vehicle interior only:
    // on foot no saved offset ever applies.
    char viewKey[ 64 ];
    if ( inCar && mTarget->GetName() != NULL && mTarget->GetName()[ 0 ] != '\0' )
    {
        snprintf( viewKey, sizeof( viewKey ), "%s", mTarget->GetName() );
    }
    else if ( inCar )
    {
        snprintf( viewKey, sizeof( viewKey ), "vehicle%u", mTarget->GetID() );
    }
    else
    {
        viewKey[ 0 ] = '\0';
    }
    float viewOffX = 0.0f, viewOffY = 0.0f, viewOffZ = 0.0f;
    bool viewLoaded = inCar && GetAndroidConfigurationManager()
        ->GetFirstPersonViewOffset( viewKey, viewOffX, viewOffY, viewOffZ );
    if ( strcmp( sLastLoadedKey, viewKey ) != 0 )
    {
        snprintf( sLastLoadedKey, sizeof( sLastLoadedKey ), "%s", viewKey );
        if ( viewLoaded )
        {
            GameLog_Recordf( "Camera",
                "FP view offset loaded vehicle=%s offset=(%.3f,%.3f,%.3f)",
                viewKey, viewOffX, viewOffY, viewOffZ );
        }
    }

    if ( sAdjustRequested && !sAdjusting && !inCar )
    {
        sAdjustRequested = false;
        GameLog_Recordf( "Camera",
            "FP adjust refused: not in a vehicle (vehicle interior only)" );
    }
    if ( sAdjustRequested && !sAdjusting )
    {
        sAdjustRequested = false;
        sAdjusting = true;
        sAdjustWaitRelease = true;
        snprintf( sAdjKey, sizeof( sAdjKey ), "%s", viewKey );
        sAdjX = viewOffX; sAdjY = viewOffY; sAdjZ = viewOffZ;
        GameLog_Recordf( "Camera",
            "FP adjust enter vehicle=%s offset=(%.3f,%.3f,%.3f) left=lateral/height right=forward/back camera=reset select=exit+save",
            sAdjKey, sAdjX, sAdjY, sAdjZ );
    }
    if ( sAdjusting )
    {
        // Freeze character/vehicle: only the camera controller
        // accepts ACTIVE_ANIM_CAM.
        GetInputManager()->SetGameState( Input::ACTIVE_ANIM_CAM );
        if ( !inCar )
        {
            // Left the vehicle while adjusting: save for that
            // vehicle and end the adjustment; there is no on-foot
            // adjustment.
            SaveAdjustView( "left vehicle" );
            sAdjusting = false;
            GetInputManager()->SetGameState( Input::DEACTIVE_ANIM_CAM );
            GameLog_Recordf( "Camera",
                "FP adjust exit vehicle=%s (left vehicle)", sAdjKey );
        }
        else if ( strcmp( sAdjKey, viewKey ) != 0 )
        {
            // Vehicle changed under us: save for the old one and
            // start from the new vehicle's saved offset.
            SaveAdjustView( "vehicle changed" );
            snprintf( sAdjKey, sizeof( sAdjKey ), "%s", viewKey );
            sAdjX = viewOffX; sAdjY = viewOffY; sAdjZ = viewOffZ;
        }
        float lx = 0.0f, ly = 0.0f, rz = 0.0f;
        bool camToggle = false, selectBtn = false;
        if ( mController )
        {
            // Left stick in general: gamepad and touch virtual
            // stick both arrive as LeftStickX/LeftStickY (up is
            // positive in this port, same as character forward).
            lx = mController->GetValue( SuperCamController::leftStickX );
            ly = mController->GetValue( SuperCamController::leftStickY );
            // Right stick / touch camera drag: forward/back.
            rz = mController->GetAxisValue( SuperCamController::stickY );
            camToggle = mController->GetValue( SuperCamController::cameraToggle ) > 0.5f;
            selectBtn = mController->GetValue( SuperCamController::A ) > 0.5f;
        }
#if defined(RAD_ANDROID)
        // Touch camera-toggle button resets while adjusting
        // (SuperCamCentral leaves the request for us here).
        if ( TouchCameraController::GetInstance().ConsumeCameraToggleRequest() )
        {
            camToggle = true;
        }
#endif
        const float ADJ_DEAD = 0.18f;
        if ( rmt::Fabs( lx ) < ADJ_DEAD ) lx = 0.0f;
        if ( rmt::Fabs( ly ) < ADJ_DEAD ) ly = 0.0f;
        if ( rmt::Fabs( rz ) < ADJ_DEAD ) rz = 0.0f;
        const float ADJ_SPEED = 0.35f; // metres per second
        sAdjX += lx * ADJ_SPEED * dt;
        sAdjY += ly * ADJ_SPEED * dt;
        sAdjZ += rz * ADJ_SPEED * dt;
        if ( sAdjX < -0.60f ) sAdjX = -0.60f;
        if ( sAdjX >  0.60f ) sAdjX =  0.60f;
        if ( sAdjY < -0.50f ) sAdjY = -0.50f;
        if ( sAdjY >  0.60f ) sAdjY =  0.60f;
        if ( sAdjZ < -0.60f ) sAdjZ = -0.60f;
        if ( sAdjZ >  0.80f ) sAdjZ =  0.80f;
        // Axis proof in the gamelog, throttled while adjusting.
        static float sAdjLogTimer = 0.0f;
        sAdjLogTimer += dt;
        if ( ( lx != 0.0f || ly != 0.0f || rz != 0.0f ) &&
             sAdjLogTimer >= 0.5f )
        {
            sAdjLogTimer = 0.0f;
            GameLog_Recordf( "Camera",
                "FP adjust axes left=(%.2f,%.2f) rightY=%.2f offset=(%.3f,%.3f,%.3f)",
                lx, ly, rz, sAdjX, sAdjY, sAdjZ );
        }
        if ( camToggle && !sPrevCameraToggle && !sAdjustWaitRelease )
        {
            sAdjX = sAdjY = sAdjZ = 0.0f;
            GameLog_Recordf( "Camera",
                "FP adjust reset vehicle=%s offset=(0,0,0)", sAdjKey );
        }
        if ( sAdjustWaitRelease && !selectBtn && !camToggle )
        {
            sAdjustWaitRelease = false;
        }
        else if ( selectBtn && !sPrevSelect && !sAdjustWaitRelease )
        {
            SaveAdjustView( "exit" );
            sAdjusting = false;
            // ANIM_CAM only exits via DEACTIVE_ANIM_CAM; setting
            // FIRST_PERSON directly was forced back to ANIM_CAM.
            GetInputManager()->SetGameState( Input::DEACTIVE_ANIM_CAM );
            GameLog_Recordf( "Camera", "FP adjust exit vehicle=%s", sAdjKey );
        }
        sPrevCameraToggle = camToggle;
        sPrevSelect = selectBtn;
        viewOffX = sAdjX; viewOffY = sAdjY; viewOffZ = sAdjZ;
    }

    // On foot, keep the view direction absolute in the world. Move
    // direction is camera-relative and the character turns toward
    // it; with yaw relative to the character heading that rotation
    // feeds back into the view and spins in place. Compensate the
    // heading change so only look input turns the view. In a car
    // the view stays relative to the vehicle, as before.
    if ( inCar != mWasInCar )
    {
        GameLog_Recordf( "Camera",
            "FP transition inCar=%d declared=%d sensitivity=%d eyeOffset=(%.2f,%.2f,%.2f) cfgEyeOffset=%.2f cfgEyeAhead=%.2f cfgFov=%.0f cfgCarFov=%.0f",
            inCar ? 1 : 0, declared ? 1 : 0,
            GetAndroidConfigurationManager()->GetFirstPersonSensitivity(),
            mTargetPositionOffset.x, mTargetPositionOffset.y,
            mTargetPositionOffset.z,
            declared ? cfg.eyeOffset : 0.0f,
            declared ? cfg.eyeAhead : 0.0f,
            declared ? cfg.fovDegrees : 0.0f,
            declared ? cfg.carFovDegrees : 0.0f );
        mWasInCar = inCar;
        mHeadingTracked = false;
        if ( inCar )
        {
            mYaw = 0.0f;
            mPitch = 0.0f;
        }
    }
    if ( !inCar )
    {
        rmt::Vector headingNow;
        mTarget->GetHeading( &headingNow );
        float headingAngle = rmt::ATan2( headingNow.x, headingNow.z );
        if ( mHeadingTracked )
        {
            float delta = headingAngle - mLastHeadingAngle;
            while ( delta > rmt::PI ) delta -= 2.0f * rmt::PI;
            while ( delta < -rmt::PI ) delta += 2.0f * rmt::PI;
            mYaw += delta;
            while ( mYaw > rmt::PI ) mYaw -= 2.0f * rmt::PI;
            while ( mYaw < -rmt::PI ) mYaw += 2.0f * rmt::PI;
        }
        mLastHeadingAngle = headingAngle;
        mHeadingTracked = true;
    }

    // Accumulated look: right stick and touch drag both arrive as
    // stickX/stickY through SuperCamController.
    float stickX = mController ? mController->GetAxisValue( SuperCamController::stickX ) : 0.0f;
    float stickY = mController ? mController->GetAxisValue( SuperCamController::stickY ) : 0.0f;
    // Deadzone with rescale, first person only: a resting or lightly
    // touched stick must not keep turning the view.
    const float DEADZONE = 0.18f;
    if ( rmt::Fabs( stickX ) < DEADZONE ) stickX = 0.0f;
    else stickX = ( stickX > 0.0f ? 1.0f : -1.0f ) *
                  ( rmt::Fabs( stickX ) - DEADZONE ) / ( 1.0f - DEADZONE );
    if ( rmt::Fabs( stickY ) < DEADZONE ) stickY = 0.0f;
    else stickY = ( stickY > 0.0f ? 1.0f : -1.0f ) *
                  ( rmt::Fabs( stickY ) - DEADZONE ) / ( 1.0f - DEADZONE );
    // Reduced look sensitivity, first person only (outside FP the
    // normal camera sensitivity is untouched). Quadratic response
    // keeps small stick movements fine.
    // Pause > Options > Settings > First Person Sensitivity (1-15,
    // default 5): 30..170 degrees/s in 10-degree steps, FP only.
    const float LOOK_SPEED = rmt::DegToRadian(
        20.0f + 10.0f * (float)GetAndroidConfigurationManager()->GetFirstPersonSensitivity() );
    const float MAX_PITCH = rmt::DegToRadian( inCar ? 45.0f : 80.0f );
    const float MAX_YAW_CAR = rmt::DegToRadian( 150.0f );

    if ( !sAdjusting && ( stickX != 0.0f || stickY != 0.0f ) )
    {
        mIdleSeconds = 0.0f;
        float curveX = stickX * rmt::Fabs( stickX );
        float curveY = stickY * rmt::Fabs( stickY );
        mYaw -= curveX * LOOK_SPEED * dt;
        float invert = GetSuperCamManager()->GetSCC( GetPlayerID() )->IsInvertedCameraEnabled() ? 1.0f : -1.0f;
        mPitch -= invert * curveY * LOOK_SPEED * dt; // matches original elevation mapping
        if ( mPitch > MAX_PITCH ) mPitch = MAX_PITCH;
        if ( mPitch < -MAX_PITCH ) mPitch = -MAX_PITCH;
        if ( inCar )
        {
            if ( mYaw > MAX_YAW_CAR ) mYaw = MAX_YAW_CAR;
            if ( mYaw < -MAX_YAW_CAR ) mYaw = -MAX_YAW_CAR;
        }
        else
        {
            while ( mYaw > rmt::PI ) mYaw -= 2.0f * rmt::PI;
            while ( mYaw < -rmt::PI ) mYaw += 2.0f * rmt::PI;
        }
    }
    else
    {
        mIdleSeconds += dt;
        // In a car the view drifts back to straight ahead, like the
        // original mod, unless the declaration disables it.
        if ( inCar && declared && cfg.carLookReturn > 0.0f && mIdleSeconds > cfg.carLookReturn )
        {
            float step = rmt::DegToRadian( 120.0f ) * dt;
            if ( mYaw > step ) mYaw -= step;
            else if ( mYaw < -step ) mYaw += step;
            else mYaw = 0.0f;
            if ( mPitch > step ) mPitch -= step;
            else if ( mPitch < -step ) mPitch += step;
            else mPitch = 0.0f;
        }
    }

    rmt::Vector position, target;
    mTarget->GetPosition( &position );
    position.Add( mTargetPositionOffset );
    if ( declared )
    {
        position.y += cfg.eyeOffset - 0.05f; // offset already includes +0.05
    }

    rmt::Vector targetHeading;
    mTarget->GetHeading( &targetHeading );
    rmt::Vector targetVUP;
    mTarget->GetVUP( &targetVUP );

    // Look direction in target space: ahead rotated by yaw/pitch.
    // SphericalToCartesian(magnitude, rotation, elevation) with the
    // original defaults (PI/2, PI/2) points ahead after FillHeading.
    rmt::SphericalToCartesian( DEFAULT_MAGNITUDE,
                               DEFAULT_ROTATION + mYaw,
                               DEFAULT_ELEVATION - mPitch,
                               &target.x, &target.z, &target.y );
    rmt::Matrix mat;
    mat.Identity();
    mat.FillHeading( targetHeading, targetVUP );
    target.Transform( mat );

    if ( declared && !inCar && cfg.eyeAhead != 0.0f )
    {
        rmt::Vector ahead = target;
        ahead.Normalize();
        ahead.Scale( cfg.eyeAhead );
        position.Add( ahead );
    }
    // Adjust First Person View offset, in target space
    // (x lateral, y height, z forward), vehicle interior only.
    if ( inCar && ( viewOffX != 0.0f || viewOffY != 0.0f || viewOffZ != 0.0f ) )
    {
        rmt::Vector localOff( viewOffX, viewOffY, viewOffZ );
        localOff.Transform( mat );
        position.Add( localOff );
    }
    target.Add( position );

    // Declared FOV (vertical degrees); 0 keeps the engine default
    // behaviour with the zoom toggle.
    float declaredFov = inCar ? ( cfg.carFovDegrees > 0.0f ? cfg.carFovDegrees : cfg.fovDegrees )
                              : cfg.fovDegrees;
    if ( declared && declaredFov > 0.0f )
    {
        SetFOV( rmt::DegToRadian( declaredFov ) );
    }
    else
    {
        // No zoom toggle in first person: the reverse button (LT/L2)
        // is also mapped to CameraZoom, and braking must not zoom
        // the view forward. Fixed default FOV.
        SetFOV( FIRST_PERSON_CAM_MAX_FOV );
    }

    // Hide the player's own body on foot so the head/shoulders do
    // not block the eye; in a car the seated body stays visible.
    bool wantHide = declared && cfg.hideCharacter && !inCar;
    if ( wantHide != mHidCharacter )
    {
        Character* pc = GetCharacterManager()->GetCharacter( 0 );
        if ( pc )
        {
            pc->SetFadeAlpha( wantHide ? 0 : 255 );
        }
        mHidCharacter = wantHide;
    }

    SetCameraValues( milliseconds, position, target );
}

//=============================================================================
// FirstPersonCam::UpdateForPhysics
//=============================================================================
// Description: Comment
//
// Parameters:  ( unsigned int milliseconds )
//
// Return:      void 
//
//=============================================================================
void FirstPersonCam::UpdateForPhysics( unsigned int milliseconds )
{
    // In a vehicle the eye is rigidly seated: the camera collision
    // sphere sits inside the vehicle's own collision volume, and
    // the fix offsets pushed the eye down through the floor in
    // large vehicles (fire truck: view under the map, inverted).
    // Like BumperCam, ignore collision offsets in a car.
    if ( mNumCollisions && mTarget && !mTarget->IsCar() )
    {
        rmt::Vector offset( 0.0f, 0.0f, 0.0f );

        unsigned int i;
        for ( i = 0; i < mNumCollisions; ++i )
        {
            offset += mCollisionOffset[ i ];
        }

        // The eye is at the head: never push it down, and never
        // farther than a head-sized correction.
        if ( offset.y < 0.0f ) offset.y = 0.0f;
        float mag = offset.Magnitude();
        if ( mag > 0.5f )
        {
            offset.Scale( 0.5f / mag );
        }

        rmt::Vector camPos;
        GetPosition( &camPos );

        rmt::Vector camTarg;
        GetTarget( &camTarg );

        camPos += offset;
        camTarg += offset;

        SetCameraValues( 0, camPos, camTarg );
    }

    // No forced exit when the target is unstable: tipping past
    // 30 degrees or going airborne (big jumps, breaking through
    // glass) used to toggle first person off mid-drive. The
    // player leaves first person with the camera button only.
}

//=============================================================================
// FirstPersonCam::SetTarget
//=============================================================================
// Description: Comment
//
// Parameters:  ( ISuperCamTarget* target )
//
// Return:      void 
//
//=============================================================================
void FirstPersonCam::SetTarget( ISuperCamTarget* target )
{
    mTarget = target;
    mTargetDirty = true;
}

//=============================================================================
// FirstPersonCam::OverrideOldState
//=============================================================================
// Description: Comment
//
// Parameters:  ( Input::ActiveState state )
//
// Return:      void 
//
//=============================================================================
void FirstPersonCam::OverrideOldState( Input::ActiveState state )
{
    mOldState = state;
}


//*****************************************************************************
//
// Protected Member Functions
//
//*****************************************************************************

//=============================================================================
// FirstPersonCam::OnRegisterDebugControls
//=============================================================================
// Description: Comment
//
// Parameters:  ()
//
// Return:      void 
//
//=============================================================================
void FirstPersonCam::OnRegisterDebugControls()
{
#ifdef DEBUGWATCH
    char nameSpace[256];
    sprintf( nameSpace, "SuperCam\\Player%d\\1st Person", GetPlayerID() );

    radDbgWatchAddFloat( &FIRST_PERSON_CAM_MIN_FOV, "Min FOV", nameSpace, NULL, NULL, 0.0f, rmt::PI );
    radDbgWatchAddFloat( &FIRST_PERSON_CAM_MAX_FOV, "Max FOV", nameSpace, NULL, NULL, 0.0f, rmt::PI );
    radDbgWatchAddFloat( &FIRST_PERSON_CAM_LOOK_LAG, "Look Lag", nameSpace, NULL, NULL, 0.0f, rmt::PI );
#endif
}

//=============================================================================
// FirstPersonCam::OnUnregisterDebugControls
//=============================================================================
// Description: Comment
//
// Parameters:  ()
//
// Return:      void 
//
//=============================================================================
void FirstPersonCam::OnUnregisterDebugControls()
{
#ifdef DEBUGWATCH
    radDbgWatchDelete( &FIRST_PERSON_CAM_MIN_FOV );
    radDbgWatchDelete( &FIRST_PERSON_CAM_MAX_FOV );
    radDbgWatchDelete( &FIRST_PERSON_CAM_LOOK_LAG );
#endif
}

//*****************************************************************************
//
// Private Member Functions
//
//*****************************************************************************
