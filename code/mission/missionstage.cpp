//=============================================================================
// Copyright (C) 2002 Radical Entertainment Ltd.  All rights reserved.
//
// File:        missionstage.cpp
//
// Description: Implement MissionStage
//
// History:     15/04/2002 + Created -- NAME
//
//=============================================================================

//========================================
// System Includes
//========================================
// Foundation Tech
#include <raddebug.hpp>

//========================================
// Project Includes
//========================================

#include <contexts/context.h>
#include <gameflow/gameflow.h>

#include <ai/state.h>
#include <ai/vehicle/chaseai.h>
#include <ai/vehicle/vehicleai.h>
#include <ai/vehicle/waypointai.h>

#include <meta/locator.h>
#include <meta/zoneeventlocator.h>
#include <meta/carstartlocator.h>

#include <debug/gamelog.h>
#include <mission/gameplaymanager.h>
#include <mission/missionmanager.h>
#include <mission/missionstage.h>
#include <mission/mission.h>
#include <mission/objectives/missionobjective.h>
#include <mission/conditions/missioncondition.h>
#include <mission/conditions/timeoutcondition.h>
#include <mission/conditions/getoutofcarcondition.h>
#include <mission/safezone/safezone.h>
#include <mission/objectives/raceobjective.h>
#include <mission/charactersheet/charactersheetmanager.h>

#include <presentation/gui/guisystem.h>
#include <presentation/gui/ingame/guimanageringame.h>
#include <presentation/gui/ingame/guiscreenhud.h>
#include <presentation/gui/ingame/guiscreenmissionload.h>
#include <presentation/gui/ingame/hudevents/hudeventhandler.h>

#include <worldsim/avatarmanager.h>
#include <worldsim/character/character.h>
#include <worldsim/character/charactermanager.h>
#include <worldsim/redbrick/vehicle.h>
#include <worldsim/vehiclecentral.h>
#include <worldsim/harass/chasemanager.h>
#include <worldsim/hitnrunmanager.h>

#include <camera/supercamcentral.h>
#include <camera/supercammanager.h>
#include <camera/animatedcam.h>

#include <memory/srrmemory.h>

#include <debug/profiler.h>

#include <worldsim/traffic/trafficmanager.h>
#include <worldsim/coins/coinmanager.h>
#include <worldsim/worldphysicsmanager.h>
#include <worldsim/ped/pedestrianmanager.h>
#include <worldsim/parkedcars/parkedcarmanager.h>
#include <worldsim/avatar.h>
#include <p3d/utility.hpp>
#include <worldsim/redbrick/vehiclecontroller/humanvehiclecontroller.h>
#include <worldsim/redbrick/vehiclecontroller/vehiclemappable.h>

#include <roads/roadmanager.h>
#include <roads/road.h>

static char s_SavedPlayerModel[ 32 ] = "";
static char s_SavedPlayerAnim[ 32 ] = "";

// The player's own car (default/other slot), as opposed to a scripted
// stage vehicle the player was temporarily put in (launcher truck,
// motorbike, ...).  ASF "current" means the player's car; when a
// stage hides the scripted vehicle and places the player in
// "current", resolving it to the hidden stage vehicle kept the
// player in the truck for the rest of the mission: the scripted
// passenger joints (warwal/warhom/warhan) do not exist on it, so
// passengers stood in the bed, Hank never appeared and the bomb
// stages ran in the wrong vehicle.
static Vehicle* PlayerSlotVehicle( Vehicle* exclude )
{
    GameplayManager* gm = GetGameplayManager();
    if ( gm == NULL )
    {
        return NULL;
    }
    Vehicle* v = gm->GetVehicleInSlot( GameplayManager::eDefaultCar );
    if ( v != NULL && v != exclude )
    {
        return v;
    }
    v = gm->GetVehicleInSlot( GameplayManager::eOtherCar );
    if ( v != NULL && v != exclude )
    {
        return v;
    }
    return NULL;
}
#include <roads/roadsegment.h>
#include <roads/intersection.h>

//******************************************************************************
//
// Global Data, Local Data, Local Classes
//
//******************************************************************************

//******************************************************************************
//
// Public Member Functions
//
//******************************************************************************

//==============================================================================
// MissionStage::MissionStage
//==============================================================================
// Description: Constructor.
//
// Parameters: None.
//
// Return:      N/A.
//
//==============================================================================
MissionStage::MissionStage() :
    mState( STAGE_IDLE ),
    mObjective( NULL ),
    mNumConditions( 0 ),
    mStageTimeType( STAGETIME_SET ),
    mStageTime( 0 ),
    mNumVehicles( 0 ),
    mNumWaypoints( 0 ),
    mNumCharacters( 0 ),
    mbFinalStage( false ),
    miNameIndex( -1 ),
    miStartMessageIndex( -1 ),
    mbShowMessage( true ),
    mMusicChange( false ),
    mKeepMusicOn( false ),
    mMusicEventKey( 0 ),
    mMusicStateKey( 0 ),
    mMusicStateEventKey( 0 ),
    mDialogEventKey( 0 ),
    mb_InsideSafeZone (false),
    mb_UseElapsedTime(false),
    mRaceEnteryFee(0),
    mbRacePaidOut( false ),
    mTrafficDensity( -1 ),
    mIsBonusObjectiveStart( false ),
    mStartBonusObjectives( false ),
    mMissionLocked( false ),
    mShowStageComplete( false ),
    mCountdownEnabled( false ),
    mIrisAtEnd( false ),
    mFadeOutAtEnd( false ),
    mIrisSpeed( 1.0f ),
    mCountdownSequenceUnits( NULL ),
    mNumCountdownSequenceUnits( 0 ),
    mCountdownDialogKey( 0 ),
    mSecondSpeakerUID( 0 ),
    mAllowMissionAbort( true ),
    mNumDisabledTriggers( 0 ),
    mNumStageVehicleChars( 0 ),
    mbIsCheckpoint( false ),
    mpCheckpointVehicleRestart( NULL ),
    mpCheckpointPlayerRestart( NULL ),
    mCheckpointPedGroup( -1 ),
    mCheckpointTrafficGroup( -1 ),
    mStageHitAndRunValue( -1 ),
    mbResetStageHitAndRun( false ),
    mbNoHitAndRunMusicForStage( false ),
    mStageHitAndRunDecay( -1.0f ),
    mStageHitAndRunDecayInterior( -1.0f ),
    mSavedHitnRunDecay( -1.0f ),
    mSavedHitnRunDecayInterior( -1.0f ),
    mStageHitAndRunFine( -1 ),
    mStagePayout( 0 ),
    mStageParkedCarsEnabled( -1 ),
    mStagePedsEnabled( -1 )
{
#ifdef RAD_DEBUG
    static int count = 0;
    m_Id = count;
    ++count;

    if( m_Id == 12 )
    {
        int i = 0;
    }
#endif
    strcpy( mHUDIconImage, "" );

    int i;
    
	//initializing the damn chasevehicle struct.
	for (i=0; i<MAX_CHASE_STRUCTS;i++)
	{
		strcpy(m_ChaseData_Array[i].vehiclename,"NULL");
		m_ChaseData_Array[i].mChaseVehicleSpawnRate = 0;
	}
	
    //intialize the safezones.
    for (i=0;i<MAX_SAFEZONES;i++)
    {
        m_SafeZone_Array[i]=NULL;
    }

    for(i=0;i<MAX_CONDITIONS;i++)
    {
        mConditions[i] = NULL;
    }

    //intialize VehicleName Arrary to null
    for(i=0;i<MAX_CHARACTERS_IN_STAGE;i++)
    {
        strcpy(mCharacters[i].VehicleName,"NULL");
    }

    mbClearTrafficForStage = false;
    mbNoTrafficForStage = false;
    mbPutPlayerInCar = false;
    mb_DisableHitAndRun = false;
    mbStayBlackForStage = false;
    mbDisablePlayerControlForCountDown = false;
     
    //
    // By default line 0 of the conversation should be a wide angle PC shot
    //
    SetCameraForDialogLine( 0, "npc_far" );
    //Chuck Setting the Forced Car Locators to "NULL"

    strcpy(mSwapDefaultCarRespawnLocatorName,"NULL");
    strcpy(mSwapForcedCarRespawnLocatorName,"NULL");
    strcpy(mSwapPlayerRespawnLocatorName,"NULL");
    strcpy(mPlayerRespawnLocatorName,"NULL");
    strcpy(mPlayerCarRespawnLocatorName,"NULL");
    strcpy(mCharacterToHide,"NULL");
    mCheckpointDynaLoadData[0] = '\0';
    mStageCharacterModel[0] = '\0';
    mStageCharacterAnim[0] = '\0';
    mStageVehicleResetName[0] = '\0';
    mbLevelOver =false;
    mbGameOver = false;
    mResetCounter = 0;

}

//==============================================================================
// MissionStage::~MissionStage
//==============================================================================
// Description: Destructor.
//
// Parameters: None.
//
// Return:      N/A.
//
//==============================================================================
MissionStage::~MissionStage()
{
    if( mCountdownSequenceUnits != NULL )
    {
        delete [] mCountdownSequenceUnits;
        mCountdownSequenceUnits = NULL;
    }

    mNumCountdownSequenceUnits = 0;

    delete mObjective;
    mObjective = NULL;

    int i;
    for( i = 0; i < mNumConditions; i++ )
    {
        delete mConditions[ i ];
        mConditions[ i ] = NULL;
    }
    mNumConditions = 0;

    for( i = 0; i < mNumVehicles; i++ )
    {
        //This will be done too many times, but should be okay...
        //GetVehicleCentral()->RemoveVehicleFromActiveList( mVehicles[ i ].vehicle );
        
        // greg
        // jan 7, 2003
        // no longer do this here!
        //
        // GameplayManger owns these cars and is the only one that will add to and remove from ActiveList

        if(mVehicles[ i ].vehicle != NULL)
        {
            mVehicles[ i ].vehicle->Release();
        }
        mVehicles[ i ].vehicle = NULL;
        mVehicles[ i ].spawn = NULL;

    
		if ( mVehicles[ i ].vehicleAINum != -1 )
        {
            GetVehicleCentral()->SetVehicleController( mVehicles[ i ].vehicleAINum, NULL );
        }               
        
		if (mVehicles[ i ].vehicleAI != NULL)
		{
			mVehicles[ i ].vehicleAI->Release();
		}
        mVehicles[ i ].vehicleAI = NULL;
    }
    mNumVehicles = 0;

    for( i = 0; i < mNumCharacters; i++ )
    {
        if ( mCharacters[ i ].character )
        {
            mCharacters[ i ].character->Release();
            mCharacters[ i ].character = NULL;
        }

        if ( mCharacters[ i ].pZoneEventLocator )
        {
            mCharacters[ i ].pZoneEventLocator->Release();
            mCharacters[ i ].pZoneEventLocator = NULL;
        }

        if ( mCharacters[ i ].locator != NULL )
        {
            mCharacters[ i ].locator->Release();
            mCharacters[ i ].locator = NULL;
        }

        if ( mCharacters[ i ].carLocator != NULL )
        {
            mCharacters[ i ].carLocator->Release();
            mCharacters[ i ].carLocator = NULL;
        }

        if( mCharacters[ i ].vehicle != NULL )
        {
            //mCharacters[ i ].vehicle->Release();
            mCharacters[ i ].vehicle = NULL;
        }
    }
    RestoreDisabledTriggers();
    if ( mpCheckpointVehicleRestart != NULL )
    {
        mpCheckpointVehicleRestart->Release();
        mpCheckpointVehicleRestart = NULL;
    }
    if ( mpCheckpointPlayerRestart != NULL )
    {
        mpCheckpointPlayerRestart->Release();
        mpCheckpointPlayerRestart = NULL;
    }
    DestroyAllSafeZones();
}

//==============================================================================
// MissionStage::DestroyStageVehicleAI
//==============================================================================
// Description: After  STAGE_COMPLETE is satified prepare to terminate all vehicle AI owned by this stage 
// with EXTREME PREJUDICE, by setting the AI into a inactive state
// Parameters: None.
//
// Return:      N/A.
//
//==============================================================================
int MissionStage::DestroyStageVehicleAI()
{

    // TODO - greg
    // jan 8, 2003
    
    // stop calling this at the end of a stage when we switch to the new
    // system of not killing and reallocating cars and ai on a mission restart.
    


    int i;
  
    for( i = 0; i < mNumVehicles; i++ )
    {
        
        
		if (mVehicles[ i ].vehicleAI != NULL)
		{
		
            if ( mVehicles[ i ].vehicleAINum != -1 )
            {
                GetVehicleCentral()->SetVehicleController( mVehicles[ i ].vehicleAINum, NULL );
            }
		
            if (mVehicles[ i ].vehicleAI != NULL)
		    {
                mVehicles[ i ].vehicleAI->SetActive(false);
			    mVehicles[ i ].vehicleAI->Release();
		    }
        
            mVehicles[ i ].vehicleAI = NULL;
           
		}
	              
    }
	return 0;
}




//=============================================================================
// MissionStage::AddVehicle
//=============================================================================
// Description: Comment
//
// Parameters:  ( Vehicle* vehicle, CarStartLocator* spawnlocator )
//
// Return:      void 
//
//=============================================================================
void MissionStage::AddVehicle(  Vehicle* vehicle, 
                                int vehicleCentralIndex,   
                                CarStartLocator* spawnlocator,
                                const char* ainame)
{
    MEMTRACK_PUSH_GROUP( "MissionStage" );
    //wrap allocates with the heap manager

    // check if we already have this vehicle in our list.
    // then, if we do, update it's ai and spawn

    rAssert( mNumVehicles < MAX_VEHICLES );        
    
    // A mod script can reference a vehicle that failed to be created
    // (unknown/custom car name, full mission vehicle slots, ...).
    // Dereferencing it below crashes the game; log and skip instead.
    if( vehicle == NULL )
    {
        GameLog_Recordf( "MissionStage",
                         "AddVehicle: NULL vehicle (ainame='%s'), stage vehicle skipped",
                         ainame != NULL ? ainame : "(null)" );
        MEMTRACK_POP_GROUP( "MissionStage" );
        return;
    }
    if( ainame == NULL )
    {
        ainame = "";
    }

    GameMemoryAllocator gma = GetGameplayManager()->GetCurrentMissionHeap();
    
    int i;
    //for(i = 0; i < mNumVehicles; i++)
    for(i = 0; i < MAX_VEHICLES; i++)
    {
        if(mVehicles[i].vehicle == vehicle)
        {
            // got this one.
            
            // why would this ever actually be the case?
            // I guess it would happen if they call
            // AddStageVehicle and then 
            // MoveStageVehicle in the same stage?
                                    
            rAssert(mVehicles[i].vehicleAINum == vehicleCentralIndex);
                                    
            mVehicles[i].spawn = spawnlocator;
            
            if(mVehicles[i].vehicleAI != NULL && ainame[0] != 0)
            {
                // we need to blow away the old ai to make room for the new
                mVehicles[i].vehicleAI->Release();
                mVehicles[i].vehicleAI = 0;                                            
            }
            
            if(ainame[0] != 0)
            {
                // a string was passed in
                    
                MEMTRACK_PUSH_GROUP( "Mission - AI " );

				//wrap allocates with the heap manager

#ifdef RAD_GAMECUBE
                HeapMgr()->PushHeap( GMA_GC_VMM );
#else
                HeapMgr()->PushHeap( GMA_LEVEL_MISSION );
#endif

                VehicleAI* pAI = NULL;
                if( strcmp( ainame, "chase") == 0 )
                {
                    pAI = new ChaseAI( vehicle );
                }
                else if( strcmp( ainame, "race" ) == 0 )
                {
                    pAI = new WaypointAI( vehicle );
                    ((WaypointAI*)pAI)->SetAIType( WaypointAI::RACE );
                }
                else if( strcmp( ainame, "evade" ) == 0 )
                {
                    pAI = new WaypointAI( vehicle );
                    ((WaypointAI*)pAI)->SetAIType( WaypointAI::EVADE );
                }
                else if( strcmp( ainame, "target" ) == 0 )
                {
                    pAI = new WaypointAI( vehicle );
                    ((WaypointAI*)pAI)->SetAIType( WaypointAI::TARGET );
                }
                else if ( strcmp( ainame, "NULL" ) == 0 )
                {
			        pAI = NULL;
		        }
		        else 
		        {	
			        char buffy[64];
                    sprintf( buffy, "Unknown AI vehicle type: %s", ainame);
                    rTuneAssertMsg( false, buffy );
                }
                MEMTRACK_POP_GROUP("Mission - AI ");          
        
#ifdef RAD_GAMECUBE
                HeapMgr()->PopHeap( GMA_GC_VMM );
#else
                HeapMgr()->PopHeap( GMA_LEVEL_MISSION );
#endif
        
                mVehicles[i].vehicleAI = pAI;
         
                if(pAI != 0)
                {
                    mVehicles[i].vehicleAI->AddRef();
                }                    
            }
            
            MEMTRACK_POP_GROUP("MissionStage");
            return;
        }        
    }


    // below is Darryl's old way of not looking through the list
    // makes me queazy
    
    // let's add this test just to be safe
    rAssert(mVehicles[mNumVehicles].vehicle == 0);


    mVehicles[ mNumVehicles ].vehicle = vehicle;
    vehicle->AddRef();
    
    mVehicles[mNumVehicles].vehicleAINum = vehicleCentralIndex;

    mVehicles[ mNumVehicles ].spawn = spawnlocator;

	//wrap allocates with the heap manager
#ifdef RAD_GAMECUBE
    HeapMgr()->PushHeap( GMA_GC_VMM );
#else
    HeapMgr()->PushHeap( GMA_LEVEL_MISSION );
#endif

    if(ainame[0] != 0)
    {
        // a string was passed in
            
        MEMTRACK_PUSH_GROUP( "Mission - AI " );
        VehicleAI* pAI = NULL;
        if( strcmp( ainame, "chase") == 0 )
        {
            pAI = new ChaseAI( vehicle );
        }
        else if( strcmp( ainame, "race" ) == 0 )
        {
            pAI = new WaypointAI( vehicle );
            ((WaypointAI*)pAI)->SetAIType( WaypointAI::RACE );
        }
        else if( strcmp( ainame, "evade" ) == 0 )
        {
            pAI = new WaypointAI( vehicle );
            ((WaypointAI*)pAI)->SetAIType( WaypointAI::EVADE );
        }
        else if( strcmp( ainame, "target" ) == 0 )
        {
            pAI = new WaypointAI( vehicle );
            ((WaypointAI*)pAI)->SetAIType( WaypointAI::TARGET );
        }
        else if ( strcmp( ainame, "NULL" ) == 0 )
        {
			pAI = NULL;
		}
		else 
		{	
			char buffy[256];
            sprintf( buffy, "Unknown AI vehicle type: %s. "
                "Need to specify race/evade/target/chase. Defaulting to \"race\".", 
                ainame);
            rTunePrintf( buffy );

            pAI = new WaypointAI( vehicle );
            ((WaypointAI*)pAI)->SetAIType( WaypointAI::RACE );
        }
        MEMTRACK_POP_GROUP("Mission - AI ");          


        mVehicles[mNumVehicles].vehicleAI = pAI;
        
        // recall, this still might be NULL
        if(pAI != 0)
        {
            mVehicles[mNumVehicles].vehicleAI->AddRef();
        }
    }
          
    mNumVehicles++;

#ifdef RAD_GAMECUBE
    HeapMgr()->PopHeap( GMA_GC_VMM );
#else
    HeapMgr()->PopHeap( GMA_LEVEL_MISSION );
#endif

    MEMTRACK_POP_GROUP( "MissionStage" );
}


void MissionStage::SetAIParams( Vehicle* vehicle, const MissionStage::AIParams & params )
{
    rAssert( vehicle );

    for( int i = 0; i < MAX_VEHICLES; i++ )
    {
        if(mVehicles[i].vehicle == vehicle)
        {
            rTuneAssertMsg( mVehicles[i].vehicleAI, 
                "The AI for this vehicle should have been initialized before "
                "trying to set AI parameters." );

            mVehicles[i].vehicleAI->SetMaxShortcutSkill( params.maxShortcutSkill );
            mVehicles[i].vehicleAI->SetMinShortcutSkill( params.minShortcutSkill );
            return;
        }
    }

    rTuneAssertMsg( false, "The vehicle specified for setting AI params does not "
        "exist in the mission stage." );
}

void MissionStage::SetAIRaceCatchupParams( Vehicle* vehicle, const VehicleAI::RaceCatchupParams& params )
{
    rAssert( vehicle );

    for( int i = 0; i < MAX_VEHICLES; i++ )
    {
        if(mVehicles[i].vehicle == vehicle)
        {
            rTuneAssertMsg( mVehicles[i].vehicleAI, 
                "The AI for this vehicle should have been initialized before "
                "trying to set AI parameters." );

            mVehicles[i].vehicleAI->SetRaceCatchupParams( params );
            return;
        }
    }

    rTuneAssertMsg( false, "The vehicle specified for setting AI params does not "
        "exist in the mission stage." );

}

void MissionStage::SetAIEvadeCatchupParams( Vehicle* vehicle, const VehicleAI::EvadeCatchupParams& params )
{
    rAssert( vehicle );

    for( int i = 0; i < MAX_VEHICLES; i++ )
    {
        if(mVehicles[i].vehicle == vehicle)
        {
            rTuneAssertMsg( mVehicles[i].vehicleAI, 
                "The AI for this vehicle should have been initialized before "
                "trying to set AI parameters." );

            mVehicles[i].vehicleAI->SetEvadeCatchupParams( params );
            return;
        }
    }

    rTuneAssertMsg( false, "The vehicle specified for setting AI params does not "
        "exist in the mission stage." );

}

void MissionStage::SetAITargetCatchupParams( Vehicle* vehicle, const VehicleAI::TargetCatchupParams& params )
{
    rAssert( vehicle );

    for( int i = 0; i < MAX_VEHICLES; i++ )
    {
        if(mVehicles[i].vehicle == vehicle)
        {
            rTuneAssertMsg( mVehicles[i].vehicleAI, 
                "The AI for this vehicle should have been initialized before "
                "trying to set AI parameters." );

            mVehicles[i].vehicleAI->SetTargetCatchupParams( params );
            return;
        }
    }

    rTuneAssertMsg( false, "The vehicle specified for setting AI params does not "
        "exist in the mission stage." );

}



//=============================================================================
// MissionStage::AddWaypoint
//=============================================================================
// Description: Comment
//
// Parameters:  ( Locator* locator )
//
// Return:      void 
//
//=============================================================================
void MissionStage::AddWaypoint( Locator* locator )
{
    rAssert( 0 <= mNumWaypoints && mNumWaypoints < WaypointAI::MAX_WAYPOINTS );

    mWaypoints[ mNumWaypoints ] = locator;

    mNumWaypoints++;
}

//=============================================================================
// MissionStage::AddCharacter
//=============================================================================
// Description: Comment
//
// Parameters:  ( Character* character, CarStartLocator* spawnlocator, CarStartLocator* carlocator, Vehicle* vehicle )
//
// Return:      void 
//
//=============================================================================
void MissionStage::AddCharacter( const char* name, 
                                 CarStartLocator* spawnlocator, 
                                 CarStartLocator* carlocator, 
                                 const char* dynaloadString,
                                 Vehicle* vehicle,
                                 const char* locatorName,
                                 const char* carLocatorName )
{
MEMTRACK_PUSH_GROUP( "Mission - Characters" );
    rAssert( mNumCharacters < MAX_CHARACTERS_IN_STAGE );

    strcpy( mCharacters[ mNumCharacters ].name, name );
    if( locatorName != NULL )
    {
        strncpy( mCharacters[ mNumCharacters ].locatorName, locatorName,
                 sizeof( mCharacters[ mNumCharacters ].locatorName ) - 1 );
    }
    if( carLocatorName != NULL )
    {
        strncpy( mCharacters[ mNumCharacters ].carLocatorName, carLocatorName,
                 sizeof( mCharacters[ mNumCharacters ].carLocatorName ) - 1 );
    }
    mCharacters[ mNumCharacters ].character = NULL;
    if( strcmp( dynaloadString, "" ) != 0 )
    {
        mCharacters[ mNumCharacters ].pZoneEventLocator = new(GetGameplayManager()->GetCurrentMissionHeap()) ZoneEventLocator;
        mCharacters[ mNumCharacters ].pZoneEventLocator->AddRef();
        mCharacters[ mNumCharacters ].pZoneEventLocator->SetZoneSize( strlen(dynaloadString) + 1 );
        mCharacters[ mNumCharacters ].pZoneEventLocator->SetZone( dynaloadString );
        mCharacters[ mNumCharacters ].pZoneEventLocator->SetPlayerEntered();
    }
    else
    {
        mCharacters[ mNumCharacters ].pZoneEventLocator = NULL;
    }

    rAssert( mCharacters[ mNumCharacters ].locator == NULL );

    if ( spawnlocator )
    {
        mCharacters[ mNumCharacters ].locator = spawnlocator;
        mCharacters[ mNumCharacters ].locator->AddRef();
    }

    rAssert( mCharacters[ mNumCharacters ].carLocator == NULL );
    if ( carlocator )
    {
        mCharacters[ mNumCharacters ].carLocator = carlocator;
        mCharacters[ mNumCharacters ].carLocator->AddRef();
    }

    mCharacters[ mNumCharacters ].vehicle = vehicle;
    if( vehicle != NULL )
    {
        //vehicle->AddRef();
    }

    mNumCharacters++;
MEMTRACK_POP_GROUP( "Mission - Characters" );
}


//=============================================================================
// MissionStage::AddCharacter
//=============================================================================
// Description: Overloaded Function Take in a char point for car name use only if the missionscript calls for the "current" car
//
// Parameters:  ( Character* character, CarStartLocator* spawnlocator, CarStartLocator* carlocator, char* VehicleName )
//
// Return:      void 
//
//=============================================================================
void MissionStage::AddCharacter( const char* name, 
                                 CarStartLocator* spawnlocator, 
                                 CarStartLocator* carlocator, 
                                 const char* dynaloadString,
                                 const char* VehicleName,
                                 const char* locatorName,
                                 const char* carLocatorName )
{
MEMTRACK_PUSH_GROUP( "Mission - Characters" );
    rAssert( mNumCharacters < MAX_CHARACTERS_IN_STAGE );

    strcpy( mCharacters[ mNumCharacters ].name, name );
    if( locatorName != NULL )
    {
        strncpy( mCharacters[ mNumCharacters ].locatorName, locatorName,
                 sizeof( mCharacters[ mNumCharacters ].locatorName ) - 1 );
    }
    if( carLocatorName != NULL )
    {
        strncpy( mCharacters[ mNumCharacters ].carLocatorName, carLocatorName,
                 sizeof( mCharacters[ mNumCharacters ].carLocatorName ) - 1 );
    }
    mCharacters[ mNumCharacters ].character = NULL;
    if( strcmp( dynaloadString, "" ) != 0 )
    {
        mCharacters[ mNumCharacters ].pZoneEventLocator = new(GetGameplayManager()->GetCurrentMissionHeap()) ZoneEventLocator;
        mCharacters[ mNumCharacters ].pZoneEventLocator->AddRef();
        mCharacters[ mNumCharacters ].pZoneEventLocator->SetZoneSize( strlen(dynaloadString) + 1 );
        mCharacters[ mNumCharacters ].pZoneEventLocator->SetZone( dynaloadString );
        mCharacters[ mNumCharacters ].pZoneEventLocator->SetPlayerEntered();
    }
    else
    {
        mCharacters[ mNumCharacters ].pZoneEventLocator = NULL;
    }

    rAssert( mCharacters[ mNumCharacters ].locator == NULL );

    if ( spawnlocator )
    {
        mCharacters[ mNumCharacters ].locator = spawnlocator;
        mCharacters[ mNumCharacters ].locator->AddRef();
    }

    rAssert( mCharacters[ mNumCharacters ].carLocator == NULL );
    if ( carlocator )
    {
        mCharacters[ mNumCharacters ].carLocator = carlocator;
        mCharacters[ mNumCharacters ].carLocator->AddRef();
    }

    mCharacters[ mNumCharacters ].vehicle = NULL;
    strcpy(mCharacters[ mNumCharacters ].VehicleName,VehicleName);

    mNumCharacters++;
MEMTRACK_POP_GROUP( "Mission - Characters" );
}

//=============================================================================
// MissionStage::GetFailureCondition
//=============================================================================
// Description: Returns the first failure condition that is found.
//
// Parameters:  ()
//
// Return:      reference to a mission condition
//
//=============================================================================
MissionCondition*
MissionStage::GetFailureCondition() const
{
    MissionCondition* failureCondition = NULL;

    // search for first failure condition
    //
    for( int i = 0; i < mNumConditions; i++ )
    {
        if( mConditions[ i ] != NULL && mConditions[ i ]->IsViolated() )
        {
            // ok, found it!
            //
            failureCondition = mConditions[ i ];

            break;
        }
    }

    return failureCondition;
}

//=============================================================================
// MissionStage::Initialize
//=============================================================================
// Description: BEEEFCAAAKE!  BEEEEEFCAAAAKE!
//
// Parameters:  ()
//
// Return:      void 
//
//=============================================================================
void MissionStage::Initialize()
{
    Reset();
    GetEventManager()->AddListener(this,EVENT_GUI_MISSION_START);
}

//=============================================================================
// MissionStage::Finalize
//=============================================================================
// Description: 
//
// Parameters:  ()
//
// Return:      void 
//
//=============================================================================
void MissionStage::Finalize()
{
    GetEventManager()->RemoveAll(this);
    VehicleFinalize();
 
    mObjective->Finalize();

    if( mCountdownEnabled )
    {
        CGuiScreenHud* currentHud = GetCurrentHud();
        if( currentHud != NULL )
        {
            HudEventHandler* hudEventHandler = currentHud->GetEventHandler( CGuiScreenHud::HUD_EVENT_HANDLER_COUNTDOWN );
            if( hudEventHandler != NULL )
            {
                hudEventHandler->Stop();
            }
        }
//        GetGuiSystem()->HandleMessage( GUI_MSG_HIDE_HUD_OVERLAY, HUD_COUNT_DOWN );
    }

    for( int j = 0; j < mNumConditions; j++ )
    {
        if( mConditions[ j ] == NULL )
        {
            continue;
        }

        if( mConditions[ j ] ->GetType()  == MissionCondition::COND_PLAYER_OUT_OF_VEHICLE)
        {
            GetOutOfCarCondition* pOutOfCarCondition = NULL;

            pOutOfCarCondition = dynamic_cast < GetOutOfCarCondition*> (mConditions[ j ]);
                
            if (pOutOfCarCondition->IsConditionActive() == true)
            {
                Mission* currMission = GetGameplayManager()->GetCurrentMission();
                if ( currMission )
                {
                    currMission->SetCarryOverOutOfCarCondition(true);
                }
            }
        }
        mConditions[ j ]->Finalize();

        if( mConditions[ j ]->GetType() == MissionCondition::COND_TIME_OUT )
        {
            GetGuiSystem()->HandleMessage( GUI_MSG_HIDE_HUD_OVERLAY, HUD_TIMER );
        }

        if( mConditions[ j ]->GetType() == MissionCondition::COND_FOLLOW_DISTANCE )
        {
            GetGuiSystem()->HandleMessage( GUI_MSG_HIDE_HUD_OVERLAY, HUD_PROXIMITY_METER );
        }
    }

    //Reset the showmessage to true
    mbShowMessage = true;
    if (mb_DisableHitAndRun == true)
    {
        GetHitnRunManager()->EnableHitnRun();
    }
    if ( mSavedHitnRunDecay >= 0.0f )
    {
        GetHitnRunManager()->SetDecayRate( mSavedHitnRunDecay );
        mSavedHitnRunDecay = -1.0f;
    }
    if ( mSavedHitnRunDecayInterior >= 0.0f )
    {
        GetHitnRunManager()->SetDecayRateInside( mSavedHitnRunDecayInterior );
        mSavedHitnRunDecayInterior = -1.0f;
    }
    RestoreDisabledTriggers();

    //hide character.
     if(strcmp(mCharacterToHide,"NULL") != 0)
    {
        Character* pCharacter =NULL;        
        pCharacter= GetCharacterManager()->GetCharacterByName(mCharacterToHide);
        rTuneAssert(pCharacter !=NULL);
        pCharacter->RemoveFromWorldScene();
    }

    if(mbStayBlackForStage == true)
    {
        GetGameplayManager()->ManualControlFade(false);
        GetGameplayManager()->PauseForFadeFromBlack(1.0);
    }

    if ( mbDisablePlayerControlForCountDown )
    {
        mbDisablePlayerControlForCountDown = false;

        if ( GetGameplayManager()->GetCurrentVehicle() )
        {
            VehicleController* controller = GetVehicleCentral()->GetVehicleController(
                GetVehicleCentral()->GetVehicleId(GetGameplayManager()->GetCurrentVehicle()));
            if( controller )
            {
                rAssert(dynamic_cast<HumanVehicleController*>(controller));
                static_cast<HumanVehicleController*>(controller)->SetDisableReset(false);
            }
        }
    }  
}


//=============================================================================
// MissionStage::VehicleFinalize
//=============================================================================
// Description: Comment
//
// Parameters:  ()
//
// Return:      void 
//
//=============================================================================
void MissionStage::VehicleFinalize()
{
   for( int i = 0; i < mNumVehicles; i++ )
    {
        // GetVehicleCentral()->RemoveVehicleFromActiveList( mVehicles[ i ].vehicle );
        // only GameplayManager will do this now.
        
        // TODOGREG:
        //
        // for now, added code to RemoveVehicleFromActiveList to set the vehiclecontroller to 0 if the slot had something.
        // not sure that's really the palce for it?

        VehicleAI* ai = mVehicles[ i ].vehicleAI;
        if( ai != NULL )
        {
            ai->SetActive( false );           

            //if the car is not being used in the proceeding stages remove if the mission vehicles, and it will get autoplaced in 
            //Gameplayamanger's VDU only if stage is complete and it did not have a AI for this stage.
            Mission* currentMission = GetGameplayManager()->GetCurrentMission();
            if(         currentMission != NULL                 
                &&
                        currentMission->CanMDKCar( mVehicles[i].vehicle, this ) 
                &&
                        mState == STAGE_COMPLETE )
            {
                GetGameplayManager()->RemoveVehicleFromMissionVehicleSlots(mVehicles[i].vehicle);
                mVehicles[i].vehicle->Release();
                mVehicles[i].vehicle = NULL;                     
            }
            else
            {
                //add to to be removed from the world.
                if (mState != STAGE_IDLE)
                {
                    GetGameplayManager()->AddToVDU(mVehicles[i].vehicle);
                }
            }

        } //end if null AI check

            
    }//end for loop
    if( mObjective->IsFinished() )
    {
        DestroyStageVehicleAI();
    }

}


//=============================================================================
// MissionStage::Reset
//=============================================================================
// Description: Comment
//
// Parameters:  ()
//
// Return:      void 
//
//=============================================================================
void MissionStage::Reset()
{
    int i;

    mResetCounter++;

    //
    // call up the parent class
    HasPresentationInfo::Reset();

    //get a traffic ptr
    ITrafficSpawnController* pTraffic = TrafficManager::GetSpawnController();  


    //Chuck:clear traffic only if this stage is a race
    //if ( this->GetObjective()->GetObjectiveType() ==  MissionObjective::OBJ_RACE )
    if (mbClearTrafficForStage == true)
    {
           
        pTraffic->DisableTraffic();
        rmt::Vector vector;
        GetCharacterManager()->GetCharacter(0)->GetPosition(&vector);    
        rmt::Sphere sphere (vector, 200.0f);
        pTraffic->ClearTrafficInSphere( sphere);
    }

    if (mbNoTrafficForStage == true)
    {
        pTraffic->DisableTraffic();
        rmt::Vector vector;
        GetCharacterManager()->GetCharacter(0)->GetPosition(&vector);    
        rmt::Sphere sphere (vector, 200.0f);
        pTraffic->ClearTrafficInSphere( sphere);
        pTraffic->SetMaxTraffic(0);
    }
    else
    {
        pTraffic->EnableTraffic();
    }



    //Chuck we need to  revert any vehicle that are presently husks to normal if we are going to use them
    //for this stage since there will only be one instance of any vehicle in the world and we like to recycle
    //vehicles
    GameplayManager* gameplayManager = GetGameplayManager();
    if ( gameplayManager != NULL )
    {
        for(int j = 0;j<MAX_VEHICLES;j++)
        {
            if(mVehicles[j].vehicle != NULL)
            {
                gameplayManager->MakeSureHusksAreReverted(mVehicles[j].vehicle);  // make sure the same car (eg. CellA) used in multiple stages isn't left as a husk...
            }
        }
    }

    //
    // Place the vehicles at their spawn positions
    //
    

    VehicleInfoInitialize();

    mbRacePaidOut = false;

    if(mbPutPlayerInCar)
    {
#ifndef RAD_RELEASE

        if ( GetGameplayManager()->GetCurrentMission()->IsWagerMission() || GetGameplayManager()->GetCurrentMission()->IsRaceMission())
        {
        }
        else
        {   //if you assert here, tell chuck.
            //rTuneAssertMsg(0,"If you assert here tell Chuck, Tree of Woe \n");
        }

#endif
        Character* pCharacter= GetAvatarManager()->GetAvatarForPlayer(0)->GetCharacter();
        rTuneAssert(pCharacter != NULL);

        Vehicle* v = GetGameplayManager()->GetCurrentVehicle();

        // 
        // If vehicle is gone and there's husk for it, just put the character down with no car
        // to his name.
        // repair the user's vehicle
        bool destroyed = v->IsVehicleDestroyed();
        if( destroyed )
        {
            GetEventManager()->TriggerEvent( EVENT_REPAIR_CAR );
        }
        GetAvatarManager()->PutCharacterInCar(pCharacter,v);
    }

    if(mb_DisableHitAndRun == true)
    {
        GetHitnRunManager()->DisableHitnRun();
    }
    else
    {
        if ( mbResetStageHitAndRun )
        {
            GetHitnRunManager()->ResetState();
        }
        if ( mStageHitAndRunValue >= 0 )
        {
            GetHitnRunManager()->SetHitnRunValue( static_cast<float>( mStageHitAndRunValue ) );
        }
    }
    if ( mStageHitAndRunDecay >= 0.0f )
    {
        if ( mSavedHitnRunDecay < 0.0f )
        {
            mSavedHitnRunDecay = GetHitnRunManager()->GetDecayRate();
        }
        GetHitnRunManager()->SetDecayRate( mStageHitAndRunDecay );
    }
    if ( mStageHitAndRunDecayInterior >= 0.0f )
    {
        if ( mSavedHitnRunDecayInterior < 0.0f )
        {
            mSavedHitnRunDecayInterior = GetHitnRunManager()->GetDecayRateInside();
        }
        GetHitnRunManager()->SetDecayRateInside( mStageHitAndRunDecayInterior );
    }

    ApplyDisabledTriggers();

    if ( mStageParkedCarsEnabled == 0 )
    {
        GetPCM().DisableParkedCars();
    }
    else if ( mStageParkedCarsEnabled == 1 )
    {
        GetPCM().EnableParkedCars();
    }

    if ( mStagePedsEnabled == 0 )
    {
        PedestrianManager::GetInstance()->AllowAddingPeds( false );
    }
    else if ( mStagePedsEnabled == 1 )
    {
        PedestrianManager::GetInstance()->AllowAddingPeds( true );
    }
    
	for ( i=0;i<MAX_CHASE_STRUCTS;i++)
	{
		//Reset the Chase Vehicle Rates for this stage
		if (strcmp(m_ChaseData_Array[i].vehiclename,"NULL") !=0)
		{
			ChaseManager* p_chasemanager = NULL;
			p_chasemanager=GetGameplayManager()->GetChaseManager ( m_ChaseData_Array[i].vehiclename);
			rAssert(p_chasemanager);
			p_chasemanager->SetMaxObjects(m_ChaseData_Array[i].mChaseVehicleSpawnRate);
            if (m_ChaseData_Array[i].mChaseVehicleSpawnRate > 0)
            {
                p_chasemanager->SetActive(true);
            }
            else
            {
                p_chasemanager->SetActive(false);
            }


		}
	}

    // Place the characters and vehicles in their spawn positions
    //
    for( i = 0; i < mNumCharacters; i++ )
    {
        // Round 74: a stage character locator may live in a dynaload
        // zone the mission itself loads (e.g. a mod fortress zone),
        // which does not exist yet when the mission script is parsed.
        // Collectibles already store locator names and resolve late;
        // do the same here, now that dynaload has run, instead of
        // placing the player at the level carstart fallback.
        if( mCharacters[ i ].locatorName[0] != '\0' )
        {
            // Round 75: re-resolve by name at every stage init, not
            // only when NULL.  A pointer captured at script parse
            // time can belong to a zone that was dumped/reloaded
            // since, or to a same-named locator in another zone;
            // the name is the authority, as with collectibles.
            CarStartLocator* found =
                p3d::find<CarStartLocator>( mCharacters[ i ].locatorName );
            if( found != NULL && found != mCharacters[ i ].locator )
            {
                if( mCharacters[ i ].locator != NULL )
                {
                    mCharacters[ i ].locator->Release();
                }
                mCharacters[ i ].locator = found;
                mCharacters[ i ].locator->AddRef();
                rmt::Vector loc;
                mCharacters[ i ].locator->GetLocation( &loc );
                GameLog_Recordf( "MissionStage",
                    "Stage character '%s' locator '%s' resolved at stage init (%.1f,%.1f,%.1f)",
                    mCharacters[ i ].name, mCharacters[ i ].locatorName,
                    loc.x, loc.y, loc.z );
            }
            else if( found != NULL )
            {
                rmt::Vector loc;
                found->GetLocation( &loc );
                GameLog_Recordf( "MissionStage",
                    "Stage character '%s' locator '%s' at (%.1f,%.1f,%.1f)",
                    mCharacters[ i ].name, mCharacters[ i ].locatorName,
                    loc.x, loc.y, loc.z );
            }
            else if( mCharacters[ i ].locator == NULL )
            {
                GameLog_Recordf( "MissionStage",
                    "Stage character '%s' locator '%s' NOT FOUND at stage init",
                    mCharacters[ i ].name, mCharacters[ i ].locatorName );
            }
        }
        if( mCharacters[ i ].carLocatorName[0] != '\0' )
        {
            CarStartLocator* foundCar =
                p3d::find<CarStartLocator>( mCharacters[ i ].carLocatorName );
            if( foundCar != NULL && foundCar != mCharacters[ i ].carLocator )
            {
                if( mCharacters[ i ].carLocator != NULL )
                {
                    mCharacters[ i ].carLocator->Release();
                }
                mCharacters[ i ].carLocator = foundCar;
                mCharacters[ i ].carLocator->AddRef();
            }
        }

        if( mCharacters[ i ].character == NULL )
        {
            mCharacters[ i ].character = GetCharacterManager()->
                GetCharacterByName( mCharacters[ i ].name );
            if ( mCharacters[ i ].character == NULL )
            {
                // Never dereference a missing stage character: on a
                // retry after failing deep in a model-swap mission
                // the lookup returned NULL and AddRef crashed the
                // game (build 193).  A "current"-vehicle stage
                // character is the player; anything else is logged
                // and skipped instead of closing the game.
                GameLog_Recordf( "MissionStage",
                    "Stage character '%s' NOT FOUND at stage init (vehicle '%s')",
                    mCharacters[ i ].name, mCharacters[ i ].VehicleName );
                if ( strcmp( mCharacters[ i ].VehicleName, "current" ) == 0 )
                {
                    mCharacters[ i ].character =
                        GetCharacterManager()->GetCharacter( 0 );
                }
                if ( mCharacters[ i ].character == NULL )
                {
                    continue;
                }
            }
            mCharacters[ i ].character->AddRef();
        }

        //chuck: adding support for current vehicles should the user switch current cars during a stage.
        if (strcmp(mCharacters[ i ].VehicleName,"current") ==0)
        {
            mCharacters[ i ].vehicle= GetGameplayManager()->GetCurrentVehicle();
            // If this stage moves/hides the vehicle the player is
            // currently in (ActivateVehicle to a hide locator) and
            // places the player in "current", "current" is the
            // player's own car again, not the hidden stage vehicle.
            // VehicleInfoInitialize already moved the stage vehicle
            // away; resolving "current" to it teleported it back
            // and poisoned every later "current" in the mission.
            if ( mCharacters[ i ].vehicle != NULL )
            {
                for ( int v = 0; v < mNumVehicles; ++v )
                {
                    if ( mVehicles[ v ].vehicle == mCharacters[ i ].vehicle &&
                         mVehicles[ v ].spawn != NULL )
                    {
                        Vehicle* own = PlayerSlotVehicle( mCharacters[ i ].vehicle );
                        if ( own != NULL )
                        {
                            GameLog_Recordf( "MissionStage",
                                "Stage character '%s' vehicle 'current' restored to player car '%s' (stage vehicle '%s' moved by this stage)",
                                mCharacters[ i ].name,
                                own->mName,
                                mCharacters[ i ].vehicle->mName );
                            mCharacters[ i ].vehicle = own;
                            GetGameplayManager()->SetCurrentVehicle( own );
                        }
                        break;
                    }
                }
            }
        }


        if( mCharacters[ i ].vehicle != NULL )
        {
            ITrafficSpawnController* tsc = TrafficManager::GetSpawnController();
            rmt::Vector spawnLoc;

            if ( mCharacters[ i ].carLocator )
            {
                mCharacters[ i ].carLocator->GetLocation( &spawnLoc );
                GetGameplayManager()->PlaceVehicleAtLocator( 
                    mCharacters[ i ].vehicle, 
                    mCharacters[ i ].carLocator );
            }
            else
            {
                rAssert( mCharacters[ i ].locator != NULL );
                mCharacters[ i ].locator->GetLocation( &spawnLoc );
                GetGameplayManager()->PlaceVehicleAtLocator( 
                    mCharacters[ i ].vehicle, 
                    mCharacters[ i ].locator );
            }

            rmt::Sphere spawnSphere( spawnLoc, 5.0f );
            tsc->ClearTrafficInSphere( spawnSphere );

            if ( mCharacters[ i ].locator == NULL )
            {
                GameLog_Recordf( "MissionStage",
                    "Stage character '%s' put in vehicle '%s' at (%.1f,%.1f,%.1f)",
                    mCharacters[ i ].name, mCharacters[ i ].vehicle->mName,
                    spawnLoc.x, spawnLoc.y, spawnLoc.z );
                GetAvatarManager()->PutCharacterInCar(
                    mCharacters[ i ].character,
                    mCharacters[ i ].vehicle );
                if ( mCharacters[ i ].character ==
                         GetCharacterManager()->GetCharacter( 0 ) &&
                     mCharacters[ i ].vehicle !=
                         GetGameplayManager()->GetCurrentVehicle() )
                {
                    // Scripted player vehicle for this stage (e.g. the
                    // motorbike): it must become the current vehicle,
                    // or later driver reseats/HUD/control keep using
                    // the previous stage's car.
                    GetGameplayManager()->SetCurrentVehicle(
                        mCharacters[ i ].vehicle );
                }
            }
            else
            {
                if ( mCharacters[ i ].character->IsInCarOrGettingInOut())
                {
                    GetAvatarManager()->PutCharacterOnGround( mCharacters[ i ].character, GetGameplayManager()->GetCurrentVehicle() );
                }

                GetGameplayManager()->PlaceCharacterAtLocator( 
                    mCharacters[ i ].character, 
                    mCharacters[ i ].locator );
            }
        }
        else
        {
            GetGameplayManager()->PlaceCharacterAtLocator( 
                mCharacters[ i ].character, 
                mCharacters[ i ].locator );

            if ( mCharacters[ i ].character->IsInCarOrGettingInOut() )
            {
                GetAvatarManager()->PutCharacterOnGround( mCharacters[ i ].character, GetGameplayManager()->GetCurrentVehicle() );
            }
        }
    }

    if ( mNumCharacters == 0 && GetGameplayManager()->ShouldPutPlayerInCar() )
    {
        Character* player = GetAvatarManager()->GetAvatarForPlayer( 0 )->GetCharacter();
        float rotation = player->GetFacingDir();
        rmt::Vector pos;
        player->GetPosition( &pos );

        //We need to put the character in the default car anyway.
        Vehicle* veh = GetGameplayManager()->GetVehicleInSlot( GameplayManager::eDefaultCar );
        rAssert( veh );

        GetGameplayManager()->PlaceVehicleAtLocation( veh, pos, -rotation );  //The car and characters are reversed.
        GetAvatarManager()->PutCharacterInCar( player, veh );      
        GetGameplayManager()->PutPlayerInCar( false );

        //chuck: presentation stuff since we faded to black at the end of the forced car mission and set
        //fader to manual 
        GetGameplayManager()->ManualControlFade(false);
        GetGameplayManager()->PauseForFadeFromBlack();
      
        GetGameplayManager()->GetCurrentVehicle()->ResetOnSpot(false);
        
        //clear traffic
         rmt::Vector vector;
        GetCharacterManager()->GetCharacter(0)->GetPosition(&vector);    
        rmt::Sphere sphere (vector, 10.0f);
        pTraffic->ClearTrafficInSphere( sphere);
        
    }

    // A stage that places the player (e.g. inside an interior) must
    // hand control back even if the interior entry transition that
    // disabled the controller was interrupted by the mission load
    // and its iris-wipe-open re-enable never fired.
    {
        Character* player = GetCharacterManager()->GetCharacter( 0 );
        if( player != NULL && player->GetController() != NULL &&
            !player->GetController()->IsActive() )
        {
            GameLog_Recordf( "Control",
                "Player controller inactive at stage init, re-enabling (inCar=%d)",
                player->IsInCar() ? 1 : 0 );
            player->GetController()->SetActive( true );
        }
    }

    //The Character is likely moved from into to out of car or vice versa.
    GetEventManager()->TriggerEvent( EVENT_CHARACTER_POS_RESET );

    if ( mStageCharacterModel[0] != '\0' )
    {
        Character* player = GetCharacterManager()->GetCharacter( 0 );
        if ( player != NULL )
        {
            // Do not gate on IsModelLoaded: SwapData loads async and
            // the completion callback installs the real puppet, while
            // gating silently kept the old driver model whenever the
            // stage model was not resident yet.
            GameLog_Recordf( "MissionStage",
                "Stage character model '%s' anim '%s' loaded=%d inCar=%d",
                mStageCharacterModel,
                mStageCharacterAnim[0] != '\0' ? mStageCharacterAnim : "(current)",
                GetCharacterManager()->IsModelLoaded( mStageCharacterModel ) ? 1 : 0,
                player->IsInCar() ? 1 : 0 );
            if ( s_SavedPlayerModel[0] == '\0' )
            {
                const char* curModel = GetCharacterManager()->GetModelName( player );
                const char* curAnim = GetCharacterManager()->GetAnimName( player );
                if ( curModel != NULL && strcmp( curModel, mStageCharacterModel ) != 0 )
                {
                    strncpy( s_SavedPlayerModel, curModel, sizeof( s_SavedPlayerModel ) - 1 );
                    s_SavedPlayerModel[ sizeof( s_SavedPlayerModel ) - 1 ] = '\0';
                    if ( curAnim != NULL )
                    {
                        strncpy( s_SavedPlayerAnim, curAnim, sizeof( s_SavedPlayerAnim ) - 1 );
                        s_SavedPlayerAnim[ sizeof( s_SavedPlayerAnim ) - 1 ] = '\0';
                    }
                }
            }
            const char* anim = mStageCharacterAnim[0] != '\0' ? mStageCharacterAnim
                : GetCharacterManager()->GetAnimName( player );
            // The swapped player is the driver for this stage.  Clear
            // any scripted passenger-seat override left on the player
            // entity (including from a previous attempt) so the
            // preserved in-car reseat uses the driver location.
            player->ClearVehicleSeat();
            GetCharacterManager()->SwapData( player, mStageCharacterModel, anim );
        }
    }
    else
    {
        RestoreStageCharacterModel();
    }

    if ( mStageVehicleResetName[0] != '\0' )
    {
        Vehicle* v = (strcmp( mStageVehicleResetName, "current" ) == 0) ?
            GetGameplayManager()->GetCurrentVehicle() :
            GetGameplayManager()->GetMissionVehicleByName( mStageVehicleResetName );
        if ( v != NULL )
        {
            v->Reset( false );
        }
    }

    mObjective->Initialize();

    // ASF vehicle characters must be seated after the objective
    // initializes: objective NPC setup relocates its NPCs to their
    // scripted locators, which used to undo the seating done before
    // it and leave passengers standing at their locator instead of
    // riding in the car (Hank/Wallace in The Homicidal Beaniac).
    ApplyStageVehicleCharacters();

    int j;
    for( j = 0; j < mNumConditions; j++ )
    {
        if( mConditions[ j ] == NULL )
        {
            // AddCondition no longer stores NULL, but never crash here
            // if a script produced an unknown condition type.
            GameLog_Recordf( "MissionStage",
                             "Reset: condition %d is NULL, skipped", j );
            continue;
        }
        mConditions[ j ]->Initialize();

        if ( mConditions[ j ]->GetType() == MissionCondition::COND_PLAYER_OUT_OF_VEHICLE)
        {
            if (GetGameplayManager()->GetCurrentMission()->GetCarryOverOutOfCarCondition() == true)
            {
                GetOutOfCarCondition* pCarCondition = dynamic_cast < GetOutOfCarCondition*> (mConditions[ j ]);
                rAssert(pCarCondition != NULL);
                pCarCondition->SetConditionActive();
                GetGameplayManager()->GetCurrentMission()->SetCarryOverOutOfCarCondition(false);
            }
        }


        if( mConditions[ j ]->GetType() == MissionCondition::COND_TIME_OUT )
        {
            GetGuiSystem()->HandleMessage( GUI_MSG_SHOW_HUD_OVERLAY, HUD_TIMER );
        }

        if( mConditions[ j ]->GetType() == MissionCondition::COND_FOLLOW_DISTANCE )
        {
            GetGuiSystem()->HandleMessage( GUI_MSG_SHOW_HUD_OVERLAY, HUD_PROXIMITY_METER, 1 /* 1 = green bar */ );
        }
    }

    if ( mCamInfo.active )
    {
        //TODO: if there are multiple players, should determine which gets the camera set...
        int camFlags = SuperCamCentral::FORCE;
        camFlags |= mCamInfo.cut ? SuperCamCentral::CUT : 0x00000000;
        camFlags |= mCamInfo.quickTransition ? SuperCamCentral::QUICK : 0x00000000;
        SuperCamManager::GetInstance()->GetSCC( 0 )->SelectSuperCam( mCamInfo.type, camFlags );
    }
    
    mState = STAGE_IDLE;
	
	//Clear all Harass cars if they are present 

    //Chase cars should only be removed on mission success/fail
	//GetGameplayManager()->ClearAllChaseCars();



    if ( mTrafficDensity >= 0 )
    {
        ITrafficSpawnController* tsc = TrafficManager::GetSpawnController();
        tsc->SetMaxTraffic( mTrafficDensity );
    }

    mStartBonusObjectives = false;

    //Enable traffic so long as the notrafficflag is false.
    if (mbNoTrafficForStage == false)
    {
        pTraffic->EnableTraffic();
    }

    //
    // Start the countdown timer if required
    //
    if( mCountdownEnabled )
    {
        //
        // put all the vehicles into "limbo"
        //
        PutAllAisInLimbo( true );

        // supress letter box
        //
        AnimatedCam::SupressNextLetterbox();

       //making sure that we only trigger this event once this once since Evil DLongs code makes the first mission stage reset twice :'(
        if(GetMissionManager()->GetLoadingState() == MissionManager::STATE_INVALID)
        {
            GetEventManager()->TriggerEvent( EVENT_GUI_COUNTDOWN_START );
            
            if(GetGameplayManager()->GetCurrentMission()->IsWagerMission() == true)
            {
                GetGameplayManager()->GetCurrentMission()->SetMissionTime(1);
            }
        }
        mbDisablePlayerControlForCountDown = true;      
       
//        GetGuiSystem()->HandleMessage( GUI_MSG_SHOW_HUD_OVERLAY, HUD_COUNT_DOWN );
    }

    CGuiScreenHud* currentHud = GetCurrentHud();
    if( currentHud != NULL )
    {
        if( mb_UseElapsedTime && this->GetObjective()->GetObjectiveType() == MissionObjective::OBJ_RACE )
        {
            RaceObjective* raceObjective = static_cast<RaceObjective*>( this->GetObjective() );
            rAssert( raceObjective != NULL );

            // set blinking interval to [ partime - 10 sec, partime ]
            //
            int parTimeInMilliseconds = raceObjective->GetParTime() * 1000;
            currentHud->SetTimerBlinkingInterval( parTimeInMilliseconds - 10000, parTimeInMilliseconds );
        }
        else
        {
            // restore blinking interval to [ 10 sec, 0 sec ]
            //
            currentHud->SetTimerBlinkingInterval( 10000, 0 );
        }
    }

    //check for character respawn on this stage

    if ( strcmp(mPlayerRespawnLocatorName,"NULL") != 0)
    {
        Vehicle* pVehicle= NULL;
        Character* pCharacter = NULL;

        pVehicle = GetGameplayManager()->GetCurrentVehicle();
        pCharacter= GetAvatarManager()->GetAvatarForPlayer(0)->GetCharacter();
    
   
        //check if the player is in a car
        if (pCharacter->IsInCarOrGettingInOut() == true )
        {
            //they are in a car, put their ass on the street
            GetAvatarManager()->PutCharacterOnGround(pCharacter,pVehicle);
            Locator* playerLoc = p3d::find<Locator>( mPlayerRespawnLocatorName);
            rTuneAssertMsg(playerLoc != NULL,"Cant Find Locator to Player for PlacePlayerAtLocatorName!\n");
            GetGameplayManager()->PlaceCharacterAtLocator( pCharacter, playerLoc );
        }
    }

    //check for player car reset
    if (strcmp(mPlayerCarRespawnLocatorName,"NULL") !=0 )
    {
        Vehicle*  pVehicle = NULL;

        pVehicle = GetGameplayManager()->GetCurrentVehicle();
        rTuneAssertMsg(pVehicle != NULL,"Error: with msPlacePlayerCarAtLocatorName(); Player does NOT currently have a vehicle! \n");

        GetGameplayManager()->PlaceVehicleAtLocatorName(pVehicle,mPlayerCarRespawnLocatorName);
    }


    //if this a dummy stage and we want to pause the screen black

    if(mbStayBlackForStage == true)
    {
        
        GetGameplayManager()->ManualControlFade(true);
        //check if the iris is closed
        if (GetGameplayManager()->IsIrisClosed() == true)
        {
            //do nothing since its black no need to black screen again
        }
        else
        {
            GetGameplayManager()->PauseForFadeToBlack(1.0);
        }
    }

   

    //check for level over script command
    //
    if( mbLevelOver || mbGameOver )
    {
        GetGameplayManager()->SetLevelComplete();
        GetGameFlow()->SetContext( CONTEXT_PAUSE );

        if(mbGameOver)
        {
            GetGameplayManager()->SetGameComplete();
        }
    }
}



//=============================================================================
// MissionStage::VehicleInfoInitialize
//=============================================================================
// Description: Comment
//
// Parameters:  ()
//
// Return:      void 
//
//=============================================================================
void MissionStage::VehicleInfoInitialize()
{
    int i;
    for( i = 0; i < mNumVehicles; i++ )
    {
        // new
        // greg
        // jan 7, 2003

        //Chuck 3:16
        //add car to activelist in case it was used in a earlier stage and got removed from the world.
        if ( mVehicles[ i ].vehicle != NULL)
        {    
            //This is to deal with continuity errors.
            if ( !GetGameplayManager()->TestForContinuityErrorWithCar( mVehicles[ i ].vehicle, false ) )
            {
                mVehicles[ i ].vehicleAINum = GetVehicleCentral()->AddVehicleToActiveList( mVehicles[ i ].vehicle );
                GetGameplayManager()->ReleaseFromVDU(mVehicles[ i ].vehicle->mName, NULL);
            }
            else
            {
                //Remove again, just in case.
                GetVehicleCentral()->RemoveVehicleFromActiveList( mVehicles[ i ].vehicle );
                continue;
            }
        }

        // just in case
        // this could change when husk is swapped in and then out and then vehicle back in
        mVehicles[i].vehicleAINum = GetVehicleCentral()->GetVehicleId(mVehicles[i].vehicle, true);

        if( mVehicles[ i ].spawn != NULL )
        {
            ITrafficSpawnController* tsc = TrafficManager::GetSpawnController();
            rmt::Vector spawnLoc;
            mVehicles[ i ].spawn->GetLocation( &spawnLoc );
            rmt::Sphere spawnSphere( spawnLoc, 5.0f );
            tsc->ClearTrafficInSphere( spawnSphere );
            GetGameplayManager()->PlaceVehicleAtLocator( 
                mVehicles[ i ].vehicle, 
                mVehicles[ i ].spawn );
            
            //chuck: repair the car in the case it was used in a previous stage like the cell phone cars or cola truck.           
            mVehicles[i].vehicle->ResetFlagsOnly(true); // greg - that call didn't quite do enough.
        }

        VehicleAI* ai = mVehicles[ i ].vehicleAI;
        if( ai != NULL )
        {
            GetVehicleCentral()->SetVehicleController( mVehicles[ i ].vehicleAINum, ai );

            // try this
            // set all cars to use out of car controller, unless avatar gets in them or they have some ai
            // 
            if(mVehicles[i].vehicle)
            {
                 //chuck: regardless of ai type we will now allow the car to be damaged
                //unless its a dump and collect mission
                if (GetObjective()->GetObjectiveType() != MissionObjective::OBJ_DUMP)
                {
                    mVehicles[i].vehicle->SetVehicleCanSustainDamage(true);
                }
                else
                {
                    mVehicles[i].vehicle->SetVehicleCanSustainDamage(false);
                }

                mVehicles[i].vehicle->SetInCarSimState();
            }


            // enable driving on both sides of the road when there's no traffic
            if( mbNoTrafficForStage || TrafficManager::GetInstance()->GetMaxTraffic() == 0 )
            {
                ai->SetUseMultiplier( false );
            }
            ai->Initialize();
            ai->SetActive( true );

            //chuck: regardless of ai type we will now allow the car to be damaged


            
            switch( ai->GetType() )
            {
            case VehicleAI::AI_WAYPOINT:
                {
                    WaypointAI* wai;
                    wai = dynamic_cast<WaypointAI*>( ai );
                    rAssert( wai != NULL );
        
                    wai->ClearWaypoints();
                    for( int j = 0; j < mNumWaypoints; j++ )
                    {
                        wai->AddWaypoint( mWaypoints[ j ] );
                    }

                    break;
                }
            case VehicleAI::AI_CHASE:
                {
                    ChaseAI* cai;
                    cai = dynamic_cast<ChaseAI*>( ai );
                    rAssert( cai != NULL );

                    //Vehicle* playervehicle;
                    //cai->SetTarget( playervehicle );
                    
                    break;
                }
            default:
                {
                    rAssert( false );
                    break;
                }
            }//end  switch
        }//end if ai null check	
        else
        {
            if(mVehicles[i].vehicle)    // do this?
            {
                mVehicles[i].vehicle->SetOutOfCarSimState();

                //chuck: any vehicles created with an AI with now be invulnerable to damage
                //this will get set to sustain damage with the AI is intialized or added.
                mVehicles[i].vehicle->SetVehicleCanSustainDamage(false);


            }
        }
	}//end of mVehicles loop

    if ( GetGameplayManager()->mIsDemo )
    {
        //Setup the player car to follow waypoints too..
        Vehicle* playerCar = GetGameplayManager()->GetCurrentVehicle();
        rAssert( playerCar );
        VehicleAI* ai = GetVehicleCentral()->GetVehicleAI( playerCar );
        rAssert( ai );

        WaypointAI* wai = dynamic_cast<WaypointAI*>(ai);
        rAssert( wai );

        wai->Initialize();
        wai->SetActive( true );

        wai->ClearWaypoints();
        for( int j = 0; j < mNumWaypoints; j++ )
        {
            wai->AddWaypoint( mWaypoints[ j ] );
        }

        GetVehicleCentral()->SetVehicleController( playerCar->mVehicleCentralIndex, ai );
        playerCar->SetVehicleCanSustainDamage( false );
    }
}


//=============================================================================
// MissionStage::Start
//=============================================================================
// Description: Comment
//
// Parameters:  ()
//
// Return:      void 
//
//=============================================================================
void MissionStage::Start()
{
    radKey32 musicKey;
    radKey32 musicStateKey;
    radKey32 musicStateEventKey;

    DisplayMissionStageIndexMessage();

    mState = STAGE_INPROGRESS;

    if ( mIsBonusObjectiveStart )
    {
        mStartBonusObjectives = true;
    }

    //
    // This appears to be the best point for analyzing the stage
    // to see if we should inform the music player of something
    // dramatic in the mission play -- Esan
    //
    if( GetMusicChangeFlag() )
    {
        unsigned int numConditions;
        unsigned int i;
        bool isClose = false;

        //
        // Last stage, cue the drama
        //
        numConditions = GetNumConditions();
        for( i = 0; i < numConditions; i++ )
        {
            if( GetCondition( i ) != NULL && GetCondition( i )->IsClose() )
            {
                isClose = true;
                break;
            }
        }

        if( isClose )
        {
            GetEventManager()->TriggerEvent( EVENT_MISSION_DRAMA );
        }
    }

    musicKey = GetStageStartMusicEvent();
    if( musicKey != 0 )
    {
        GetEventManager()->TriggerEvent( EVENT_CHANGE_MUSIC, &musicKey );
    }

    GetStageMusicState( musicStateKey, musicStateEventKey );
    if( musicStateKey != 0 )
    {
        MusicStateData data( musicStateKey, musicStateEventKey );
        GetEventManager()->TriggerEvent( EVENT_CHANGE_MUSIC_STATE, &data );
    }
}

//=============================================================================
// MissionStage::Update
//=============================================================================
// Description: Comment
//
// Parameters:  ( unsigned int elapsedTime )
//
// Return:      void 
//
//=============================================================================
void MissionStage::Update( unsigned int elapsedTime )
{
BEGIN_PROFILE("MissionStage Update");
    mObjective->Update( elapsedTime );

        //Chuck: Reward player if this was a gamble race
        //I hate putting in code there, seem ill planned imho too much info hiding       

        //Check if objective was a race 
        if  ( mObjective->GetObjectiveType() == MissionObjective::OBJ_RACE) 
        { 
            //it was a race dynamic cast to a race objective ptr should be ok we dont do this alot
            RaceObjective* pRaceObjective = dynamic_cast <RaceObjective *> (mObjective);
            rAssert(pRaceObjective);

            if (pRaceObjective->QueryIsGambleRace() == true && !mbRacePaidOut )
            {
                //check the player time vs the par time Reward the player with coins and reward screen
                int elapsedtime = GetGameplayManager()->GetCurrentMission()->GetMissionTimeLeftInSeconds();
                int partime =pRaceObjective->GetParTime();

                if( ( elapsedtime <= partime ) && mObjective->IsFinished() )
                {
                    mbRacePaidOut = true;
                    //do rewards stuff here                   
                    GetCoinManager()->AdjustBankValue( (int)( rmt::LtoF(mRaceEnteryFee) + (rmt::FtoL(GetGameplayManager()->GetCurrentVehicle()->GetGamblingOdds() * rmt::LtoF(mRaceEnteryFee))) ) );
                    GetEventManager()->TriggerEvent( EVENT_COLLECTED_COINS);

                    RenderEnums::LevelEnum currentLevel = GetGameplayManager()->GetCurrentLevelIndex();
                    int currentBestTime = GetCharacterSheetManager()->GetGambleRaceBestTime( currentLevel );
                    if( currentBestTime < 0 || elapsedtime < currentBestTime )
                    {
                        GetCharacterSheetManager()->SetGambleRaceBestTime( currentLevel, elapsedtime );

                        const int NEW_BEST_TIME = 1;
                        GetEventManager()->TriggerEvent( EVENT_GAMBLERACE_SUCCESS, (void*)(intptr_t)NEW_BEST_TIME );
                    }
                    else
                    {
                        GetEventManager()->TriggerEvent( EVENT_GAMBLERACE_SUCCESS );
                    }
                    //Fire off some thing saying user Beat Par Time you get coins overlay thingy
                }
                else
                {
                    //GetCurrentHud()->HandleMessage(GUI_MSG_HIDE_HUD_OVERLAY,HUD_MISSION_COMPLETE);
                    if ( elapsedtime > partime)
                    {
                        GetEventManager()->TriggerEvent( EVENT_GAMBLERACE_FAILURE);                                       
                        
                        if (elapsedtime > (partime+15))
                        {
                            TimeOutCondition* pTimeOutCondition = new TimeOutCondition();                        
                            pTimeOutCondition->SetViolated(true);
                            unsigned int counter = 0;
                            counter += this->GetNumConditions() +1;
                            this->SetCondition(this->GetNumConditions(),pTimeOutCondition);
                            this->SetNumConditions( counter);

                            mState= STAGE_FAILED;
                            GetEventManager()->TriggerEvent( EVENT_GAMBLERACE_FAILURE);

                            mbRacePaidOut = true;
                        }
                    }
                }
            }
        }    

    if( mObjective->IsFinished() )
    {
        mState = STAGE_COMPLETE;
        OnStageCompleteSuccessful();		
        DestroyAllSafeZones ();
        triggerStageDialog();            

    }
    else
    {
        for( int i = 0; i < mNumConditions; i++ )
        {
            if( mConditions[ i ] == NULL )
            {
                continue;
            }
            mConditions[ i ]->Update( elapsedTime );
            
            if( mConditions[ i ]->IsViolated() )
            {
                mState = STAGE_FAILED;
            }
            else if ( mConditions[ i ]->LeaveInterior() )
            {
                mState = STAGE_BACKUP;
            }
        }
    }

    Vehicle* p_vehicle =NULL;
    //get players p1 position
    p_vehicle=GetAvatarManager()->GetAvatarForPlayer( 0 )->GetVehicle();

    //player must be the car for safezone check
    if (p_vehicle != NULL)
    {

        //check if the player car is inside the safezones for this stage.
        for( int i=0; i<MAX_SAFEZONES;i++)
        {
            Vehicle* p_vehicle =NULL;
            //get players p1 position
            p_vehicle=GetAvatarManager()->GetAvatarForPlayer( 0 )->GetVehicle();
            rmt::Vector player_position;
            p_vehicle->GetPosition(&player_position);
            
            if (m_SafeZone_Array[i] != NULL)
            {
                //if true and false
                if ( m_SafeZone_Array[i]->InsideZone(player_position) && (mb_InsideSafeZone == false))
                {
                    //player has entered safezone
                    GetGameplayManager()->DisableAllChaseAI();
                    mb_InsideSafeZone = true;
                }
                

                //if false and true
                if ( (m_SafeZone_Array[i]->InsideZone(player_position) == false )  && (mb_InsideSafeZone) )
                {
                    //just left the safezone
                    GetGameplayManager()->EnableAllChaseAI();
                    mb_InsideSafeZone = false;
                }
               
            } //end if check if safezone isnt null
        }//end for loop to check safezones
    }//end if player is inside their car

    //Chuck: Disable player control of car while count down is in progress.
    if (mbDisablePlayerControlForCountDown == true)
    {
        Vehicle* v = GetGameplayManager()->GetCurrentVehicle();
        if (v != NULL)
        {
            v->SetDisableGasAndBrake(true);
            v->SetEBrake( 1.0f, 0.0f );
            VehicleController* controller = GetVehicleCentral()->GetVehicleController(
                GetVehicleCentral()->GetVehicleId(GetGameplayManager()->GetCurrentVehicle()));
            if( controller )
            {
                rAssert(dynamic_cast<HumanVehicleController*>(controller));
                static_cast<HumanVehicleController*>(controller)->SetDisableReset(true);
            }
        }

    }
  
END_PROFILE("MissionStage Update");
}

//=============================================================================
// MissionStage::HandleEvent
//=============================================================================
// Description: Comment
//
// Parameters:  ( EventEnum id, void* pEventData )
//
// Return:      void 
//
//=============================================================================
void MissionStage::HandleEvent( EventEnum id, void* pEventData )
{
    switch (id)
    {
    case EVENT_GUI_MISSION_START:
        {
            mbDisablePlayerControlForCountDown = false;
            if ( GetGameplayManager()->GetCurrentVehicle() != NULL)
            {
                GetGameplayManager()->GetCurrentVehicle()->SetDisableGasAndBrake(false);
                VehicleController* controller = GetVehicleCentral()->GetVehicleController(
                    GetVehicleCentral()->GetVehicleId(GetGameplayManager()->GetCurrentVehicle()));
                if( controller )
                {
                    rAssert(dynamic_cast<HumanVehicleController*>(controller));
                    static_cast<HumanVehicleController*>(controller)->SetDisableReset(false);
                }
            }

            if (GetGameplayManager()->GetCurrentMission()->IsWagerMission() == true)
            {
                //get a traffic ptr
                ITrafficSpawnController* pTraffic = TrafficManager::GetSpawnController(); 
                pTraffic->EnableTraffic();
            }
            
            break;
        }
    default:
        {
            break;
        }
    }
}

//=============================================================================
// MissionStage::SetStageTime
//=============================================================================
// Description: Comment
//
// Parameters:  ( StageTimeType type, unsigned int seconds )
//
// Return:      void 
//
//=============================================================================
void MissionStage::SetStageTime( StageTimeType type, unsigned int seconds )
{
    mStageTimeType = type;
    mStageTime = seconds + 1;  //This is to make the time down look better.
}

//=============================================================================
// MissionStage::GetStageTime
//=============================================================================
// Description: Comment
//
// Parameters:  ( StageTimeType &type, unsigned int &seconds )
//
// Return:      void 
//
//=============================================================================
void MissionStage::GetStageTime( StageTimeType &type, unsigned int &seconds )
{
    type = mStageTimeType;
    seconds = mStageTime;
}

//=============================================================================
// MissionStage::LoadMissionStart
//=============================================================================
// Description: Comment
//
// Parameters:  ()
//
// Return:      bool 
//
//=============================================================================
bool MissionStage::LoadMissionStart()
{
    if( mNumCharacters > 0 && mCharacters[ 0 ].pZoneEventLocator != NULL )
    {
        GetEventManager()->TriggerEvent( EVENT_FIRST_DYNAMIC_ZONE_START, 
                                         static_cast<void*>( mCharacters[ 0 ].pZoneEventLocator ) );

        return true;
    }

    return false;
}

//=============================================================================
// MissionStage::SetCameraInfo
//=============================================================================
// Description: Comment
//
// Parameters:  ( SuperCam::Type type, bool cut, bool quickTransition )
//
// Return:      void 
//
//=============================================================================
void MissionStage::SetCameraInfo( SuperCam::Type type, bool cut, bool quickTransition )
{
    mCamInfo.active = true;
    mCamInfo.cut = cut;
    mCamInfo.quickTransition = quickTransition;
    mCamInfo.type = type;
}

//=============================================================================
// MissionStage::GetVehicle
//=============================================================================
// Description: Comment
//
// Parameters:  ( unsigned int which )
//
// Return:      Vehicle
//
//=============================================================================
Vehicle* MissionStage::GetVehicle(  int which )
{
   
    return mVehicles[ which ].vehicle;
}


//=============================================================================
// MissionStage::SetChaseSpawnRate
//=============================================================================
// Description: Sets the Max number of harras AI cars that spawn for this stage
//
// Parameters:  ( unsigned int which )
//
// Return:      Vehicle
//
//=============================================================================
void MissionStage::SetChaseSpawnRate( char* vehicle_name, unsigned int max_chase_cars )
{
	for (int i =0; i<MAX_CHASE_STRUCTS;i++)
	{
		if ( strcmp (m_ChaseData_Array[i].vehiclename,"NULL") ==0)
		{
			strcpy(m_ChaseData_Array[i].vehiclename,vehicle_name);
			m_ChaseData_Array[i].mChaseVehicleSpawnRate = max_chase_cars;
		}
	}
}

  
//=============================================================================
// MissionStage::AddSafeZone
//=============================================================================
// Description: Adds a safezone instance to the mission stages m_SafeZone_Array
//
// Parameters:  ( CarStartLocator* locator, unsigned int radius)
//
// Return:      int , 0 if ok -1 if out of space.
//
//=============================================================================
int MissionStage::AddSafeZone ( CarStartLocator* locator, unsigned int radius)
{
    for (int i =0;i<MAX_SAFEZONES;i++)
    {
        if (m_SafeZone_Array[i] == NULL)
        {
            #ifdef RAD_GAMECUBE
                HeapMgr()->PushHeap( GMA_GC_VMM );
            #else
                HeapMgr()->PushHeap( GMA_LEVEL_MISSION );
            #endif
            m_SafeZone_Array[i] = new SafeZone (locator,radius);
            #ifdef RAD_GAMECUBE
                HeapMgr()->PopHeap( GMA_GC_VMM );
            #else
                HeapMgr()->PopHeap( GMA_LEVEL_MISSION );
            #endif
            return 0; 
        }
    }

    return -1;

} 




//******************************************************************************
//
// Private Member Functions
//
//******************************************************************************

//=============================================================================
// MissionStage::ActivateVehicle
//=============================================================================
// Description: Comment
//
// Parameters:  ( Vehicle* vehicle, bool bIsActive )
//
// Return:      void 
//
//=============================================================================
void MissionStage::ActivateVehicle( Vehicle* vehicle, bool bIsActive )
{
    rAssert( vehicle );
    VehicleAI* ai = GetVehicleCentral()->GetVehicleAI( vehicle );
    rAssert( ai );

    ai->SetActive( bIsActive );
}


//=============================================================================
// MissionStage::DestroyALLSafeZones
//=============================================================================
// Description: deletes all safezones in the  mission stages 
// Parameters:  none
//
// Return:      void
//
//=============================================================================
void MissionStage::DestroyAllSafeZones ( )
{
    for (int i =0;i<MAX_SAFEZONES;i++)
    {
        if (m_SafeZone_Array[i] != NULL)
        {
            delete m_SafeZone_Array[i];
            m_SafeZone_Array[i]=NULL;
             
        }
    }  

} 

//=============================================================================
// MissionStage::triggerStageDialog
//=============================================================================
// Description: Play dialog associated with stage completion if it exists
//
// Parameters:  None
//
// Return:      void 
//
//=============================================================================
void MissionStage::triggerStageDialog()
{
    DialogEventData data;
    Character* avatarCharacter;
    const char* modelName;

    if( mDialogEventKey != 0 )
    {
        avatarCharacter = GetAvatarManager()->GetAvatarForPlayer( 0 )->GetCharacter();
        modelName = GetCharacterManager()->GetModelName( avatarCharacter );
        data.charUID1 = tEntity::MakeUID( modelName );
        data.charUID2 = mConversationCharacterKey;
        data.dialogName = mDialogEventKey;

        GetEventManager()->TriggerEvent( EVENT_IN_GAMEPLAY_CONVERSATION, static_cast<void*>(&data) );
    }
}

//=============================================================================
// MissionStage::SetLockRequirement
//=============================================================================
// Description: Comment
//
// Parameters:  ( unsigned int which, LockRequirement::Type type, const char* name )
//
// Return:      void 
//
//=============================================================================
void MissionStage::SetLockRequirement( unsigned int which, LockRequirement::Type type, const char* name )
{
    rAssert( which < MAX_LOCK_REQUIREMENTS );

    unsigned int nameLen = strlen(name);

    rAssert( nameLen < LockRequirement::MAX_NAME_LEN );

    mRequirement[ which ].mType = type;
    strncpy( mRequirement[ which ].mName, name, (nameLen < LockRequirement::MAX_NAME_LEN) ? nameLen : LockRequirement::MAX_NAME_LEN );
    mRequirement[ which ].mName[nameLen] = '\0';  //+1 is added on creation of this mName

    mMissionLocked = true;
}

//=============================================================================
// MissionStage::GetLockRequirement
//=============================================================================
// Description: Comment
//
// Parameters:  ( unsigned int which )
//
// Return:      const 
//
//=============================================================================
const MissionStage::LockRequirement& MissionStage::GetLockRequirement( unsigned int which )
{
    rAssert( which < MAX_LOCK_REQUIREMENTS );

    return mRequirement[ which ];
}

//=============================================================================
// MissionStage::DisplayMissionStageIndexMessage
//=============================================================================
// Description: Comment
//
// Parameters:  ()
//
// Return:      void 
//
//=============================================================================
void MissionStage::DisplayMissionStageIndexMessage()
{
    if( mbShowMessage && !GetMissionLocked() && miStartMessageIndex >= 0 )
    {
        GetEventManager()->TriggerEvent( EVENT_SHOW_MISSION_OBJECTIVE,
                                         reinterpret_cast<void*>( (intptr_t)miStartMessageIndex ) );
    }
    else
    {
        // this just updates the mission objective icon on the HUD, if changed
        //
        GetEventManager()->TriggerEvent( EVENT_SHOW_MISSION_OBJECTIVE,
                                         reinterpret_cast<void*>( -1 ) );
    }
}

//=============================================================================
// MissionStage::SetCountdownEnabled
//=============================================================================
// Description: Sets the flag that will later enable the countdown timer
//              when this stage starts
//
// Parameters:  none
//
// Return:      void 
//
//=============================================================================
void MissionStage::SetCountdownEnabled( radKey32 dialogID, tUID secondSpeakerUID )
{
    mCountdownEnabled = true;

    rAssert( mCountdownSequenceUnits == NULL );
    mCountdownSequenceUnits = new( GMA_LEVEL_MISSION ) CountdownSequenceUnit[ MAX_NUM_COUNTDOWN_SEQUENCE_UNITS ];
    rAssert( mCountdownSequenceUnits != NULL );

    for( int i = 0; i < MAX_NUM_COUNTDOWN_SEQUENCE_UNITS; i++ )
    {
        mCountdownSequenceUnits[ i ].durationTime = 0;
    }

    mNumCountdownSequenceUnits = 0;

    mCountdownDialogKey = dialogID;
    mSecondSpeakerUID = secondSpeakerUID;
}

void MissionStage::AddCountdownSequenceUnit( const char* textID, int durationTime )
{
    rTuneAssertMsg( mNumCountdownSequenceUnits < MAX_NUM_COUNTDOWN_SEQUENCE_UNITS,
                    "Number of countdown sequence units exceeds maximum!" );

    strcpy( mCountdownSequenceUnits[ mNumCountdownSequenceUnits ].textID, textID );
    mCountdownSequenceUnits[ mNumCountdownSequenceUnits ].durationTime = durationTime;

    mNumCountdownSequenceUnits++;
}

MissionStage::CountdownSequenceUnit* MissionStage::GetCountdownSequenceUnit( int index ) const
{
    rAssert( index >= 0 );

    if( index < mNumCountdownSequenceUnits )
    {
        rAssert( mCountdownSequenceUnits != NULL );

        return &(mCountdownSequenceUnits[ index ]);
    }
    else
    {
        return NULL;
    }
}

void MissionStage::PutAllAisInLimbo( bool inLimbo )
{
    if( inLimbo )
    {
        int i;
        for( i = 0; i < MAX_VEHICLES; ++i )
        {
            VehicleAI* ai = mVehicles[ i ].vehicleAI;
            if( ai != NULL )
            {
                ai->EnterLimbo();
            }
        }
    }
    else
    {
        int i;
        for( i = 0; i < MAX_VEHICLES; ++i )
        {
            VehicleAI* ai = mVehicles[ i ].vehicleAI;
            if( ai != NULL )
            {
                ai->ExitLimbo();
            }
        }
    }
}

//=============================================================================
// MissionStage::DoTransition
//=============================================================================
// Description: Comment
//
// Parameters:  ()
//
// Return:      void 
//
//=============================================================================
void MissionStage::DoTransition()
{
    if ( mIrisAtEnd )
    {
        //Do Forced car Swapping while we are irising
        if(mbSwapInDefaultCar == true)
        {
            //do the swapping
        }
        GetGameplayManager()->PauseForIrisClose( mIrisSpeed );
    } else if ( mFadeOutAtEnd )
    {
        //Do Forced car Swapping while we are irising
        if(mbSwapInDefaultCar == true)
        {
            //do the swapping
             SwapInDefaultCarStart();
        }
        GetGameplayManager()->PauseForFadeToBlack( mIrisSpeed );
       
    }
}


//sets mb_UseElapsed time to true which make hud counter count up.
void MissionStage::UseElapsedTime()
{
    mb_UseElapsedTime = true;
}

bool MissionStage::QueryUseElapsedTime()
{
    return mb_UseElapsedTime;
}

//used for Gamble Races
void MissionStage::SetRaceEnteryFee(int coins)
{
    mRaceEnteryFee = coins;
}

void MissionStage::PutMFPlayerInCar( )
{
    mbPutPlayerInCar = true;
}

void MissionStage::DisableHitAndRun()
{
    mb_DisableHitAndRun = true;
}


void MissionStage::SwapInDefaultCar()
{
    mbSwapInDefaultCar = true;
}

void MissionStage::SwapInDefaultCarStart()
{
    Vehicle* pVehicle= NULL;
    Character* pCharacter = NULL;

    //get Gameplaymanager and take manual control of fadein
    GetGameplayManager()->ManualControlFade(true);

    pVehicle = GetGameplayManager()->GetCurrentVehicle();
    pCharacter= GetAvatarManager()->GetAvatarForPlayer(0)->GetCharacter();
    
    //check if car is a forced car

    if (pVehicle == GetGameplayManager()->mVehicleSlots[GameplayManager::eOtherCar].mp_vehicle )
    {        
        //check if the player is in a car
        if (pCharacter->IsInCarOrGettingInOut() == true )
        {
            //they are in a car, put their ass on the street
            GetAvatarManager()->PutCharacterOnGround(pCharacter,pVehicle);
            Locator* playerLoc = p3d::find<Locator>( mSwapPlayerRespawnLocatorName);
            rTuneAssertMsg(playerLoc != NULL,"Cant Find Locator to Spawn Player after Car SWAP !\n");
            GetGameplayManager()->PlaceCharacterAtLocator( pCharacter, playerLoc );
        }

        //Removed  the forced car from the world
        //GetGameplayManager()->DumpCurrentCar();
        GetGameplayManager()->MDKVDU();

        //load the players default car
        GetLoadingManager()->AddRequest(FILEHANDLER_PURE3D,
            GetGameplayManager()->mVehicleSlots[GameplayManager::eDefaultCar].filename,
            GMA_LEVEL_MISSION,
            GetGameplayManager()->mVehicleSlots[GameplayManager::eDefaultCar].filename,
            "Default",
            this
            );
    }

}


void MissionStage::OnProcessRequestsComplete( void* pUserData)
{
    //changed the forced car to an AI type car and so its locked from player
    if( GetGameplayManager()->GetCurrentMission()->IsForcedCar() )
    {
        Character* pCharacter = NULL;

        GetGameplayManager()->mVehicleSlots[GameplayManager::eOtherCar].mp_vehicle->SetUserDrivingCar(false);
        GetGameplayManager()->mVehicleSlots[GameplayManager::eOtherCar].mp_vehicle->TransitToAI();
    
        //removed the NPC character driver.
        pCharacter = GetGameplayManager()->mVehicleSlots[GameplayManager::eOtherCar].mp_vehicle->GetDriver();
        if (pCharacter != NULL)
        {
            GetGameplayManager()->mVehicleSlots[GameplayManager::eOtherCar].mp_vehicle->SetDriver(NULL);
            GetCharacterManager()->RemoveCharacter(pCharacter);
        }
        GetGameplayManager()->PlaceVehicleAtLocatorName(
        GetGameplayManager()->mVehicleSlots[GameplayManager::eOtherCar].mp_vehicle,
            mSwapForcedCarRespawnLocatorName);
    }

    //init the vehicle
    Vehicle* vehicle;
    char conName[64];
    sprintf(conName,"%s.con", GetGameplayManager()->mVehicleSlots[GameplayManager::eDefaultCar].name);
    vehicle = GetGameplayManager()->AddLevelVehicle( GetGameplayManager()->mVehicleSlots[GameplayManager::eDefaultCar].name,GameplayManager::eDefaultCar, conName);
    GetGameplayManager()->SetCurrentVehicle(vehicle);

    //place at the default car right locator.

   GetGameplayManager()->PlaceVehicleAtLocatorName( vehicle, mSwapDefaultCarRespawnLocatorName );
   //GetGameplayManager()->PlaceCharacterAtLocator( player, mPlayerRestart );
   
   //update the mission so we dont reload default car since it being done in this method
   GetGameplayManager()->GetCurrentMission()->SetSwappedCarsFlag(true);

  

   //cleanup any cars lying around while we are in an iris state.
   GetGameplayManager()->MDKVDU();
   
   //open fade
   GetGameplayManager()->ManualControlFade(false);

};

void MissionStage::SetSwapDefaultCarRespawnLocatorName(const char* locatorName)
{
    strncpy(mSwapDefaultCarRespawnLocatorName,locatorName,32);
    mSwapDefaultCarRespawnLocatorName[31]='\0';
}

void MissionStage::SetSwapPlayerRespawnLocatorName(const char* locatorName)
{
    strncpy(mSwapPlayerRespawnLocatorName,locatorName,32);
    mSwapPlayerRespawnLocatorName[31]='\0';
}

void MissionStage::SetSwapForcedCarRespawnLocatorName(const char* locatorName)
{
    strncpy(mSwapForcedCarRespawnLocatorName,locatorName,32);
    mSwapForcedCarRespawnLocatorName[31]='\0';
}


void MissionStage::EnableTraffic()
{

}

void MissionStage::DisableTraffic()
{
    mbNoTrafficForStage = true;
}

void MissionStage::ClearTrafficForStage()
{
    mbClearTrafficForStage = true;
}

void MissionStage::SetPlayerRespawnLocatorName(const char* locatorName)
{
    strncpy(mPlayerRespawnLocatorName,locatorName,32);
    mPlayerRespawnLocatorName[31] = '\0';
}

void MissionStage::SetmsPlayerCarRespawnLocatorName(const char* locatorName)
{
    strncpy(mPlayerCarRespawnLocatorName,locatorName,32);
    mPlayerCarRespawnLocatorName[31]='\0';
}

void MissionStage::OnStageCompleteSuccessful()
{
    if ( mStagePayout > 0 )
    {
        GetCoinManager()->AdjustBankValue( mStagePayout );
    }
    HasPresentationInfo::OnStageCompleteSuccessful();
}

void MissionStage::SetCharacterToHide(const char* charactername)
{
    strncpy(mCharacterToHide,charactername,16);
    mCharacterToHide[15]='\0';
}

void MissionStage::SetLevelOver()
{
    mbLevelOver = true;
}

//=============================================================================
// MissionStage::SetStageMusicState
//=============================================================================
// Description: Set the radMusic state change that should be triggered when
//              this stage starts
//
// Parameters:  stateKey - name of state
//              stateEventKey - name of event
//
// Return:      void 
//
//=============================================================================
void MissionStage::SetStageMusicState( radKey32 stateKey, radKey32 stateEventKey )
{
    mMusicStateKey = stateKey;
    mMusicStateEventKey = stateEventKey;
}

//=============================================================================
// MissionStage::GetStageMusicState
//=============================================================================
// Description: Get the info for the radMusic state change that should be 
//              triggered when this stage starts
//
// Parameters:  stateKey - name of state
//              stateEventKey - name of event
//
// Return:      void 
//
//=============================================================================
void MissionStage::GetStageMusicState( radKey32& stateKey, radKey32& stateEventKey )
{
    stateKey = mMusicStateKey;
    stateEventKey = mMusicStateEventKey;
}


//returns the vehicle that hopefully is the main AI vehicle
Vehicle* MissionStage::GetMainAIVehicleForThisStage()
{
    int indexArray[MAX_VEHICLES];
    for (int k = 0; k < MAX_VEHICLES; ++k) indexArray[k] = -1;
    bool isAISlotInThisList = false;
    Vehicle* pAISlotVehicle = NULL;

    pAISlotVehicle = GetGameplayManager()->GetVehicleInSlot(GameplayManager::eAICar);

    //find out which vehicles in this stage have drivers and Are Active with AI.
    //we fill in array for the second pass
    for (int i=0; i <mNumVehicles;i++)
    {
        if (mVehicles[i].vehicle != NULL && mVehicles[i].vehicleAI != NULL)
        {
            //check if it has a driver.
            if (mVehicles[i].vehicle->GetDriver()  != NULL)
            {
                indexArray[i]=i;
            }
        }
    }

    //check all Active AI against the Main AI slot car 
    for (int j=0;j<MAX_VEHICLES;j++)
    {
        if (indexArray[j] > -1)
        {
            if (pAISlotVehicle != NULL)
            {
                if ( mVehicles[indexArray[j]].vehicle == pAISlotVehicle)
                {
                    isAISlotInThisList = true;
                    return mVehicles[indexArray[j]].vehicle;
                }
            }
        }
        isAISlotInThisList = false;
    }

    // return the first car since we cant determine which car is main ai for this stage 
    for (int j=0;j<MAX_VEHICLES;j++)
    {
        if (indexArray[j] > -1)
        {       
            return mVehicles[indexArray[j]].vehicle;           
        }       
    }
    //return NULL as a fall back.
    return NULL;
}

void MissionStage::AddDisabledTrigger( const char* name )
{
    if ( name == NULL || name[0] == '\0' )
    {
        return;
    }
    for ( int i = 0; i < mNumDisabledTriggers; ++i )
    {
        if ( strcmp( mDisabledTriggers[i].name, name ) == 0 )
        {
            return;
        }
    }
    if ( mNumDisabledTriggers < MAX_DISABLED_TRIGGERS )
    {
        strncpy( mDisabledTriggers[ mNumDisabledTriggers ].name, name, sizeof( mDisabledTriggers[0].name ) - 1 );
        mDisabledTriggers[ mNumDisabledTriggers ].name[ sizeof( mDisabledTriggers[0].name ) - 1 ] = '\0';
        mDisabledTriggers[ mNumDisabledTriggers ].applied = false;
        mDisabledTriggers[ mNumDisabledTriggers ].wasActive = true;
        mNumDisabledTriggers++;
    }
}

bool MissionStage::IsTriggerDisabled( const char* name ) const
{
    if ( name == NULL || name[0] == '\0' )
    {
        return false;
    }
    for ( int i = 0; i < mNumDisabledTriggers; ++i )
    {
        if ( strcmp( mDisabledTriggers[i].name, name ) == 0 )
        {
            return true;
        }
    }
    return false;
}

void MissionStage::ApplyDisabledTriggers()
{
    for ( int i = 0; i < mNumDisabledTriggers; ++i )
    {
        Locator* loc = p3d::find<Locator>( mDisabledTriggers[i].name );
        if ( loc != NULL )
        {
            if ( !mDisabledTriggers[i].applied )
            {
                mDisabledTriggers[i].wasActive = loc->GetFlag( Locator::ACTIVE );
                mDisabledTriggers[i].applied = true;
            }
            loc->SetFlag( Locator::ACTIVE, false );
        }
    }
}

void MissionStage::RestoreDisabledTriggers()
{
    for ( int i = 0; i < mNumDisabledTriggers; ++i )
    {
        if ( mDisabledTriggers[i].applied )
        {
            Locator* loc = p3d::find<Locator>( mDisabledTriggers[i].name );
            if ( loc != NULL )
            {
                loc->SetFlag( Locator::ACTIVE, mDisabledTriggers[i].wasActive );
            }
            mDisabledTriggers[i].applied = false;
        }
    }
}

void MissionStage::AddStageVehicleCharacter( const char* vehicleName, const char* charName, const char* joint, float rotation )
{
    if ( vehicleName == NULL || charName == NULL || mNumStageVehicleChars >= MAX_STAGE_VEHICLE_CHARS )
    {
        return;
    }
    StageVehicleCharInfo& info = mStageVehicleChars[ mNumStageVehicleChars ];
    strncpy( info.vehicleName, vehicleName, sizeof( info.vehicleName ) - 1 );
    info.vehicleName[ sizeof( info.vehicleName ) - 1 ] = '\0';
    strncpy( info.charName, charName, sizeof( info.charName ) - 1 );
    info.charName[ sizeof( info.charName ) - 1 ] = '\0';
    strncpy( info.joint, ( joint != NULL && joint[0] != '\0' ) ? joint : "pl",
             sizeof( info.joint ) - 1 );
    info.joint[ sizeof( info.joint ) - 1 ] = '\0';
    info.rotation = rotation;
    info.remove = false;
    mNumStageVehicleChars++;
}

void MissionStage::RemoveStageVehicleCharacter( const char* vehicleName, const char* charName )
{
    if ( vehicleName == NULL || charName == NULL || mNumStageVehicleChars >= MAX_STAGE_VEHICLE_CHARS )
    {
        return;
    }
    StageVehicleCharInfo& info = mStageVehicleChars[ mNumStageVehicleChars ];
    strncpy( info.vehicleName, vehicleName, sizeof( info.vehicleName ) - 1 );
    info.vehicleName[ sizeof( info.vehicleName ) - 1 ] = '\0';
    strncpy( info.charName, charName, sizeof( info.charName ) - 1 );
    info.charName[ sizeof( info.charName ) - 1 ] = '\0';
    info.remove = true;
    mNumStageVehicleChars++;
}

// Resolve a scripted vehicle passenger without confusing it with the
// player entity after SetStageCharacterModel.  Example: the player
// entity is still named "homer" while wearing the "wall" model and
// driving; AddStageVehicleCharacter(..., "homer", rear joint) means a
// separate Homer NPC in the back, not moving the Wallace driver there.
//
// Round 88 gated the split on the saved pre-swap model being exactly
// the scripted name; the build 185 gamelog shows that never fired
// (no separate-NPC line, player seated on the rear joint), because
// the saved model is whatever skin/costume name the player wore,
// not necessarily the scripted character name.  The reliable signal
// is the swap itself: this stage (or a still-active earlier stage)
// replaced the player model with a different character, so a
// scripted passenger carrying the player entity's name is that
// original character as a separate NPC.  An already-created split
// NPC is always reused, including by remove entries in later stages
// that no longer carry the model command.
static Character* ResolveStageVehicleCharacter( const char* charName, bool create,
                                                const char* stageModel )
{
    char npcName[ 64 ];
    snprintf( npcName, sizeof( npcName ), "%s_stageveh", charName );
    Character* splitNpc = GetCharacterManager()->GetCharacterByName( npcName );
    if ( splitNpc != NULL )
    {
        // Reused split NPC (retry/cancel): keep the player's real
        // pre-swap skin, not the scripted default model.  Build 186
        // seated Homer in the rear but in the default 'homer' model
        // while savedModel was the purchased skin 'h_undrwr'.
        if ( create && s_SavedPlayerModel[0] != '\0' )
        {
            const char* cur = GetCharacterManager()->GetModelName( splitNpc );
            if ( cur == NULL || strcmp( cur, s_SavedPlayerModel ) != 0 )
            {
                GetCharacterManager()->SwapData( splitNpc, s_SavedPlayerModel, "npd" );
                GameLog_Recordf( "MissionStage",
                    "Stage vehicle split NPC '%s' model restored to saved skin '%s'",
                    npcName, s_SavedPlayerModel );
            }
        }
        return splitNpc;
    }
    Character* ch = GetCharacterManager()->GetCharacterByName( charName );
    Character* player = GetCharacterManager()->GetCharacter( 0 );
    if ( ch != NULL && ch == player )
    {
        const char* playerModel = GetCharacterManager()->GetModelName( player );
        bool stageSwap = stageModel != NULL && stageModel[0] != '\0' &&
                         strcmp( stageModel, charName ) != 0;
        bool activeSwap = s_SavedPlayerModel[0] != '\0' &&
                          ( playerModel == NULL ||
                            strcmp( playerModel, charName ) != 0 );
        GameLog_Recordf( "MissionStage",
            "Stage vehicle character '%s' resolves to player "
            "(stageModel='%s' playerModel='%s' savedModel='%s' split=%d)",
            charName,
            stageModel != NULL ? stageModel : "(null)",
            playerModel != NULL ? playerModel : "(null)",
            s_SavedPlayerModel,
            ( stageSwap || activeSwap ) ? 1 : 0 );
        if ( stageSwap || activeSwap )
        {
            ch = NULL;
            if ( create )
            {
                const char* npcModel = s_SavedPlayerModel[0] != '\0'
                    ? s_SavedPlayerModel : charName;
                ch = GetCharacterManager()->AddCharacter(
                    CharacterManager::NPC, npcName, npcModel, "npd", NULL );
                GameLog_Recordf( "MissionStage",
                    "Stage vehicle character '%s' is separate NPC '%s' model '%s' (player model '%s')",
                    charName, npcName, npcModel,
                    playerModel != NULL ? playerModel : "(null)" );
            }
        }
    }
    else if ( ch == NULL && create )
    {
        ch = GetCharacterManager()->AddCharacter(
            CharacterManager::NPC, charName, charName, "npd", NULL );
    }
    return ch;
}

// Seat one scripted passenger.  Returns the seated character or NULL.
// Logical names only: Character::GetName() is "NO_NAME_TEXT" in
// release builds, so registering that made mission cleanup find
// nothing and a split passenger survived into the next attempt.
static Character* SeatStageVehicleCharacter( const char* vehicleName,
                                             const char* charName,
                                             const char* joint,
                                             float rotation,
                                             const char* stageModel,
                                             bool forceReseat )
{
    bool isCurrent = ( strcmp( vehicleName, "current" ) == 0 );
    Vehicle* vehicle = isCurrent ?
        GetGameplayManager()->GetCurrentVehicle() :
        GetGameplayManager()->GetMissionVehicleByName( vehicleName );
    if ( vehicle == NULL && !isCurrent )
    {
        vehicle = GetVehicleCentral()->GetVehicleByName( vehicleName );
    }
    if ( vehicle == NULL )
    {
        GameLog_Recordf( "MissionStage",
            "Stage vehicle character '%s' vehicle '%s' NOT FOUND, not seated",
            charName, vehicleName );
        return NULL;
    }
    rmt::Vector seatPos;
    if ( !vehicle->GetJointLocation( joint, seatPos ) )
    {
        // "current" with a joint the current vehicle does not have,
        // but the player's own car does: the script is seating
        // passengers in the player's car while a scripted stage
        // vehicle (truck/motorbike) is still marked current.
        // Restore the player's car as current and seat there,
        // instead of dropping every passenger for the rest of the
        // mission.  A joint missing everywhere keeps ASF semantics.
        if ( isCurrent )
        {
            Vehicle* own = PlayerSlotVehicle( vehicle );
            rmt::Vector ownSeat;
            if ( own != NULL && own->GetJointLocation( joint, ownSeat ) )
            {
                GameLog_Recordf( "MissionStage",
                    "Stage vehicle character '%s' joint '%s' missing on current '%s', restored player car '%s' as current",
                    charName, joint, vehicle->mName, own->mName );
                vehicle = own;
                seatPos = ownSeat;
                GetGameplayManager()->SetCurrentVehicle( own );
            }
        }
        if ( !vehicle->GetJointLocation( joint, seatPos ) )
        {
            // ASF: a missing joint means the character is not
            // added to the car at all.
            GameLog_Recordf( "MissionStage",
                "Stage vehicle character '%s' joint '%s' NOT FOUND on '%s', not seated",
                charName, joint, vehicleName );
            return NULL;
        }
    }
    Character* ch = ResolveStageVehicleCharacter( charName, true, stageModel );
    if ( ch == NULL )
    {
        return NULL;
    }
    bool alreadySeated = ch->IsInCar() &&
        ch->GetTargetVehicle() == vehicle &&
        ch->GetStateManager()->GetState() == CharacterAi::INCAR &&
        strcmp( ch->GetVehicleSeatJoint(), joint ) == 0;
    if ( alreadySeated && !forceReseat )
    {
        // Persisting passenger still correctly seated: only re-assert
        // the lifecycle protections below.
        ch->AddToWorldScene();
        if ( ch->IsNPC() )
        {
            GetCharacterManager()->SetGarbage( ch, false );
            ch->mbAllowUnload = false;
        }
        return ch;
    }
    if ( ch->IsNPC() )
    {
        static_cast<NPCController*>( ch->GetController() )->TransitToState( NPCController::NONE );
        // A seated passenger is mission state, not ambient clutter:
        // objective Finalize marks its NPCs garbage and the distance
        // unload swaps far models for the dummy, either of which made
        // passengers vanish while following the van.
        GetCharacterManager()->SetGarbage( ch, false );
        ch->mbAllowUnload = false;
    }
    bool hadDriver = vehicle->HasDriver();
    bool tempPhantom = ( isCurrent && !hadDriver );
    if ( tempPhantom )
    {
        vehicle->SetPhantomDriver( true );
    }
    ch->SetVehicleSeat( joint, rotation );
    ch->SetTargetVehicle( vehicle );
    ch->AddToWorldScene();
    if ( ch->GetStateManager()->GetState() == CharacterAi::INCAR )
    {
        // Already in-car (retry/reset, or the objective
        // relocated the NPC): SetState would be a no-op
        // and keep the old seat, so re-enter InCar.
        ch->GetStateManager()->ResetState();
    }
    else
    {
        ch->GetStateManager()->SetState<CharacterAi::InCar>();
    }
    GameLog_Recordf( "MissionStage",
        "Stage vehicle character '%s' seated in '%s' joint '%s' rotation %.0f seat (%.2f,%.2f,%.2f) isPlayer=%d",
        charName, vehicleName, joint, rotation,
        seatPos.x, seatPos.y, seatPos.z,
        ch == GetCharacterManager()->GetCharacter( 0 ) ? 1 : 0 );
    if ( tempPhantom )
    {
        vehicle->SetPhantomDriver( false );
    }
    // A jointed stage-vehicle character is a passenger (default joint
    // "pl", sidecar joints "wl"/"hl", ...), never the driver.  The
    // old code promoted the first seated passenger to driver of a
    // named vehicle, so Homer became driver of the motorbike while
    // the player was reseated in the previous current car and the
    // bike never appeared as the player vehicle.
    (void)hadDriver;
    return ch;
}

void MissionStage::ApplyStageVehicleCharacters()
{
    Mission* currMission = GetGameplayManager() ? GetGameplayManager()->GetCurrentMission() : NULL;
    int stageIndex = currMission ? currMission->GetCurrentStageIndex() : -1;
    for ( int i = 0; i < mNumStageVehicleChars; ++i )
    {
        StageVehicleCharInfo& info = mStageVehicleChars[i];
        if ( info.remove )
        {
            Character* ch = ResolveStageVehicleCharacter( info.charName, false,
                                                          mStageCharacterModel );
            if ( ch != NULL &&
                 ch != GetCharacterManager()->GetCharacter( 0 ) )
            {
                Vehicle* vehicle = ch->GetTargetVehicle();
                if ( vehicle != NULL && vehicle->GetDriver() == ch )
                {
                    vehicle->SetDriver( NULL );
                }
                ch->ClearVehicleSeat();
                ch->SetTargetVehicle( NULL );
                ch->mbAllowUnload = true;
                if ( !ch->IsAmbient() )
                {
                    GetCharacterManager()->RemoveCharacter( ch );
                }
            }
            GameLog_Recordf( "MissionStage",
                "Stage vehicle character '%s' removed found=%d",
                info.charName, ch != NULL ? 1 : 0 );
            if ( currMission != NULL )
            {
                char splitName[ 64 ];
                snprintf( splitName, sizeof( splitName ), "%s_stageveh",
                          info.charName );
                currMission->UnregisterStageVehicleCharacter( info.charName );
                currMission->UnregisterStageVehicleCharacter( splitName );
                currMission->UnregisterActiveStageVehicleCharacter( info.charName );
            }
        }
        else
        {
            Character* ch = SeatStageVehicleCharacter(
                info.vehicleName, info.charName, info.joint, info.rotation,
                mStageCharacterModel, true );
            if ( currMission != NULL && ch != NULL && ch->IsNPC() )
            {
                // Register logical names: the scripted name and, for a
                // split passenger, "<name>_stageveh".  Never GetName()
                // ("NO_NAME_TEXT" in release) and never the player.
                char splitName[ 64 ];
                snprintf( splitName, sizeof( splitName ), "%s_stageveh",
                          info.charName );
                currMission->RegisterStageVehicleCharacter( splitName );
                if ( GetCharacterManager()->GetCharacterByName( info.charName ) == ch )
                {
                    currMission->RegisterStageVehicleCharacter( info.charName );
                }
                currMission->RegisterActiveStageVehicleCharacter(
                    info.vehicleName, info.charName, info.joint,
                    info.rotation, stageIndex );
            }
        }
    }

    // Passengers persist across stages until the script removes them:
    // follow/dialogue/goto stages do not repeat the Add command, and
    // objective Finalize marks the NPC garbage at the stage change.
    // Re-assert every active passenger this stage did not mention, so
    // they ride through the whole mission instead of vanishing and
    // leaving only the driver.  An entry added by a later stage than
    // the current one (jump back / restart to an earlier stage) is
    // dropped and its NPC removed, so a split Homer from the return
    // stage cannot ride along from the mission start.
    if ( currMission != NULL )
    {
        // Copy first: seating/removal mutates the registry.
        Mission::ActiveStageVehicleChar active[ 16 ];
        int numActive = currMission->GetNumActiveStageVehicleCharacters();
        if ( numActive > 16 ) { numActive = 16; }
        for ( int i = 0; i < numActive; ++i )
        {
            active[ i ] = currMission->GetActiveStageVehicleCharacter( i );
        }
        for ( int i = 0; i < numActive; ++i )
        {
            bool mentioned = false;
            for ( int j = 0; j < mNumStageVehicleChars; ++j )
            {
                if ( strcmp( mStageVehicleChars[j].charName,
                             active[i].charName ) == 0 )
                {
                    mentioned = true;
                    break;
                }
            }
            if ( mentioned )
            {
                continue;
            }
            if ( stageIndex >= 0 && active[i].addedStage > stageIndex )
            {
                Character* ch = ResolveStageVehicleCharacter(
                    active[i].charName, false, mStageCharacterModel );
                GameLog_Recordf( "MissionStage",
                    "Stage vehicle character '%s' dropped on jump back "
                    "(added stage %d, current %d) found=%d",
                    active[i].charName, active[i].addedStage, stageIndex,
                    ch != NULL ? 1 : 0 );
                if ( ch != NULL &&
                     ch != GetCharacterManager()->GetCharacter( 0 ) )
                {
                    Vehicle* vehicle = ch->GetTargetVehicle();
                    if ( vehicle != NULL && vehicle->GetDriver() == ch )
                    {
                        vehicle->SetDriver( NULL );
                    }
                    ch->ClearVehicleSeat();
                    ch->SetTargetVehicle( NULL );
                    ch->mbAllowUnload = true;
                    if ( !ch->IsAmbient() )
                    {
                        GetCharacterManager()->RemoveCharacter( ch );
                    }
                }
                char splitName[ 64 ];
                snprintf( splitName, sizeof( splitName ), "%s_stageveh",
                          active[i].charName );
                currMission->UnregisterStageVehicleCharacter( active[i].charName );
                currMission->UnregisterStageVehicleCharacter( splitName );
                currMission->UnregisterActiveStageVehicleCharacter( active[i].charName );
                continue;
            }
            SeatStageVehicleCharacter(
                active[i].vehicleName, active[i].charName, active[i].joint,
                active[i].rotation, mStageCharacterModel, false );
        }
    }

    // A stage that swapped the player model (Wallace taking the
    // wheel) makes the player the driver of the current vehicle:
    // clear any passenger-seat override that a previous attempt or
    // an earlier seating pass left on the player entity and re-enter
    // InCar so the seat is the driver location, never a scripted
    // passenger joint.  Without this the swapped driver stayed in
    // the rear seat with an empty wheel in front of Hank.
    if ( mStageCharacterModel[0] != '\0' &&
         ( mNumStageVehicleChars > 0 ||
           ( currMission != NULL &&
             currMission->GetNumActiveStageVehicleCharacters() > 0 &&
             GetCharacterManager()->GetCharacter( 0 ) != NULL &&
             GetCharacterManager()->GetCharacter( 0 )->IsInCar() ) ) )
    {
        Character* player = GetCharacterManager()->GetCharacter( 0 );
        // The driver belongs in the vehicle the script seated the
        // passengers in.  When that is a named stage vehicle (the
        // final-stage motorbike "motor_v" with sidecars), it is NOT
        // GetCurrentVehicle() yet -- that still points at the car
        // from the previous stage, and reseating there pulled the
        // Wallace player back into the green car while Homer/Hank
        // sat in the unseen motorbike.  Resolve the named vehicle
        // from this stage's (or the still-active) passenger entries
        // and make it the current vehicle; "current" entries keep
        // the previous behaviour (return-to-Wallace stage).
        Vehicle* vehicle = NULL;
        const char* driverVehicleName = "current";
        for ( int i = 0; i < mNumStageVehicleChars && vehicle == NULL; ++i )
        {
            if ( !mStageVehicleChars[i].remove &&
                 strcmp( mStageVehicleChars[i].vehicleName, "current" ) != 0 )
            {
                driverVehicleName = mStageVehicleChars[i].vehicleName;
                vehicle = GetGameplayManager()->GetMissionVehicleByName(
                    driverVehicleName );
                if ( vehicle == NULL )
                {
                    vehicle = GetVehicleCentral()->GetVehicleByName(
                        driverVehicleName );
                }
            }
        }
        if ( vehicle == NULL && currMission != NULL )
        {
            int numActive = currMission->GetNumActiveStageVehicleCharacters();
            for ( int i = 0; i < numActive && vehicle == NULL; ++i )
            {
                const Mission::ActiveStageVehicleChar& active =
                    currMission->GetActiveStageVehicleCharacter( i );
                if ( strcmp( active.vehicleName, "current" ) != 0 )
                {
                    driverVehicleName = active.vehicleName;
                    vehicle = GetGameplayManager()->GetMissionVehicleByName(
                        driverVehicleName );
                    if ( vehicle == NULL )
                    {
                        vehicle = GetVehicleCentral()->GetVehicleByName(
                            driverVehicleName );
                    }
                }
            }
        }
        if ( vehicle == NULL )
        {
            vehicle = GetGameplayManager()->GetCurrentVehicle();
        }
        else if ( vehicle != GetGameplayManager()->GetCurrentVehicle() )
        {
            GameLog_Recordf( "MissionStage",
                "Stage model '%s' driver vehicle '%s' replaces current '%s'",
                mStageCharacterModel, driverVehicleName,
                GetGameplayManager()->GetCurrentVehicle() != NULL ?
                    GetGameplayManager()->GetCurrentVehicle()->mName : "(null)" );
            GetVehicleCentral()->AddVehicleToActiveList( vehicle );
            GetGameplayManager()->ReleaseFromVDU( vehicle->mName, NULL );
            vehicle->SetVehicleCanSustainDamage( true );
            GetGameplayManager()->SetCurrentVehicle( vehicle );
        }
        // Build 186 gamelog: split fired, Homer rear and Hank front
        // seated, but NO reseat line and no Wallace at the wheel --
        // the old gate (IsInCar && target==vehicle) failed silently,
        // leaving the swapped player on the rear passenger joint
        // overlapping Homer.  A model-swap stage with scripted
        // passengers means the player IS the driver: force it
        // unconditionally and log the state that used to gate it.
        GameLog_Recordf( "MissionStage",
            "Stage model '%s' driver reseat check player=%d vehicle=%d inCar=%d targetMatch=%d state=%d",
            mStageCharacterModel, player != NULL ? 1 : 0,
            vehicle != NULL ? 1 : 0,
            ( player != NULL && player->IsInCar() ) ? 1 : 0,
            ( player != NULL && player->GetTargetVehicle() == vehicle ) ? 1 : 0,
            player != NULL ? (int)player->GetStateManager()->GetState() : -1 );
        if ( player != NULL && vehicle != NULL )
        {
            player->ClearVehicleSeat();
            bool wasInCar = player->IsInCar() &&
                            player->GetTargetVehicle() == vehicle;
            if ( !wasInCar )
            {
                // PutCharacterInCar early-outs only when already in
                // this vehicle; here it repairs target/avatar/state.
                GetAvatarManager()->PutCharacterInCar( player, vehicle );
            }
            player->SetTargetVehicle( vehicle );
            player->SetInCar( true );
            player->AddToWorldScene();
            // Clear stale driver pointers to the player on every
            // other active vehicle: each scripted reseat used to
            // leave the previous stage vehicle still naming the
            // player as its driver, and deleting that vehicle on
            // mission finalize/retry removed the player entity.
            {
                Vehicle** vList = NULL;
                int nVehicles = 0;
                GetVehicleCentral()->GetActiveVehicleList( vList, nVehicles );
                for ( int vi = 0; vi < nVehicles; ++vi )
                {
                    if ( vList[ vi ] != NULL && vList[ vi ] != vehicle &&
                         vList[ vi ]->GetDriver() == player )
                    {
                        GameLog_Recordf( "MissionStage",
                            "Cleared stale player driver pointer on vehicle '%s'",
                            vList[ vi ]->mName );
                        vList[ vi ]->SetDriver( NULL );
                    }
                }
            }
            vehicle->SetDriver( player );
            if ( player->GetStateManager()->GetState() == CharacterAi::INCAR )
            {
                player->GetStateManager()->ResetState();
            }
            else
            {
                player->GetStateManager()->SetState<CharacterAi::InCar>();
            }
            rmt::Vector vehPos;
            vehicle->GetPosition( &vehPos );
            GameLog_Recordf( "MissionStage",
                "Stage model '%s' player reseated as driver entity='%s' vehicle='%s' pos=(%.1f,%.1f,%.1f) wasInCar=%d",
                mStageCharacterModel,
                player->GetName() != NULL ? player->GetName() : "(null)",
                vehicle->mName, vehPos.x, vehPos.y, vehPos.z,
                wasInCar ? 1 : 0 );
        }
    }
}

void MissionStage::SetCheckpointVehicleRestart( CarStartLocator* loc )
{
    tRefCounted::Assign( mpCheckpointVehicleRestart, loc );
}

void MissionStage::SetCheckpointPlayerRestart( Locator* loc )
{
    tRefCounted::Assign( mpCheckpointPlayerRestart, loc );
}

void MissionStage::SetCheckpointDynaLoadData( const char* data )
{
    if ( data != NULL )
    {
        strncpy( mCheckpointDynaLoadData, data, sizeof( mCheckpointDynaLoadData ) - 1 );
        mCheckpointDynaLoadData[ sizeof( mCheckpointDynaLoadData ) - 1 ] = '\0';
    }
}

// SetStageCharacterModel is stage-scoped: remember the player's real
// model/anim before the first swap so a later stage without the
// command, mission completion or cancel restores it (Toad skin used
// to stick after cancelling the bonus mission).

void MissionStage::RestoreStageCharacterModel()
{
    if ( s_SavedPlayerModel[0] == '\0' )
    {
        return;
    }
    Character* player = GetCharacterManager()->GetCharacter( 0 );
    if ( player != NULL )
    {
        // SwapData loads the model asynchronously (dummy puppet until
        // ready).  Gating on IsModelLoaded here dropped the restore
        // entirely when the original model had been garbage-collected
        // while the stage skin was active, and the saved name was
        // cleared below, so the Toad skin stuck after cancelling.
        const char* anim = s_SavedPlayerAnim[0] != '\0' ? s_SavedPlayerAnim
            : GetCharacterManager()->GetAnimName( player );
        GameLog_Recordf( "MissionStage", "Restoring player model '%s' (loaded=%d)",
            s_SavedPlayerModel,
            GetCharacterManager()->IsModelLoaded( s_SavedPlayerModel ) ? 1 : 0 );
        GetCharacterManager()->SwapData( player, s_SavedPlayerModel, anim );
    }
    s_SavedPlayerModel[0] = '\0';
    s_SavedPlayerAnim[0] = '\0';
}

void MissionStage::SetStageCharacterModel( const char* model, const char* anim )
{
    if ( model != NULL )
    {
        strncpy( mStageCharacterModel, model, sizeof( mStageCharacterModel ) - 1 );
        mStageCharacterModel[ sizeof( mStageCharacterModel ) - 1 ] = '\0';
    }
    if ( anim != NULL )
    {
        strncpy( mStageCharacterAnim, anim, sizeof( mStageCharacterAnim ) - 1 );
        mStageCharacterAnim[ sizeof( mStageCharacterAnim ) - 1 ] = '\0';
    }
}

void MissionStage::SetStageVehicleReset( const char* vehicleName )
{
    if ( vehicleName != NULL )
    {
        strncpy( mStageVehicleResetName, vehicleName, sizeof( mStageVehicleResetName ) - 1 );
        mStageVehicleResetName[ sizeof( mStageVehicleResetName ) - 1 ] = '\0';
    }
}









        
    
