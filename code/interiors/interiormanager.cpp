//=============================================================================
// Copyright (C) 2002 Radical Entertainment Ltd.  All rights reserved.
//
// File:        interiormanager.cpp
//
// Description: Implementation for the InteriorManager class.
//
// History:     + Created -- Darwin Chau
//
//=============================================================================

//========================================
// System Includes
//========================================
// System
#include <stdlib.h> // for rand()
#include <stdio.h>
#include <string.h>
// Ftech
#include <raddebug.hpp>
#include <choreo/utility.hpp>
#include <p3d/light.hpp>
#include <p3d/matrixstack.hpp>
#include <p3d/view.hpp>
#include <simcommon/simstatearticulated.hpp>

//========================================
// Project Includes
//========================================
#include <interiors/interiormanager.h>

#include <ai/sequencer/actioncontroller.h>
#include <ai/sequencer/action.h>
#include <ai/actionbuttonhandler.h>
#include <camera/supercammanager.h>
#include <console/console.h>
#include <events/eventdata.h>
#include <events/eventmanager.h>
#include <main/game.h>
#include <memory/srrmemory.h>
#include <meta/directionallocator.h>
#include <meta/interiorentrancelocator.h>
#include <meta/triggervolumetracker.h>
#include <presentation/nisplayer.h>
#include <presentation/fmvplayer/fmvplayer.h>
#include <presentation/gui/guisystem.h>
#include <presentation/gui/ingame/guimanageringame.h>
#include <presentation/gui/ingame/guiscreenhud.h>
#include <presentation/gui/ingame/guiscreenletterbox.h>
#include <presentation/presentation.h>
#include <debug/gamelog.h>
#include <render/RenderManager/RenderLayer.h>
#include <render/RenderManager/RenderManager.h>
#include <render/RenderManager/WorldRenderLayer.h>
#include <render/Culling/WorldScene.h>
#include <sound/soundmanager.h>
#include <worldsim/avatar.h>
#include <worldsim/avatarmanager.h>
#include <worldsim/character/character.h>
#include <worldsim/character/charactermanager.h>
#include <worldsim/coins/coinmanager.h>
#include <worldsim/worldphysicsmanager.h>
#include <worldsim/traffic/trafficmanager.h>
#include <meta/locatorevents.h>
#include <meta/eventlocator.h>
#include <meta/spheretriggervolume.h>
#include <meta/triggervolumetracker.h>
#include <cards/cardgallery.h>
#include <mission/charactersheet/charactersheetmanager.h>
#include <mission/missionmanager.h>
#include <mission/gameplaymanager.h>
#include <mission/animatedicon.h>
#include <worldsim/coins/sparkle.h>
//******************************************************************************
//
// Global Data, Local Data, Local Classes
//
//******************************************************************************

// Static pointer to instance of singleton.
InteriorManager* InteriorManager::spInstance = NULL;
rmt::Randomizer InteriorManager::sRandom(0);
bool InteriorManager::sRandomSeeded = false;
unsigned InteriorManager::sPersistGagIndex = 0;
extern bool cGuiManagerInGameActive;

const int PLAYER_ONE = 0;

// wow, what a hack

struct InteriorCentre
{
    tName name;
    rmt::Vector centre;
    int level;          // vanilla modulo class (0,1,2)
    float radius;
    unsigned levelMask; // exact levels from CustomInteriorSupport.ini, 0 = use level
};

static const int MAX_INTERIOR_CENTRES = 32;
static InteriorCentre s_InteriorCentres[MAX_INTERIOR_CENTRES];
static int s_InteriorCentreCount = 0;
static char s_CustomInteriorPath[1024] = "";

extern bool radSdlDriveFindModFile( const char* rawFileName, char* outPath, size_t outSize );

static void ResetInteriorCentres()
{
    struct DefaultCentre { const char* name; float x, y, z; int level; };
    static const DefaultCentre defaults[] = {
        { "SpringfieldElementary", 500, -20, -350, 0 },
        { "KwikEMart",             500, -20, -300, 0 },
        { "SimpsonsHouse",         500, -20, -400, 0 },
        { "dmv",                     0, -20, -200, 1 },
        { "moe1",                   50, -20, -200, 1 },
        { "Android",                 0, -20, -350, 2 },
        { "Observatory",           150, -20, -350, 2 },
        { "bartroom",              500, -20, -450, 0 },
    };
    s_InteriorCentreCount = 8;
    for( int i = 0; i < s_InteriorCentreCount; ++i )
    {
        s_InteriorCentres[i].name.SetText( defaults[i].name );
        s_InteriorCentres[i].centre.Set( defaults[i].x, defaults[i].y, defaults[i].z );
        s_InteriorCentres[i].level = defaults[i].level;
        s_InteriorCentres[i].radius = 24.0f;
        s_InteriorCentres[i].levelMask = 0;
    }
}

// Lucas' Mod Launcher CustomInteriorSupport: [Interior] blocks with
// Name/ShapeType/X/Y/Z/Radius and one Level= line per level the
// interior exists on.  Without these centres ClassifyPoint() cannot
// recognise a custom interior (e.g. LegitimateBusinessClub), so a
// mission reset inside it classified the player as exterior, cleared
// the interior state, and the INTERIOR_EXIT locator at the door was
// ignored -- no exit prompt, trapped inside.
static void LoadCustomInteriorCentres()
{
    char iniPath[1024];
    if( !radSdlDriveFindModFile( "CustomInteriorSupport.ini", iniPath, sizeof( iniPath ) ) )
    {
        if( s_CustomInteriorPath[0] != '\0' )
        {
            s_CustomInteriorPath[0] = '\0';
            ResetInteriorCentres();
        }
        return;
    }
    if( strcmp( s_CustomInteriorPath, iniPath ) == 0 )
    {
        return;
    }
    FILE* fp = fopen( iniPath, "r" );
    if( fp == NULL )
    {
        return;
    }
    ResetInteriorCentres();

    char name[128] = "";
    float x = 0, y = 0, z = 0, radius = 24.0f;
    unsigned levelMask = 0;
    bool inInterior = false, haveName = false;

    // flush lambda via macro-free loop: handled at each new section/EOF
    char line[512];
    for( int pass = 0; pass < 2; ++pass )
    {
        // pass 0 reads lines; pass 1 flushes the last block at EOF
        while( pass == 0 && fgets( line, sizeof( line ), fp ) != NULL )
        {
            char* p = line;
            while( *p == ' ' || *p == '\t' ) ++p;
            if( *p == ';' || *p == '#' || *p == '\0' ) continue;
            if( *p == '[' )
            {
                if( inInterior && haveName ) goto flush_block;
                inInterior = ( strstr( p, "[Interior]" ) != NULL );
                name[0] = '\0'; x = y = z = 0; radius = 24.0f; levelMask = 0; haveName = false;
                continue;
            }
            if( !inInterior ) continue;
            {
                char* eq = strchr( p, '=' );
                if( eq == NULL ) continue;
                *eq = '\0';
                char* value = eq + 1;
                while( *value == ' ' || *value == '\t' ) ++value;
                char* end = value + strlen( value );
                while( end > value && ( end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t' ) ) *--end = '\0';
                if( strcmp( p, "Name" ) == 0 ) { strncpy( name, value, sizeof( name ) - 1 ); name[sizeof(name)-1] = '\0'; haveName = name[0] != '\0'; }
                else if( strcmp( p, "X" ) == 0 ) x = (float)atof( value );
                else if( strcmp( p, "Y" ) == 0 ) y = (float)atof( value );
                else if( strcmp( p, "Z" ) == 0 ) z = (float)atof( value );
                else if( strcmp( p, "Radius" ) == 0 ) radius = (float)atof( value );
                else if( strcmp( p, "Level" ) == 0 )
                {
                    int lvl = atoi( value );
                    if( lvl >= 1 && lvl <= 7 ) levelMask |= ( 1u << ( lvl - 1 ) );
                }
            }
            continue;
        flush_block:
            {
                int idx = -1;
                for( int i = 0; i < s_InteriorCentreCount; ++i )
                {
                    if( s_InteriorCentres[i].name.GetUID() == tEntity::MakeUID( name ) ) { idx = i; break; }
                }
                if( idx < 0 && s_InteriorCentreCount < MAX_INTERIOR_CENTRES )
                {
                    idx = s_InteriorCentreCount++;
                }
                if( idx >= 0 )
                {
                    s_InteriorCentres[idx].name.SetText( name );
                    s_InteriorCentres[idx].centre.Set( x, y, z );
                    s_InteriorCentres[idx].radius = radius > 0 ? radius : 24.0f;
                    s_InteriorCentres[idx].levelMask = levelMask;
                    GameLog_Recordf( "Interior",
                        "CustomInteriorSupport centre '%s' (%.1f, %.1f, %.1f) radius %.1f levels mask 0x%x",
                        name, x, y, z, s_InteriorCentres[idx].radius, levelMask );
                }
                inInterior = ( strstr( p, "[Interior]" ) != NULL );
                name[0] = '\0'; x = y = z = 0; radius = 24.0f; levelMask = 0; haveName = false;
            }
        }
        if( pass == 0 && inInterior && haveName )
        {
            // reuse flush by simulating a section line
            strcpy( line, "[Interior]" );
            // fall through: set p via goto is not possible here, so
            // duplicate the flush for the final block below
            int idx = -1;
            for( int i = 0; i < s_InteriorCentreCount; ++i )
            {
                if( s_InteriorCentres[i].name.GetUID() == tEntity::MakeUID( name ) ) { idx = i; break; }
            }
            if( idx < 0 && s_InteriorCentreCount < MAX_INTERIOR_CENTRES )
            {
                idx = s_InteriorCentreCount++;
            }
            if( idx >= 0 )
            {
                s_InteriorCentres[idx].name.SetText( name );
                s_InteriorCentres[idx].centre.Set( x, y, z );
                s_InteriorCentres[idx].radius = radius > 0 ? radius : 24.0f;
                s_InteriorCentres[idx].levelMask = levelMask;
                GameLog_Recordf( "Interior",
                    "CustomInteriorSupport centre '%s' (%.1f, %.1f, %.1f) radius %.1f levels mask 0x%x",
                    name, x, y, z, s_InteriorCentres[idx].radius, levelMask );
            }
        }
    }
    fclose( fp );
    strncpy( s_CustomInteriorPath, iniPath, sizeof( s_CustomInteriorPath ) - 1 );
    s_CustomInteriorPath[sizeof(s_CustomInteriorPath)-1] = '\0';
}

// another hack
static const int NUM_OPAQUES = 1;
static const char sOpaques[NUM_OPAQUES][16] = {
    "gag_buly.p3d"
};

InteriorManager::GagBinding::GagBinding()
{
    Clear();
}

void InteriorManager::GagBinding::Clear(void)
{
    interiorUID = 0;
    weight = 1;
    random = true;

    gagFileName[0] = 0; 
    cycleMode = DEFAULT_CYCLE_MODE;
    triggered = false;
    action = false;
    retrigger = false;
    useGagLocator = false;
    gagLoc = 0;
    gagPos.Set(0.0f,0.0f,0.0f);
    useTriggerLocator = false;
    triggerLoc = 0;
    triggerPos.Set(0.0f,0.0f,0.0f);
    soundID = 0;
    gagFMVFileName[ 0 ] = 0;
    loopIntro = 0;
    loopOutro = 0;
    cameraShake = false;
    shakeDelay = 0.0f;
    shakeDuration = 0.0f;
    shake.playerID = 0;
    shake.direction.Set(0.0f,1.0f,0.0f);
    shake.looping = false;
    coinDelay = 0.0f;
    coins = 0;
    sparkle = false;
    animBV = false;
    loadDist = 100;
    unloadDist = 150;
    soundLoadDist = 10;
    soundUnloadDist = 20;
    i_S_Movie = 0;
    persistIndex = -1;
    dialogChar1[0] = '\0';
    dialogChar2[0] = '\0';
    acceptDialogID = 0;
    rejectDialogID = 0;
    instructDialogID = 0;
}

class Gag;

class GagDrawable : public DynaPhysDSG
{
    public:
        GagDrawable(Gag* g);

        virtual ~GagDrawable() {    mpDrawstuff->Release(); };

//        void DisplayBoundingBox(tColour colour = tColour(0,255,0));
//        void DisplayBoundingSphere(tColour colour = tColour(0,255,0));

        void GetBoundingBox(rmt::Box3D* box)
        {
            mpDrawstuff->GetBoundingBox(box);
            if(useTranslate)
            {
                box->high += mPosn;
                box->low += mPosn;
            }
        }

        void GetBoundingSphere(rmt::Sphere* sphere)
        {
            mpDrawstuff->GetBoundingSphere(sphere);
            if(useTranslate)
            {
                sphere->centre += mPosn;
            }
//            sphere->radius += 10.0f;
        }

        virtual void Display();
        void SetPosition(bool u, const rmt::Vector& v) 
        { 
            mPosn = v; 
            useTranslate = u; 

            if(useTranslate && mpSimStateObj)
            {
                rmt::Matrix matrix;
                matrix.Identity();
                matrix.FillTranslate(mPosn);
                mpSimStateObj->SetTransform(matrix); 
                if(mPose)
                {
                    mPose->Assign(((tCompositeDrawable*)mpDrawstuff)->GetPose());
                    mPose->GetJoint(0)->SetWorldTranslation(mPose->GetJoint(0)->GetWorldTranslation() + mPosn);
                }
                mpSimStateObj->GetCollisionObject()->SetHasRelocated( true );
                mpSimStateObj->GetCollisionObject()->SetHasMoved( true );
                mpSimStateObj->GetCollisionObject()->Update();
            }
        }

        float sparkleStrength;

        void SimUpdate(float timeins)
        {
            if(mPose)
            {
                mPose->Assign(((tCompositeDrawable*)mpDrawstuff)->GetPose());
                mPose->GetJoint(0)->SetObjectTranslation(mPose->GetJoint(0)->GetObjectTranslation() + mPosn);
                mpSimStateObj->GetCollisionObject()->SetHasMoved(true);
                mpSimStateObj->GetCollisionObject()->Update();
            }
        }

        void ApplyForce( const rmt::Vector& direction, float force )
        {
            // no force
        }

private:
        tDrawable* mpDrawstuff;
        Gag* gag;
        bool useTranslate;
        poser::Pose* mPose;

private:
        //Prevent wasteful constructor creation.
        GagDrawable( const GagDrawable& pGagDrawable );
        GagDrawable& operator=( const GagDrawable& pGagDrawable );
};

class Gag : public ActionButton::ButtonHandler, public AnimationPlayer::LoadDataCallBack, public EventListener, public NISSoundPlaybackCompleteCallback
{
public:
    void Render(void)
    {
        gagPlayer->Render();
    }

    void Load(void)
    {
        char buffy[256];
        sprintf( buffy, "art\\nis\\gags\\%s", binding->gagFileName );
        gagPlayer->LoadData( buffy, this, false, 0 );

        mLoading = true;
    }

        void SoundLoad(void)
    {
        if(binding->soundID != 0)
        {
            SoundManager* sm = GetSoundManager();
            if(sm != NULL)
            {
                sm->LoadNISSound(binding->soundID);
                mSoundLoaded = true;
            }
        }
    }


    void Unload(void)
    {
        if(draw)
        {
            ((WorldRenderLayer*)GetRenderManager()->mpLayer(RenderEnums::LevelSlot))->pWorldScene()->Remove(draw);
        }

        if(mActionHandlerRegistered)
        {
            Character* pCharacter = GetCharacterManager()->GetCharacter(PLAYER_ONE);
            if(pCharacter)
            {
                pCharacter->RemoveActionButtonHandler(this);
            }
            mActionHandlerRegistered = false;
        }

        gagPlayer->Stop();
        gagPlayer->ClearData();
        
        if(trigger)
        {
            GetTriggerVolumeTracker()->RemoveTrigger(trigger);
            trigger->Release();
            trigger = NULL;
        }

        if(locator)
        {
            locator->Release();
            locator = NULL;
        }

        if(draw)
        {
            draw->Release();
            draw = NULL;
        }

        if(collObj)
        {
            collObj->Release();
            collObj = NULL;
        }

        mPendingSafeDetach = false;
        mPendingSafeTriggerRemove = false;
        mLoaded = false;
    }

       void SoundUnload(void)
    {
        if(binding->soundID != 0)
        {
            SoundManager* sm = GetSoundManager();
            if(sm != NULL)
            {
                sm->StopAndDumpNISSound(binding->soundID);
            }
            mSoundLoaded = false;
        }
    }

    // Used when the dialog finishes.
    void HandleEvent(EventEnum id, void* pEventData)
    {
        //Wait for the dialogue system to announce that the dialogue is finished
        //playing. Right now we only listen to one type of event so we don't need
        //to check the id.
        GetInteriorManager()->SetISMovieDialogPlaying( false );
        CGuiScreenLetterBox::ForceOpen();
        gagPlayer->Play();
        GetEventManager()->RemoveListener(this, EVENT_CONVERSATION_DONE);
        TrafficManager::GetInstance()->RemoveCharacterToStopFor(mDialogEventData.char1);
        TrafficManager::GetInstance()->RemoveCharacterToStopFor(mDialogEventData.char2);
        // Display message for the player that they should go to the Aztec theature.
        if(GetCharacterSheetManager()->IsState(1))
        {
            GetGuiSystem()->HandleMessage( GUI_MSG_INGAME_DISPLAY_PROMPT, 10 );
        }
    }

    void NISSoundPlaybackComplete()
    {
        m_isNISSoundComplete = true;
    }

    void Update( unsigned int elapsedTime )
    {
        if(mLoading)
        {
            return;
        }

        rmt::Vector charPos;
        rmt::Vector gagPos = binding->gagPos;
        GetCharacterManager()->GetCharacter(0)->GetPosition(charPos);
        charPos.Sub(gagPos);

        float dist = rmt::Abs(charPos.Magnitude());

        if(mSoundLoaded && (dist > binding->soundUnloadDist))
        {
            SoundUnload();
        }

        if(!mSoundLoaded && (dist < binding->soundLoadDist))
    {
        if(!IsAndroidProblematicGag())
        {
            SoundLoad();
        }
    }

        // only do distance based loading for non interior gags, interior ones are always loaded
        if( binding->interiorUID == static_cast< tUID >( 0 ) )
        {
            if(mLoaded && (dist > binding->unloadDist)) 
            {
                Unload();
            }

            if(!mLoaded && (dist < binding->loadDist)) 
            {
                Load();
            }
        }

        if(draw)
        {
            if(binding->sparkle)
            {
                draw->sparkleStrength = 1.0f - rmt::Clamp((dist - 10.0f) * 0.1f, 0.0f, 1.0f);
            }
            else
            {
                draw->sparkleStrength = 0.0f;
            }
        }

        if(!mLoaded)
        {
            return;
        }

        bool finished = (binding->gagFMVFileName[ 0 ] == 0) ? gagPlayer->IsFinished() : !GetPresentationManager()->GetFMVPlayer()->IsPlaying();
        finished = finished && m_isNISSoundComplete;

          if(finished && playing)
    {
        playing = false;
        GetEventManager()->TriggerEvent(EVENT_GAG_END, (void*)binding);

        if(binding->coinDelay < 0.0f)
        {
            if(draw)
            {
                rmt::Vector pos;
                draw->GetPosition(&pos);
                GetCoinManager()->SpawnInstantCoins(binding->coins, pos);
            }
        }
    }

    if(!playing)
    {
        if(mPendingSafeTriggerRemove && trigger)
        {
            GetTriggerVolumeTracker()->RemoveTrigger(trigger);
            mPendingSafeTriggerRemove = false;
        }

        if(mPendingSafeDetach)
        {
            Character* pCharacter = GetCharacterManager()->GetCharacter(PLAYER_ONE);
            if(pCharacter && mActionHandlerRegistered)
            {
                pCharacter->RemoveActionButtonHandler(this);
                mActionHandlerRegistered = false;
            }
            mPendingSafeDetach = false;
        }
    }

        if(binding->retrigger)
        {
			if(!((binding->i_S_Movie == 1) && (!GetMissionManager()->IsSundayDrive())))
			{
				if(gagPlayer->IsFinished() && m_isNISSoundComplete)
				{
					gagPlayer->Rewind();

					SoundUnload(); // Just to be sure
					SoundLoad();

					GetTriggerVolumeTracker()->AddTrigger(trigger);

					//sparkles remain off once triggered
					//sparkle = true;
				}
			}
        }

        if((mTimeToCameraShake > 0) && ((mTimeToCameraShake - (int)elapsedTime) <= 0)) 
        {
            mTimeToCameraShake = 0;
            GetSuperCamManager()->GetSCC(0)->GetActiveSuperCam()->AllowShake();
            GetEventManager()->TriggerEvent(EVENT_CAMERA_SHAKE, &binding->shake);
        }

        if((mTimeToCameraShakeEnd > 0) && ((mTimeToCameraShakeEnd - (int)elapsedTime) <= 0)) 
        {
            mTimeToCameraShakeEnd = 0;
            GetSuperCamManager()->GetSCC(0)->GetActiveSuperCam()->DisableShake();
        }

        if((mTimeToCoinSpawn > 0) && ((mTimeToCoinSpawn - (int)elapsedTime) <= 0)) 
        {
            mTimeToCoinSpawn = 0;
            rmt::Vector pos;
            draw->GetPosition(&pos);
            GetCoinManager()->SpawnInstantCoins(binding->coins, pos);
        }

        if(mTimeToCameraShake > 0)
        {
            mTimeToCameraShake -= elapsedTime;
        }
        if(mTimeToCameraShakeEnd > 0)
        {
            mTimeToCameraShakeEnd -= elapsedTime;
        }
        if(mTimeToCoinSpawn > 0)
        {
            mTimeToCoinSpawn -= elapsedTime;
        }

        gagPlayer->Update( elapsedTime );

        draw->SimUpdate( static_cast< float >( elapsedTime) );
    }

    InteriorManager::GagBinding* GetBinding(void) { return binding; }

protected:
    void StartIntro(void)
    {
        if(binding->loopIntro != 0)
        {
            gagPlayer->Play();
        }
    }

    DialogEventData mDialogEventData;

    void PlayDialog(radKey32 DialogID)
    {
        rAssert(strlen(binding->dialogChar1) != 0 && strlen(binding->dialogChar1) < DialogueObjective::MAX_CHAR_NAME_LEN);
        rAssert(strlen(binding->dialogChar2) != 0 && strlen(binding->dialogChar2) < DialogueObjective::MAX_CHAR_NAME_LEN);

        //Register with the event system that you are listening for the dialogue end
        //event.
        GetEventManager()->AddListener( this, EVENT_CONVERSATION_DONE );

        //Send the alert to the dialogue system to start playing this bad-ass
        Character* c1 = GetCharacterManager()->GetCharacterByName(binding->dialogChar1);
        tRefCounted::Assign(mDialogEventData.char1, c1);
        TrafficManager::GetInstance()->AddCharacterToStopFor(c1);

        Character* c2 = GetCharacterManager()->GetMissionCharacter(binding->dialogChar2);
        tRefCounted::Assign(mDialogEventData.char2, c2);
        TrafficManager::GetInstance()->AddCharacterToStopFor(c2);

        mDialogEventData.dialogName = DialogID;
        GetEventManager()->TriggerEvent(EVENT_CONVERSATION_INIT, (void*)(&mDialogEventData));
        GetEventManager()->TriggerEvent(EVENT_CONVERSATION_INIT_DIALOG, (void*)(&mDialogEventData));
        GetEventManager()->TriggerEvent( EVENT_CONVERSATION_START, 0);
    }

    void Play(void)
    {
        if(binding == NULL)
        {
            return;
        }

        if(mLoading || !mLoaded || playing)
        {
            return;
        }

        rmt::Box3D box;
        rmt::Vector pos;

        playing = true;
        bool alreadyPlayed = false;

        if(binding->persistIndex != -1)
        {
            alreadyPlayed = GetCharacterSheetManager()->QueryGagViewed(GetGameplayManager()->GetCurrentLevelIndex(), binding->persistIndex);
            if(!alreadyPlayed)
            {
                GetCharacterSheetManager()->AddGagViewed(GetGameplayManager()->GetCurrentLevelIndex(), binding->persistIndex);
                GetEventManager()->TriggerEvent(EVENT_GAG_FOUND);
            }
            else
            {
                binding->coins = 0;
            }
        }

        Avatar* avatar = GetAvatarManager()->GetAvatarForPlayer(0);
        rAssert(avatar != NULL);

        if(avatar != NULL)
        {
            avatar->GetPosition(pos);
            box.Set(pos, pos);
        }
        else
        {
            box.Set(rmt::Vector(0.0f, 0.0f, 0.0f), rmt::Vector(0.0f, 0.0f, 0.0f));
        }

        if((binding->i_S_Movie == 1) && (!GetCharacterSheetManager()->IsState(1)))
        {
            bool haveAllCards = true;
            for(int level = RenderEnums::L1; level < RenderEnums::numLevels; ++level)
            {
                if(GetCardGallery()->IsCardDeckComplete(level) == false)
                {
                    haveAllCards = false;
                    break;
                }
            }

            if(haveAllCards)
            {
                GetCharacterSheetManager()->SetState(1, true);
                GetCharacterSheetManager()->SetFMVUnlocked(RenderEnums::L3);
                GetInteriorManager()->SetISMovieDialogPlaying(true);
                PlayDialog(binding->acceptDialogID);
                binding->retrigger = false;
                binding->triggered = false;
                GetInteriorManager()->CollectionEffect("card_collect", binding->triggerPos);
            }
            else
            {
                if(GetCharacterSheetManager()->IsState(0))
                {
                    GetInteriorManager()->SetISMovieDialogPlaying(true);
                    PlayDialog(binding->rejectDialogID);
                }
                else
                {
                    GetCharacterSheetManager()->SetState(0, true);
                    GetInteriorManager()->SetISMovieDialogPlaying(true);
                    PlayDialog(binding->instructDialogID);
                }
            }
        }
        else if(binding->i_S_Movie == 2)
        {
            if(GetCharacterSheetManager()->QueryFMVUnlocked(RenderEnums::L3))
            {
                GetPresentationManager()->PlayFMV(binding->gagFMVFileName);
            }
            else
            {
                GetInteriorManager()->SetISMovieDialogPlaying(true);
                PlayDialog(binding->rejectDialogID);
            }

            gagPlayer->Play();
        }
        else
        {
            if(!mSoundLoaded && !IsAndroidProblematicGag())
            {
                SoundLoad();
            }

            if(binding->soundID != 0)
            {
                SoundManager* sm = GetSoundManager();
                if(sm != NULL && !IsAndroidProblematicGag())
                {
                    sm->PlayNISSound(binding->soundID, &box, this);
                    m_isNISSoundComplete = false;
                }
                else
                {
                    m_isNISSoundComplete = true;
                }
            }
            else
            {
                m_isNISSoundComplete = true;
            }

            if(binding->loopIntro != 0)
            {
                gagPlayer->DoneIntro();
            }
            else
            {
                gagPlayer->Play();
            }

            if(binding->gagFMVFileName[0] != 0)
            {
                GetPresentationManager()->PlayFMV(binding->gagFMVFileName, NULL, true, false, false);
            }
        }

        if(trigger)
        {
            if(IsAndroidProblematicGag())
            {
                mPendingSafeTriggerRemove = true;
            }
            else
            {
                GetTriggerVolumeTracker()->RemoveTrigger(trigger);
            }
        }

        if(binding->cameraShake)
        {
            mTimeToCameraShake = (binding->shakeDelay == 0.0f) ? 1 : int(binding->shakeDelay * 1000.0f);
            mTimeToCameraShakeEnd = (binding->shakeDuration == 0.0f) ? 0 : int((binding->shakeDelay + binding->shakeDuration) * 1000.0f);
        }

        if(binding->coins && (binding->coinDelay >= 0.0f) && !alreadyPlayed)
        {
            mTimeToCoinSpawn = (binding->coinDelay == 0.0f) ? 1 : int(binding->coinDelay * 1000.0f);
        }

        GetEventManager()->TriggerEvent(EVENT_GAG_START, (void*)binding);
        sparkle = false;
    }

public:
        Gag(InteriorManager::GagBinding* b)
        : binding(NULL), 
          locator(NULL), 
          trigger(NULL),
          draw(NULL),
          gagPlayer(NULL),
          collObj(NULL),
          mLoaded(false),
          mLoading(false),
          mTimeToCameraShake(0),
          mTimeToCameraShakeEnd(0),
          mTimeToCoinSpawn(0),
          sparkle(false),
          mSoundLoaded(false),
          playing(false),
          m_isNISSoundComplete(true),
          mActionHandlerRegistered(false),
          mPendingSafeDetach(false),
          mPendingSafeTriggerRemove(false)
    {
        binding = b; 

        gagPlayer = new NISPlayer;
        gagPlayer->SetNameData( "GagController", NULL, "GagScene" );
        gagPlayer->SetPlayAfterLoad( false );
        gagPlayer->SetCycleMode( binding->cycleMode );
        gagPlayer->SetShowAlways( true );
        gagPlayer->SetIntroLoop(binding->loopIntro);
        gagPlayer->SetOutroLoop(binding->loopOutro);

        if(binding->interiorUID != static_cast< tUID >( 0 ) )
        {
            Load();
        }
    }

    ~Gag()
    {
        Unload();
        SoundUnload();
        delete gagPlayer;
    }

    bool IsLoaded(void)
    {
        return mLoaded;
    }

    void OnLoadDataComplete(void)
    {
        bool oldOnly = p3d::inventory->GetCurrentSectionOnly();
        p3d::inventory->PushSection();

        char buffy[256];
        sprintf( buffy, "art\\nis\\gags\\%s", binding->gagFileName );
        p3d::inventory->SelectSection(buffy);
        p3d::inventory->SetCurrentSectionOnly(true);
        mLoaded = true;
        mLoading = false;

        collObj = p3d::find<sim::CollisionObject>("GagScene");
        if(collObj)
        {
            collObj->AddRef();
        }

        p3d::inventory->SetCurrentSectionOnly(false);
        // Add gag animation to renderer
        //
        HeapMgr()->PushHeap(GMA_LEVEL_OTHER);
        draw = new GagDrawable(this);
        draw->AddRef();


        if(binding->triggered)
        {
			if(!((binding->i_S_Movie == 1) && 
                 ((!GetMissionManager()->IsSundayDrive()) || 
                 (GetCharacterSheetManager()->QueryFMVUnlocked(RenderEnums::L3)))))
			{
				if(binding->useTriggerLocator)
				{
					Locator* l = p3d::find<Locator>(binding->triggerLoc);
					//rAssert(l); //get's fixed up later
					if(l)
					{
						l->GetLocation(&binding->triggerPos);
					}
				}

				locator = new EventLocator;
				locator->SetEventType( LocatorEvent::GAG );
                locator->SetUserData( this );

				trigger = new SphereTriggerVolume(binding->triggerPos, binding->triggerRadius);
				trigger->SetLocator(locator);
                locator->SetNumTriggers( 1, HeapMgr()->GetCurrentHeap() );
                locator->AddTriggerVolume( trigger );

				GetTriggerVolumeTracker()->AddTrigger(trigger);

				locator->AddRef();
				trigger->AddRef();

				StartIntro();
			}
        }
        else
        {
            SoundLoad();
            Play();
        }

        rmt::Vector gagPos = binding->gagPos;
        if(binding->useGagLocator)
        {
            Locator* l = p3d::find<Locator>(binding->gagLoc);
            //rAssert(l); //apparently *something* else positions this properly later
            if(l)
            {
                l->GetLocation(&gagPos);
                binding->gagPos = gagPos;
            }
        }

        if(gagPos == rmt::Vector(0.0f,0.0f,0.0f))
        {
            rmt::Box3D box;
            draw->GetBoundingBox(&box);
            rmt::Vector c = box.high + box.low;
            c /= 2;
            draw->SetPosition(false, c);
        }
        else
        {
            draw->SetPosition(true, gagPos);
        }

        ((WorldRenderLayer*)GetRenderManager()->mpLayer(RenderEnums::LevelSlot))->pWorldScene()->Add(draw);

        p3d::inventory->PopSection();
        p3d::inventory->SetCurrentSectionOnly(oldOnly);
        HeapMgr()->PopHeap( GMA_LEVEL_OTHER );
        
        bool alreadyPlayed = false;
        if(binding->persistIndex != -1)
        {
            alreadyPlayed = GetCharacterSheetManager()->QueryGagViewed(GetGameplayManager()->GetCurrentLevelIndex(), binding->persistIndex);
        }
        if(alreadyPlayed)
        {
            sparkle = false;
        }
        else
        {
            sparkle = true;
        }
    }


        void Trigger(EventLocator* loc)
    {
        if(binding == NULL || loc == NULL)
        {
            return;
        }

        if(((binding->gagFMVFileName[0] != 0) ||  (binding->i_S_Movie != 0)))
        {
            if(!GetGameplayManager()->GetCurrentMission()->IsSundayDrive())
            {
                return;
            }
        }

        if(binding->action)
        {
            Character* pCharacter = GetCharacterManager()->GetCharacter(PLAYER_ONE);
            if(pCharacter == NULL)
            {
                return;
            }

            if(loc->GetPlayerEntered())
            {
                if(binding->triggered)
                {
                    GetEventManager()->TriggerEvent(EVENT_INTERACTIVE_GAG);
                }

                Enter(pCharacter);

                if(!mActionHandlerRegistered)
                {
                    pCharacter->AddActionButtonHandler(this);
                    mActionHandlerRegistered = true;
                }
            }
            else
            {
                Exit(pCharacter);

                if(IsAndroidProblematicGag() && playing)
                {
                    mPendingSafeDetach = true;
                }
                else if(mActionHandlerRegistered)
                {
                    pCharacter->RemoveActionButtonHandler(this);
                    mActionHandlerRegistered = false;
                }
            }
        }
        else
        {
            if(loc->GetPlayerEntered())
            {
                Play();
            }
        }
    }
protected:
    friend class GagDrawable;

  bool IsAndroidProblematicGag() const
{
#if defined(RAD_ANDROID) && defined(PAL)
    return (binding != NULL) && (strcmp(binding->gagFileName, "gag_will.p3d") == 0);
#else
    return false;
#endif
}

    InteriorManager::GagBinding* binding;
    EventLocator* locator;
    SphereTriggerVolume* trigger;
    GagDrawable* draw;
    NISPlayer* gagPlayer;
    sim::CollisionObject* collObj;
    bool mLoaded;
    bool mLoading;
    int mTimeToCameraShake;
    int mTimeToCameraShakeEnd;
    int mTimeToCoinSpawn;
    bool sparkle;
    bool mSoundLoaded;
    bool playing;
    bool m_isNISSoundComplete;
    bool mActionHandlerRegistered;
    bool mPendingSafeDetach;
    bool mPendingSafeTriggerRemove;

    virtual bool OnButtonPressed( Character* pCharacter, Sequencer* pSeq )
    {
        if(mLoading || !mLoaded || playing)
        {
            return true;
        }

        Play();
        return true;
    }
};

GagDrawable::GagDrawable(Gag* g) : gag(g), mPose(NULL)
{
    mPosn.Set(0.0f, 0.0f, 0.0f);
    mpDrawstuff = gag->gagPlayer->GetDrawable(); 
    mpDrawstuff->AddRef();
    mTranslucent = true;

    // I need to go take a shower after this
    for(int i = 0; i < NUM_OPAQUES; i++)
    {
        if(strcmp(sOpaques[i], gag->binding->gagFileName) == 0)
        {
            mTranslucent = false;
        }
    }

    useTranslate = false;
    sparkleStrength = 0.0f;

    if(g->collObj)
    {
        tCompositeDrawable* cd = dynamic_cast<tCompositeDrawable*>(mpDrawstuff);
        if(cd && gag->binding->animBV)
        {
            mPose = new poser::Pose(cd->GetPose());
            SetSimState(sim::SimStateArticulated::CreateSimStateArticulated(mPose, g->collObj, NULL));
	        mpSimStateObj->SetControl(sim::simAICtrl);
            mpSimStateObj->GetCollisionObject()->SetIsStatic(false);
        }
        else
        {
            SetSimState(sim::SimState::CreateStaticSimState(g->collObj));
            mpSimStateObj->GetCollisionObject()->SetIsStatic(false);
        }
    }
}

void GagDrawable::Display()
{
    if((gag->binding->i_S_Movie == 1) && (GetCharacterSheetManager()->QueryFMVUnlocked(RenderEnums::L3)))
    {
        return;
    }
    if(useTranslate)
    {
        p3d::stack->Push();
        p3d::stack->Translate(mPosn);
    }

    gag->Render();

    if(useTranslate)
    {
        p3d::stack->Pop();
    }

    if((sparkleStrength > 0.0f) && gag->sparkle)
    {
        float size = gag->binding->interiorUID == static_cast< tUID >( 0 ) ? 1.0f : 0.5f;
        GetSparkleManager()->AddGagSparkle( gag->binding->triggerPos, size, sparkleStrength, reinterpret_cast< uintptr_t >( this ) );
    }
}

class InteriorExit : public ActionButton::ButtonHandler
{
public:
    virtual bool OnButtonPressed( Character* pCharacter, Sequencer* pSeq )
    {
        if( cGuiManagerInGameActive && !GetGuiSystem()->GetInGameManager()->IsEnteringPauseMenu() )
        {
            GetEventManager()->TriggerEvent( EVENT_EXIT_INTERIOR_START );
        }
        return true;
    }
};

//******************************************************************************
//
// Public Member Functions
//
//******************************************************************************

//==============================================================================
// InteriorManager::CreateInstance
//==============================================================================
//
// Description: Creates the InteriorManager.
//
// Parameters:	None.
//
// Return:      Pointer to the InteriorManager.
//
// Constraints: This is a singleton so only one instance is allowed.
//
//==============================================================================
InteriorManager* InteriorManager::CreateInstance()
{
    ResetInteriorCentres();

    MEMTRACK_PUSH_GROUP( "InteriorManager" );
        
    rAssert( spInstance == NULL );

    spInstance = new InteriorManager;
    rAssert( spInstance );

    MEMTRACK_POP_GROUP("InteriorManager");
    
    return spInstance;
}

const tName& InteriorManager::ClassifyPoint(const rmt::Vector& point)
{
    static tName none((tUID)0);

    LoadCustomInteriorCentres();

    int level = (int)GetGameplayManager()->GetCurrentLevelIndex();
    for(int i = 0; i < s_InteriorCentreCount; i++)
    {
        bool levelOk = s_InteriorCentres[i].levelMask != 0
            ? ( ( s_InteriorCentres[i].levelMask & ( 1u << level ) ) != 0 )
            : ( ( level % 3 ) == s_InteriorCentres[i].level );
        if(levelOk)
        {
            rmt::Vector dist = point - s_InteriorCentres[i].centre;
            if(dist.Magnitude() < s_InteriorCentres[i].radius)
            {
                return s_InteriorCentres[i].name;
            }
        }
    }

    return none;
}

//==============================================================================
// InteriorManager::GetInstance
//==============================================================================
//
// Description: - Access point for the InteriorManager singleton.  
//
// Parameters:	None.
//
// Return:      Pointer to the InteriorManager.
//
// Constraints: This is a singleton so only one instance is allowed.
//
//==============================================================================
InteriorManager* InteriorManager::GetInstance()
{
    rAssert( spInstance != NULL );
    
    return spInstance;
}


//==============================================================================
// InteriorManager::DestroyInstance
//==============================================================================
//
// Description: Destroy the InteriorManager.
//
// Parameters:	None.
//
// Return:      None.
//
//==============================================================================
void InteriorManager::DestroyInstance()
{
    rAssert( spInstance != NULL );

    delete( GMA_PERSISTENT, spInstance );
    spInstance = NULL;
}


//==============================================================================
// InteriorManager::OnBootupStart
//==============================================================================
//
// Description: 
//
// Parameters:  None.
//
// Return:      None.
//
//==============================================================================
void InteriorManager::OnBootupStart()
{
    GetEventManager()->AddListener( this, EVENT_INTERIOR_LOAD_START );
    GetEventManager()->AddListener( this, EVENT_INTERIOR_LOADED );
    GetEventManager()->AddListener( this, EVENT_INTERIOR_DUMPED );
    GetEventManager()->AddListener( this, EVENT_ENTER_INTERIOR_START );
    GetEventManager()->AddListener( this, EVENT_EXIT_INTERIOR_START );
    GetEventManager()->AddListener( this, EVENT_ENTER_INTERIOR_TRANSITION_START );
    GetEventManager()->AddListener( this, EVENT_ENTER_INTERIOR_TRANSITION_END );
    GetEventManager()->AddListener( this, static_cast<EventEnum>(EVENT_LOCATOR + LocatorEvent::INTERIOR_EXIT) );
    GetEventManager()->AddListener( this, static_cast<EventEnum>(EVENT_LOCATOR + LocatorEvent::GAG) );
    GetEventManager()->AddListener( this, EVENT_GUI_IRIS_WIPE_CLOSED );
    GetEventManager()->AddListener( this, EVENT_GUI_IRIS_WIPE_OPEN );
    GetEventManager()->AddListener( this, EVENT_CHARACTER_POS_RESET );
    
    GetConsole()->AddFunction( "ClearGagBindings", 
                               InteriorManager::ConsoleClearGagBindings,
                               "ClearGagBindings();",
                               0, 0 );

    GetConsole()->AddFunction( "AddGagBinding", 
                               InteriorManager::ConsoleAddGagBinding, 
                               "AddGagBinding(InteriorName, GagFileName, CycleMode, Weight, SoundResourceName);",
                               5, 5 );

    GetConsole()->AddFunction( "GagBegin", 
                               InteriorManager::ConsoleGagBegin, 
                               ",",
                               1, 1 );

    GetConsole()->AddFunction( "GagSetInterior", 
                               InteriorManager::ConsoleGagSetInterior, 
                               ",",
                               1, 1 );

    GetConsole()->AddFunction( "GagSetCycle", 
                               InteriorManager::ConsoleGagSetCycle, 
                               ",",
                               1, 1 );

    GetConsole()->AddFunction( "GagSetWeight", 
                               InteriorManager::ConsoleGagSetWeight, 
                               ",",
                               1, 1 );

    GetConsole()->AddFunction( "GagSetSound", 
                               InteriorManager::ConsoleGagSetSound, 
                               ",",
                               1, 1 );

    GetConsole()->AddFunction( "GagSetTrigger", 
                               InteriorManager::ConsoleGagSetTrigger, 
                               ",",
                               3, 5 );

    GetConsole()->AddFunction( "GagPlayFMV", InteriorManager::ConsoleGagPlayFMV,
                               "Play FMV specified by file name", 1, 1 );

    GetConsole()->AddFunction( "GagSetPosition", 
                               InteriorManager::ConsoleGagSetPosition, 
                               ",",
                               1, 3 );

    GetConsole()->AddFunction( "GagSetRandom", 
                               InteriorManager::ConsoleGagSetRandom, 
                               ",",
                               1, 1 );

    GetConsole()->AddFunction( "GagSetIntro", 
                               InteriorManager::ConsoleGagSetIntro, 
                               ",",
                               1, 1 );

    GetConsole()->AddFunction( "GagSetOutro", 
                               InteriorManager::ConsoleGagSetOutro, 
                               ",",
                               1, 1 );

    GetConsole()->AddFunction( "GagSetCameraShake", 
                               InteriorManager::ConsoleGagSetCameraShake, 
                               ",",
                               2, 3 );

    GetConsole()->AddFunction( "GagSetCoins", 
                               InteriorManager::ConsoleGagSetCoins, 
                               ",",
                               1, 2 );

    GetConsole()->AddFunction( "GagSetSparkle", 
                               InteriorManager::ConsoleGagSetSparkle, 
                               ",",
                               1, 1 );

    GetConsole()->AddFunction( "GagSetAnimCollision", 
                               InteriorManager::ConsoleGagSetAnimCollision, 
                               ",",
                               1, 1 );

    GetConsole()->AddFunction( "GagEnd", 
                               InteriorManager::ConsoleGagEnd, 
                               ",",
                               0, 0 );

    GetConsole()->AddFunction( "GagSetLoadDistances",
                               InteriorManager::ConsoleGagSetLoadDistances,
                               ",",
                               2, 2 );

    GetConsole()->AddFunction( "GagSetSoundLoadDistances",
                               InteriorManager::ConsoleGagSetSoundLoadDistances,
                               ",",
                               2, 2 );

    GetConsole()->AddFunction( "GagSetPersist",
                               InteriorManager::ConsoleGagSetPersist,
                               ",",
                               1, 1 );
    GetConsole()->AddFunction( "GagCheckCollCards",
                               InteriorManager::ConsoleGagCheckCollCards,
                               ",",
                               5, 5);
    GetConsole()->AddFunction( "GagCheckMovie",
                               InteriorManager::ConsoleGagCheckMovie,
                               ",",
                               4, 4);
}


//==============================================================================
// InteriorManager::OnMissionRestart
//==============================================================================
//
// Description: 
//
// Parameters:  
//
// Return:      
//
//==============================================================================
void InteriorManager::OnMissionRestart()
{
}


//==============================================================================
// InteriorManager::OnGameplayStart
//==============================================================================
//
// Description: 
//
// Parameters:  
//
// Return:      
//
//==============================================================================
void InteriorManager::OnGameplayStart()
{
    if(!mLoadedGags)
    {
        mEntryRequested = false;
        LoadGagNIS(0);
    }
    mCollectionEffect = new AnimatedIcon();
    rAssert(mCollectionEffect);
}


//==============================================================================
// InteriorManager::OnGameplayEnd
//==============================================================================
//
// Description: 
//
// Parameters:  
//
// Return:      
//
//==============================================================================
void InteriorManager::OnGameplayEnd()
{
    ClearGags();
    this->ClearGagBindings();

    SwitchToExterior();
    delete mCollectionEffect;
    mCollectionEffect = 0;
}

//=============================================================================
// InteriorManager::UnloadGagSounds
//=============================================================================
// Description: We need to do this before movies get played (i.e. Larry the
//              Looter)
//
// Parameters:  None
//
// Return:      void 
//
//=============================================================================
void InteriorManager::UnloadGagSounds()
{
    int i;

    for( i = 0; i < mGagCount; i++ )
    {
        gags[i]->SoundUnload();
    }
}

void InteriorManager::Enter(InteriorEntranceLocator* entry, Character* pCharacter, Sequencer* pSeq)
{
    //
    // Once this sequence starts, we're on autopilot until the character
    // appears and hits his cue in the interior so disable controller input.
    //
    pCharacter->GetController()->SetActive( false );
    GameLog_Recordf( "Control",
        "Interior entry: player controller disabled until iris wipe open" );

    rmt::Matrix transform = entry->GetTransform();
    rmt::Vector standPosition;
    entry->GetLocation( &standPosition ) ;

    Action* pAction = 0;

    // trigger the event.
    //
    pSeq->BeginSequence();
    pAction = new TriggerEventAction( EVENT_ENTER_INTERIOR_START, (void*)&mLoadedInteriorUID );
    pSeq->AddAction( pAction );
    pAction = new TriggerEventAction( EVENT_ENTER_INTERIOR_TRANSITION_START, (void*)&mLoadedInteriorUID );
    pSeq->AddAction( pAction );
    pSeq->EndSequence( );

    // Walk to entry point
    /*
    pSeq->BeginSequence();

    pAction = new Arrive( pCharacter, standPosition );
    pSeq->AddAction( pAction );
    pAction = pCharacter->GetWalkerLocomotionAction();
    pSeq->AddAction( pAction );
    pSeq->EndSequence();
    */

    // Orient
    rmt::Vector direction = transform.Row( 2 );
    direction.y = 0.0f;
    // If direction != 0, 0, 0, then rotate us to align with direction.
    //
    if ( direction.NormalizeSafe( ) )
    {
        pSeq->BeginSequence();
        pAction = new Orient( pCharacter, direction );
        pSeq->AddAction( pAction );
        // SlaveLoco
        //
        pAction = 0;

        pAction = pCharacter->GetWalkerLocomotionAction();
	    
	    pSeq->AddAction( pAction );
        pSeq->EndSequence( );
    }

/*   
    // Move character.
    //
    pSeq->BeginSequence();
    pAction = new Position( pCharacter, standPosition, 0.1f );
    pSeq->AddAction( pAction );
    pSeq->EndSequence( );
*/

}

//==============================================================================
// InteriorManager::Update
//==============================================================================
//
// Description: 
//
// Parameters:  
//
// Return:      
//
//==============================================================================
void InteriorManager::Update( unsigned int elapsedTime )
{
    for(int i = 0; i < mGagCount; i++)
    {
        if(gags[i])
        {
            gags[i]->Update(elapsedTime);
        }
    }

    if(mInteriorAnimations)
    {
        mInteriorAnimations->Advance((float)elapsedTime);
    }

    AttemptEntry();

    // Round 66: for a few seconds after the entry teleport, if
    // the player ends up far from the entry point while still
    // flagged inside a loaded interior, something restored the
    // exterior position (conversation-done restore, stale loco
    // root on Thaw).  Put the player back at the entry and cut
    // the camera.  The window is short so legitimately walking
    // deep into a large mod interior is never fought.
    // Round 69: the re-assert also stays armed past the window
    // for the specific signature of an exterior restore: far
    // from the entry AND back near the exterior exit point
    // while still INSIDE.  Walking deep into a large interior
    // never matches that, and a legitimate exit runs in EXIT
    // state, which the guard below excludes.  Without this,
    // a restore repeating every 2 s (exterior death volume,
    // round 69) stranded the player in the limbo as soon as
    // the 5 s window expired.
    if( mIn && mInteriorLoaded && mState == INSIDE && !mEntryRequested )
    {
        if( mEntryAssertMs > 0 )
        {
            mEntryAssertMs = ( elapsedTime >= mEntryAssertMs ) ? 0 : mEntryAssertMs - elapsedTime;
        }
        // Round 67: never fight the entry transition itself.
        // In build 163 this guard ran while the iris was still
        // closed and RelocateAndReset() cleared the action
        // controller every frame, deleting the queued
        // Delay+TriggerEvent sequence that opens the iris
        // (299 snap logs in 5 s, Loading blinking, course
        // never opened), and ResetDynaloadZones() restarted
        // streaming each frame.  Only re-assert once INSIDE.
        if( mIn && mInteriorLoaded && mState == INSIDE && !mEntryRequested )
        {
            Character* pCharacter = GetCharacterManager()->GetCharacter( PLAYER_ONE );
            if( pCharacter )
            {
                rmt::Vector pos;
                pCharacter->GetPosition( pos );
                rmt::Vector delta;
                delta.Sub( pos, mEntryPos );
                rmt::Vector exitDelta;
                exitDelta.Sub( pos, mExitPos );
                bool farFromEntry = delta.MagnitudeSqr() > 50.0f * 50.0f;
                bool nearExteriorExit = exitDelta.MagnitudeSqr() < 10.0f * 10.0f;
                if( farFromEntry && ( mEntryAssertMs > 0 || nearExteriorExit ) )
                {
                    // Round 67: gentle snap only.  RelocateAndReset
                    // clears the action controller and resets
                    // dynaload zones, so repeating it per frame
                    // loops loading; SetPosition just puts the
                    // puppet/sim back at the entry.
                    if( mEntrySnapCount < 5 )
                    {
                        GameLog_Recordf( "Interior",
                            "Player snapped back outside interior entry: pos=(%.1f,%.1f,%.1f) entry=(%.1f,%.1f,%.1f), restoring entry (snap %d)",
                            pos.x, pos.y, pos.z,
                            mEntryPos.x, mEntryPos.y, mEntryPos.z,
                            mEntrySnapCount );
                    }
                    ++mEntrySnapCount;
                    if( pCharacter->GetPuppet() && pCharacter->GetPuppet()->GetEngine() &&
                        pCharacter->GetPuppet()->GetEngine()->GetRootBlender() )
                    {
                        pCharacter->GetPuppet()->GetEngine()->GetRootBlender()->ClearRootDrivers();
                    }
                    pCharacter->SetPosition( mEntryPos );
                    pCharacter->SetGroundPoint( mEntryPos );
                    // Round 68: cut every snap; WalkerCam now
                    // actually honours DoCameraCut.
                    GetSuperCamManager()->GetSCC( 0 )->DoCameraCut();
                    GetSuperCamManager()->GetSCC( 0 )->Update( 16 );
                }
            }
        }
    }

    mCollectionEffect->Update(elapsedTime);
}


//==============================================================================
// InteriorManager::HandleEvent
//==============================================================================
//
// Description: 
//
// Parameters:  
//
// Return:      
//
//==============================================================================
void InteriorManager::HandleEvent( EventEnum id, void* pEventData )
{
    switch( id )
    {
        case EVENT_INTERIOR_LOAD_START:
        {
            rAssert( pEventData != 0 );
            InteriorLoadedEventData* pData = reinterpret_cast<InteriorLoadedEventData*>( pEventData );

            mSection = pData->sectionName.GetUID(); 
            mLoadedInteriorUID = pData->interiorName.GetUID();
        }
        break;

        case EVENT_ENTER_INTERIOR_TRANSITION_START:
        {
            mState = ENTER;
            GetExitPos();
        }
        break;
    
        case EVENT_INTERIOR_LOADED:
        {
            rAssert( pEventData != 0 );
            InteriorLoadedEventData* pData = reinterpret_cast<InteriorLoadedEventData*>( pEventData );

            mSection = pData->sectionName.GetUID(); 
            mLoadedInteriorUID  = pData->interiorName.GetUID();

            mInteriorLoaded = true;

            if(mIn)
            {
                SetupLightsAndAnims();
            }
        }
        break;

        case EVENT_INTERIOR_DUMPED:
        {
            mInteriorLoaded = false;
            mLoadedInteriorUID  = 0;
        }
        break;

        case EVENT_CHARACTER_POS_RESET :
        {
            rmt::Vector pos;
            GetCharacterManager()->GetCharacter(0)->GetPosition(pos);
            LoadLevelGags(pos);
        }
        break;

        case EVENT_GUI_IRIS_WIPE_OPEN:
        {
            Character* pCharacter = GetCharacterManager()->GetCharacter( PLAYER_ONE );
            pCharacter->GetController()->SetActive( true );
            GameLog_Recordf( "Control",
                "Iris wipe open: player controller re-enabled (state=%d)", (int)mState );

            if(mState == ENTER)
            {
                mState = INSIDE;
                // Round 67: start the entry re-assert window now
                // that the iris is open and the player is inside.
                if( mIn && mInteriorLoaded )
                {
                    mEntryAssertMs = 5000;
                    mEntrySnapCount = 0;
                    GetSuperCamManager()->GetSCC( 0 )->DoCameraCut();
                    GetSuperCamManager()->GetSCC( 0 )->Update( 16 );
                }
            }

            if(mState == EXIT)
            {
                mState = NONE;
            }
        }
        break;

        case EVENT_GUI_IRIS_WIPE_CLOSED:
        {
            switch( mState )
            {
                case ENTER:
                {
                    GetRenderManager()->mpLayer(RenderEnums::LevelSlot)->Freeze();
                    mEntryRequested = true;
                    mEntryTeleported = false;
                    GameLog_Recordf( "Interior", "Iris closed, entry requested (loaded=%d in=%d section=%u)",
                        mInteriorLoaded ? 1 : 0, mIn ? 1 : 0, (unsigned)mSection );
                    mLoadedGags = false;
                }
                break;

                case EXIT:
                {
                    this->ExitInterior();
                }
                break;
    
                default:
                {
                    //rAssert( 0 );
                }
            }
        }
        break;

        case EVENT_EXIT_INTERIOR_START:
        {
            Character* pCharacter = GetCharacterManager()->GetCharacter( PLAYER_ONE );
            pCharacter->GetController()->SetIntention( CharacterController::NONE );
            pCharacter->GetController()->SetActive( false );
            GameLog_Recordf( "Control",
                "Interior exit: player controller disabled until iris wipe open" );
            mState = EXIT;
        }
        break;

        case EVENT_LOCATOR + LocatorEvent::INTERIOR_EXIT:
        {
            // Also accept when an interior is loaded/in even if a
            // mission reset misclassified the player and cleared
            // mState; the exit locator only exists inside interiors.
            if((mState == INSIDE) || (mState == ENTER) || mIn || mLoadedInteriorUID != tUID(0))
            {
                if(1)
                {
                    Character* pCharacter = GetCharacterManager()->GetCharacter( PLAYER_ONE );
                    EventLocator* loc = (EventLocator*)pEventData;
                    if(loc->GetPlayerEntered())
                    {
                        GameLog_Recordf( "Interior",
                            "Exit locator entered, exit prompt registered (state %d)", (int)mState );
                        mExit->Enter(pCharacter);
                        pCharacter->AddActionButtonHandler(mExit);
                    }
                    else
                    {
                        GameLog_Recordf( "Interior", "Exit locator left, exit prompt removed" );
                        mExit->Exit(pCharacter);
                        pCharacter->RemoveActionButtonHandler(mExit);
                    }
                }
                else
                {
                    EventLocator* loc = (EventLocator*)pEventData;
                    if(loc->GetPlayerEntered())
                    {
                        mExit->OnButtonPressed(NULL, NULL);
                    }
                }
            }
        }
        break;

                case EVENT_LOCATOR + LocatorEvent::GAG:
        {
            EventLocator* loc = (EventLocator*)pEventData;
            if(loc == NULL)
            {
                break;
            }

            for(int i = 0; i < mGagCount; i++)
            {
                if(gags[i] && loc->GetUserData() == gags[i])
                {
                    gags[i]->Trigger(loc);
                    break;
                }
            }
        }
        break;

        default:
        {
        }
    }
}


//==============================================================================
// InteriorManager::ConsoleClearGagBindings
//==============================================================================
//
// Description: 
//
// Parameters:  
//
// Return:      
//
//==============================================================================
void InteriorManager::ConsoleClearGagBindings( int argc, const char** argv )
{
    GetInteriorManager()->ClearGagBindings();
}

void InteriorManager::ClearGagBindings()
{
    for(int i = 0; i < mBindingCount; i++)
    {
        mGagBindings[i].Clear();
    }

    mBindingCount = 0;
    sPersistGagIndex = 0;
}


//==============================================================================
// InteriorManager::ConsoleAddGagBinding
//==============================================================================
//
// Description: 
//
// Parameters:  
//
// Return:      
//
//==============================================================================
void InteriorManager::ConsoleAddGagBinding( int argc, const char** argv )
{
    // Convert interior name to UID
    //
    tUID interiorUID = tName::MakeUID( argv[1] );

    const char* gagFileName = argv[2];
    
    // Select cycle mode.
    //
    p3dCycleMode cycleMode;
    
    if( !strcmp( "default", argv[3] ) )
    {
        cycleMode = DEFAULT_CYCLE_MODE;
    }
    else if( !strcmp( "cycle", argv[3] ) )
    {
        cycleMode = FORCE_CYCLIC;
    }
    else if( !strcmp( "single", argv[3] ) )
    {
        cycleMode = FORCE_NON_CYCLIC;
    }
    else
    {
        rAssertMsg( 0, "Invalid cycle mode" );
        cycleMode = DEFAULT_CYCLE_MODE;
    }

    // Assign weighted probability of selecting gag.
    //
    int weight = atoi( argv[4] );

    //
    // Get the name of the sound resource to play with this gag
    //
    const char* gagSound = argv[5];

    // Send it on down...
    //
    GetInteriorManager()->AddGagBinding( interiorUID, gagFileName, cycleMode, weight, gagSound );
}


//==============================================================================
// InteriorManager::AddGagBinding
//==============================================================================
//
// Description: 
//
// Parameters:  
//
// Return:      
//
//==============================================================================
void InteriorManager::AddGagBinding
( 
    tUID interiorUID, 
    const char* gagFileName, 
    p3dCycleMode cycleMode, 
    int weight,
    const char* gagSound
)
{
    if( mBindingCount >= MAX_BINDINGS ) { return; }

    // Convert interior name to UID
    //
    mGagBindings[mBindingCount].interiorUID = interiorUID;
    
    // Save the gag filename.
    //
    rAssert( strlen( gagFileName ) < 13 );
    strncpy( mGagBindings[mBindingCount].gagFileName, gagFileName, sizeof(mGagBindings[mBindingCount].gagFileName)-1 ); mGagBindings[mBindingCount].gagFileName[sizeof(mGagBindings[mBindingCount].gagFileName)-1]=0;

    // Select cycle mode.
    //
    mGagBindings[mBindingCount].cycleMode = cycleMode;

    // Assign weighted probability of selecting gag.
    //
    mGagBindings[mBindingCount].weight = weight;

    //
    // Make a radKey out of the gag sound name
    //
    mGagBindings[mBindingCount].soundID = ::radMakeKey32( gagSound );

    mGagBindings[ mBindingCount ].gagFMVFileName[ 0 ] = 0;

    if(mGagBindings[mBindingCount].interiorUID)
    {
        if(!mGagBindings[ mBindingCount ].useGagLocator)
        {
            mGagBindings[ mBindingCount ].useGagLocator = true;
            mGagBindings[ mBindingCount ].gagLoc = tEntity::MakeUID("InteriorOrigin");
        }
    }

    ++mBindingCount;
}

void InteriorManager::GagBegin(const char* gagFileName)
{
    if( mBuildingGag || mBindingCount >= MAX_BINDINGS ) { mBuildingGag = false; return; }
    mBuildingGag = true;

    // Save the gag filename.
    rAssert( strlen( gagFileName ) < 13 );
    strncpy( mGagBindings[mBindingCount].gagFileName, gagFileName, sizeof(mGagBindings[mBindingCount].gagFileName)-1 ); mGagBindings[mBindingCount].gagFileName[sizeof(mGagBindings[mBindingCount].gagFileName)-1]=0;
}

InteriorManager::GagBinding* InteriorManager::GetBuildBinding(void)
{
    if( !mBuildingGag || mBindingCount >= MAX_BINDINGS )
    {
        static GagBinding sScratchBinding;
        return &sScratchBinding;
    }
    return &mGagBindings[mBindingCount];
}

void InteriorManager::GagEnd(void)
{
    if( !mBuildingGag || mBindingCount >= MAX_BINDINGS ) { mBuildingGag = false; return; }
    mBuildingGag = false;
    if((mGagBindings[mBindingCount].i_S_Movie == 1) && (GetCharacterSheetManager()->IsState(1)))
    {
        // Oops we've already got the ticket! Don't put it in again.
        mGagBindings[mBindingCount].Clear();
        return;
    }
    ++mBindingCount;
}

void InteriorManager::ConsoleGagBegin(int argc, const char** argv )
{
    GetInteriorManager()->GagBegin(argv[1]);
}

void InteriorManager::ConsoleGagSetInterior(int argc, const char** argv )
{
    GetInteriorManager()->GetBuildBinding()->interiorUID = tEntity::MakeUID(argv[1]);

    if(GetInteriorManager()->GetBuildBinding()->interiorUID)
    {
        if(!GetInteriorManager()->GetBuildBinding()->useGagLocator)
        {
            GetInteriorManager()->GetBuildBinding()->useGagLocator = true;
            GetInteriorManager()->GetBuildBinding()->gagLoc = tEntity::MakeUID("InteriorOrigin");
        }
    }
}

void InteriorManager::ConsoleGagSetCycle(int argc, const char** argv )
{
    // Select cycle mode.
    //
    p3dCycleMode cycleMode;
    
    if( !strcmp( "default", argv[1] ) )
    {
        cycleMode = DEFAULT_CYCLE_MODE;
    }
    else if( !strcmp( "cycle", argv[1] ) )
    {
        cycleMode = FORCE_CYCLIC;
    }
    else if( !strcmp( "single", argv[1] ) )
    {
        cycleMode = FORCE_NON_CYCLIC;
    }
    else if( !strcmp( "reset", argv[1] ) )
    {
        cycleMode = FORCE_NON_CYCLIC;
        GetInteriorManager()->GetBuildBinding()->retrigger = true;
    }
    else
    {
        rAssertMsg( 0, "Invalid cycle mode" );
        cycleMode = DEFAULT_CYCLE_MODE;
    }

    GetInteriorManager()->GetBuildBinding()->cycleMode = cycleMode;
}

void InteriorManager::ConsoleGagSetWeight(int argc, const char** argv )
{
    GetInteriorManager()->GetBuildBinding()->weight = atoi(argv[1]);
}

void InteriorManager::ConsoleGagSetSound(int argc, const char** argv )
{
    GetInteriorManager()->GetBuildBinding()->soundID = ::radMakeKey32(argv[1]);
}

void InteriorManager::ConsoleGagSetIntro( int argc, const char** argv )
{
    GetInteriorManager()->GetBuildBinding()->loopIntro = atoi(argv[1]);
}

void InteriorManager::ConsoleGagSetOutro( int argc, const char** argv )
{
    GetInteriorManager()->GetBuildBinding()->loopOutro = atoi(argv[1]);
}

/*=============================================================================
Description:    Play the FMV specified by file name. Note that PlayFMV causes
                the HUD to be un/reloaded.
=============================================================================*/
void InteriorManager::ConsoleGagPlayFMV( int argc, const char** argv )
{
    rAssert( argc > 1 );
    rAssert( strlen( argv[ 1 ] ) < 13 ); // Enforce 8.3 file naming.
    strncpy( GetInteriorManager()->GetBuildBinding()->gagFMVFileName, argv[ 1 ], sizeof(GetInteriorManager()->GetBuildBinding()->gagFMVFileName)-1 ); GetInteriorManager()->GetBuildBinding()->gagFMVFileName[sizeof(GetInteriorManager()->GetBuildBinding()->gagFMVFileName)-1]=0;
}

void InteriorManager::ConsoleGagSetTrigger(int argc, const char** argv )
{
    rAssert((argc == 4) || (argc == 6));

    GetInteriorManager()->GetBuildBinding()->triggered = true;
   
    if( strcmp( "touch", argv[1] ) == 0 )
    {
        GetInteriorManager()->GetBuildBinding()->action = false;
    }
    else if( strcmp( "action", argv[1]) == 0 ) 
    {
        GetInteriorManager()->GetBuildBinding()->action = true;
    }

    if(argc == 4)
    {
        GetInteriorManager()->GetBuildBinding()->useTriggerLocator = true;
        GetInteriorManager()->GetBuildBinding()->triggerLoc = tEntity::MakeUID(argv[2]);
    }
    else
    {
        GetInteriorManager()->GetBuildBinding()->useTriggerLocator = false;
        GetInteriorManager()->GetBuildBinding()->triggerPos.Set((float)atof(argv[2]), (float)atof(argv[3]), (float)atof(argv[4]));
    }

    GetInteriorManager()->GetBuildBinding()->triggerRadius = (float)atof(argv[argc-1]);
}

void InteriorManager::ConsoleGagSetPosition(int argc, const char** argv )
{
    rAssert((argc == 2) || (argc == 4));

    if(argc == 2)
    {
        GetInteriorManager()->GetBuildBinding()->useGagLocator = true;
        GetInteriorManager()->GetBuildBinding()->gagLoc = tEntity::MakeUID(argv[1]);
    }
    else
    {
        GetInteriorManager()->GetBuildBinding()->useGagLocator = false;
        GetInteriorManager()->GetBuildBinding()->gagPos.Set((float)atof(argv[1]), (float)atof(argv[2]), (float)atof(argv[3]));
    }
}

void InteriorManager::ConsoleGagSetRandom(int argc, const char** argv )
{
    GetInteriorManager()->GetBuildBinding()->random = atoi(argv[1]) != 0;
}

void InteriorManager::ConsoleGagSetCameraShake(int argc, const char** argv )
{
    GetInteriorManager()->GetBuildBinding()->cameraShake = true;
    GetInteriorManager()->GetBuildBinding()->shakeDelay = (float)atof(argv[1]);
    GetInteriorManager()->GetBuildBinding()->shake.force = (float)atof(argv[2]);

    if(argc == 4)
    {
        GetInteriorManager()->GetBuildBinding()->shakeDuration = (float)atof(argv[3]);
        GetInteriorManager()->GetBuildBinding()->shake.looping = GetInteriorManager()->GetBuildBinding()->shakeDuration != 0.0f;
    }
}

void InteriorManager::ConsoleGagSetCoins(int argc, const char** argv )
{
    GetInteriorManager()->GetBuildBinding()->coins = atoi(argv[1]);
    if(argc == 3)
    {
        GetInteriorManager()->GetBuildBinding()->coinDelay = (float)atof(argv[2]);
    }
}

void InteriorManager::ConsoleGagSetSparkle(int argc, const char** argv )
{
    GetInteriorManager()->GetBuildBinding()->sparkle = atoi(argv[1]) != 0;
}

void InteriorManager::ConsoleGagSetAnimCollision(int argc, const char** argv )
{
    GetInteriorManager()->GetBuildBinding()->animBV = atoi(argv[1]) != 0;
}

void InteriorManager::ConsoleGagSetLoadDistances( int argc, const char** argv )
{
    GetInteriorManager()->GetBuildBinding()->loadDist = atoi(argv[1]);
    GetInteriorManager()->GetBuildBinding()->unloadDist = atoi(argv[2]);
}

void InteriorManager::ConsoleGagSetSoundLoadDistances( int argc, const char** argv )
{
    GetInteriorManager()->GetBuildBinding()->soundLoadDist = atoi(argv[1]);
    GetInteriorManager()->GetBuildBinding()->soundUnloadDist = atoi(argv[2]);
}

void InteriorManager::ConsoleGagSetPersist( int argc, const char** argv )
{
    if(atoi(argv[1]))
    {
        GetInteriorManager()->GetBuildBinding()->persistIndex = sPersistGagIndex++;
    }
    else
    {
        GetInteriorManager()->GetBuildBinding()->persistIndex = -1;
    }
} 

void InteriorManager::ConsoleGagCheckCollCards(int argc, const char** argv)
{
    GetInteriorManager()->GetBuildBinding()->i_S_Movie = 1;

    unsigned int len = strlen(argv[1]) < DialogueObjective::MAX_CHAR_NAME_LEN - 1 ? strlen(argv[1]) : DialogueObjective::MAX_CHAR_NAME_LEN - 2;
    strncpy( GetInteriorManager()->GetBuildBinding()->dialogChar1, argv[1], len );
    GetInteriorManager()->GetBuildBinding()->dialogChar1[len] = '\0';

    len = strlen(argv[2]) < DialogueObjective::MAX_CHAR_NAME_LEN - 1 ? strlen(argv[2]) : DialogueObjective::MAX_CHAR_NAME_LEN - 2;
    strncpy( GetInteriorManager()->GetBuildBinding()->dialogChar2, argv[2], len );
    GetInteriorManager()->GetBuildBinding()->dialogChar2[len] = '\0';

    GetInteriorManager()->GetBuildBinding()->acceptDialogID = ::radMakeCaseInsensitiveKey32(argv[3]);
    GetInteriorManager()->GetBuildBinding()->instructDialogID = ::radMakeCaseInsensitiveKey32(argv[4]);
    GetInteriorManager()->GetBuildBinding()->rejectDialogID = ::radMakeCaseInsensitiveKey32(argv[5]);
}

void InteriorManager::ConsoleGagCheckMovie(int argc, const char** argv)
{
    GetInteriorManager()->GetBuildBinding()->i_S_Movie = 2;

    unsigned int len = strlen(argv[1]) < DialogueObjective::MAX_CHAR_NAME_LEN - 1 ? strlen(argv[1]) : DialogueObjective::MAX_CHAR_NAME_LEN - 2;
    strncpy( GetInteriorManager()->GetBuildBinding()->dialogChar1, argv[1], len );
    GetInteriorManager()->GetBuildBinding()->dialogChar1[len] = '\0';

    len = strlen(argv[2]) < DialogueObjective::MAX_CHAR_NAME_LEN - 1 ? strlen(argv[2]) : DialogueObjective::MAX_CHAR_NAME_LEN - 2;
    strncpy( GetInteriorManager()->GetBuildBinding()->dialogChar2, argv[2], len );
    GetInteriorManager()->GetBuildBinding()->dialogChar2[len] = '\0';

    rAssert( strlen( argv[ 3 ] ) < 13 ); // Enforce 8.3 file naming.
    strncpy( GetInteriorManager()->GetBuildBinding()->gagFMVFileName, argv[ 3 ], sizeof(GetInteriorManager()->GetBuildBinding()->gagFMVFileName)-1 ); GetInteriorManager()->GetBuildBinding()->gagFMVFileName[sizeof(GetInteriorManager()->GetBuildBinding()->gagFMVFileName)-1]=0;
    GetInteriorManager()->GetBuildBinding()->rejectDialogID = ::radMakeCaseInsensitiveKey32(argv[4]);
}

void InteriorManager::ConsoleGagEnd(int argc, const char** argv )
{
    GetInteriorManager()->GagEnd();
}

void InteriorManager::LoadLevelGags(const rmt::Vector& startPos, bool initial)
{
    // A mission stage starting during an interior warp fires a position
    // reset while the player is still physically outside.  Classifying
    // that exterior point here cancelled the pending entry
    // (mEntryRequested=false, SwitchToExterior), so the player never
    // teleported and exterior zones reloaded over the mod interior.
    if( mEntryRequested && !initial )
    {
        GameLog_Recordf( "Interior", "Position reset ignored while interior entry pending" );
        return;
    }
    tUID interior = ClassifyPoint(startPos).GetUID();

    bool needTo = true;

    if(!initial)
    {
        // this will happen if we are trying to reset from one interior into another
        // the mission system sends too many events, so we'll ignore the bogus ones
        if(!((interior == static_cast< tUID >( 0 )) || (interior == mLoadedInteriorUID)))
        {
            return;
        }

        needTo = mCurrentInteriorUID != interior;
    }

    if(needTo)
    {
        mCurrentInteriorUID = interior;

        if(mCurrentInteriorUID)
        {
            LoadGagNIS(mCurrentInteriorUID);
            mState = INSIDE;
            mIn = true;
            mEntryRequested = false;
            GetExitPos();
            SwitchToInterior();
        }
        else
        {
            mState = NONE;
            mEntryRequested = false;
            SwitchToExterior();
            LoadGagNIS(0);
        }

        GetCharacterManager()->GetCharacter(0)->SetPosition(startPos);
        for(int i = 0; i < mGagCount; i++)
        {
            if(gags[i])
            {
                gags[i]->Update(0);
            }
        }
    }
}


//******************************************************************************
//
// Private Member Functions
//
//******************************************************************************


//==============================================================================
// InteriorManager::InteriorManager
//==============================================================================
//
// Description: Constructor.
//
// Parameters:  None.
//
// Return:      N/A.
//
//============================================================================== 
InteriorManager::InteriorManager()
:
mEntryRequested( false ),
mEntryTeleported( false ),
mInteriorLoaded( false ),
mLoadedInteriorUID( 0 ),
mCurrentInteriorUID( 0 ),
mCollectionEffect(0),
mIn (false),
mEntryFacing( 0.0f ),
mEntryAssertMs( 0 ),
mEntrySnapCount( 0 ),
mBindingCount( 0 ),
mGagCount(0),
mBuildingGag(false),
mExit(new InteriorExit),
mInteriorAnimations(NULL),
m_isPlayingISDialog( false )
{
    mExit->AddRef();

    for(int i = 0; i < MAX_GAGS; i++)
    {
        gags[i] = NULL;
    }

    if (!sRandomSeeded)
    {
        sRandom.Seed (Game::GetRandomSeed ());
        sRandomSeeded = true;
    }
}


//==============================================================================
// InteriorManager::~InteriorManager
//==============================================================================
//
// Description: Destructor.
//
// Parameters:  None.
//
// Return:      N/A.
//
//==============================================================================
InteriorManager::~InteriorManager()
{
    mExit->Release();

    GetEventManager()->RemoveAll(this);

    ClearGags();
}


//==============================================================================
void InteriorManager::SwitchToInterior()
{
    if(mLoadedInteriorUID != tUID(0))
    {
        mCurrentInteriorUID = mLoadedInteriorUID;
    }

    if(mCurrentInteriorUID == tEntity::MakeUID("moe1"))
    {
        static rmt::Matrix mirrorMatrix(-1.0f, 0.0f,  0.0f,  0.0f, 
                                        0.0f, 1.0f,  0.0f,  0.0f, 
                                        0.0f, 0.0f,  1.0f,  0.0f, 
                                        109.5f, 0.0f,  0.0f,  1.0f); 
        WorldRenderLayer* pWorldRenderLayer = static_cast< WorldRenderLayer* > (GetRenderManager()->mpLayer( RenderEnums::LevelSlot ));
        pWorldRenderLayer->SetMirror(true, &mirrorMatrix);

        Character* moe = GetCharacterManager()->GetCharacterByName("moe");
        if(moe && moe->IsAmbient())
        {
            moe->ResetAmbientPosition();
        }

    } else if(mCurrentInteriorUID == tEntity::MakeUID("bartroom"))
    {
        static rmt::Matrix mirrorMatrix(1.0f, 0.0f,  0.0f,  0.0f, 
                                        0.0f, 1.0f,  0.0f,  0.0f, 
                                        0.0f, 0.0f,  -1.0f,  0.0f, 
                                        0.0f, 0.0f,  -894.0f,  1.0f); 
        WorldRenderLayer* pWorldRenderLayer = static_cast< WorldRenderLayer* > (GetRenderManager()->mpLayer( RenderEnums::LevelSlot ));
        pWorldRenderLayer->SetMirror(true, &mirrorMatrix);
    }

    GetRenderManager()->ClearOcclusionMarks();
    // Round 65: exterior mood/draw-distance state must not follow
    // the player into an interior built over exterior coordinates.
    GetRenderManager()->ResetMoodLighting( true );
    if( GetRenderManager()->pWorldScene() )
    {
        GetRenderManager()->pWorldScene()->ResetDrawDist();
    }
    SetupLightsAndAnims();

    mIn = true;
 
    GetEventManager()->TriggerEvent(EVENT_INTERIOR_SWITCH, (void*)1);
}

void InteriorManager::SetupLightsAndAnims()
{
    // Setup the lights.
    //
    p3d::inventory->PushSection();
    p3d::inventory->SelectSection(mSection);
    p3d::inventory->SetCurrentSectionOnly(true);
    tLightGroup* pLightGroup = p3d::find<tLightGroup>("InteriorLightGroup");

    if( !pLightGroup )
    {
        pLightGroup = p3d::find<tLightGroup>("LightGroup");
    }
    if( !pLightGroup )
    {
        // Round 65: mod section naming may differ from the ZEL
        // section (same reason MasterController is searched
        // outside below).  The specific name is safe to search
        // globally; the generic "LightGroup" is not.
        p3d::inventory->SetCurrentSectionOnly(false);
        pLightGroup = p3d::find<tLightGroup>("InteriorLightGroup");
        p3d::inventory->SetCurrentSectionOnly(true);
    }
    int sunFallbackLights = 0;
    if( !pLightGroup )
    {
        // Round 65: no interior light group (l1i04 log:
        // lightGroup=0).  Previously the view kept whatever lights
        // were stale.  Explicitly restore the exterior sun so a
        // mod interior without authored lights is lit like the
        // level it replaced.
        p3d::inventory->SetCurrentSectionOnly(false);
        p3d::inventory->PushSection();
        p3d::inventory->SelectSection("Default");
        tLightGroup* sun = p3d::find<tLightGroup>("sun");
        p3d::inventory->PopSection();
        p3d::inventory->SetCurrentSectionOnly(true);
        if( sun )
        {
            RenderLayer* rl = GetRenderManager()->mpLayer(RenderEnums::LevelSlot);
            if( rl && rl->pView( PLAYER_ONE ) )
            {
                // Round 70: use the authored sun group as-is.
                // SetViewLights routes its ambient light to the
                // view ambient colour and the rest to the light
                // list.  Adding every light manually and then
                // forcing ambient to (16,16,16) discarded the
                // authored ambient and left mod interiors far
                // darker than the same course in the reference.
                sun->SetViewLights( rl->pView( PLAYER_ONE ) );
                sunFallbackLights = sun->GetNumLights();
                // Round 71: scoped brightness boost.  This branch
                // only runs inside an interior with NO authored
                // light group (e.g. the Toad course), where the
                // exterior sun ambient leaves the course far
                // darker than the reference.  Raise the view
                // ambient floor for this interior only; authored
                // InteriorLightGroup interiors and the exterior
                // are untouched, and SwitchToExterior restores
                // the authored sun ambient on exit.
                {
                    tView* view = rl->pView( PLAYER_ONE );
                    tColour amb = view->GetAmbientLight();
                    const int floorLevel = 160;
                    tColour boosted(
                        amb.Red()   < floorLevel ? floorLevel : amb.Red(),
                        amb.Green() < floorLevel ? floorLevel : amb.Green(),
                        amb.Blue()  < floorLevel ? floorLevel : amb.Blue() );
                    view->SetAmbientLight( boosted );
                    GameLog_Recordf( "Interior",
                        "Sun-fallback interior ambient boosted (%d,%d,%d) -> (%d,%d,%d)",
                        amb.Red(), amb.Green(), amb.Blue(),
                        boosted.Red(), boosted.Green(), boosted.Blue() );
                }
            }
        }
    }

    if( pLightGroup )
    {
        RenderLayer* rl = GetRenderManager()->mpLayer(RenderEnums::LevelSlot);
        rAssert(rl);
        tView* view = rl->pView( PLAYER_ONE );
        if(view == 0)
        {
            // We've come in here before the view has been set up by the render manager.
            rl->SetUpViewCam();
            view = rl->pView(PLAYER_ONE);
        }
        rAssert(view);
        // Round 70: same authored-group handling as the sun
        // fallback above; an ambient light in the group must
        // become the view ambient, not a positional light.
        pLightGroup->SetViewLights( view );
    }

    tRefCounted::Assign(mInteriorAnimations, p3d::find<tFrameController>("MasterController"));
    if( !mInteriorAnimations )
    {
        // Mod interior section naming may differ from the ZEL section;
        // without the master controller, animated interior geometry
        // stays frozen at its initial (often invisible) frame.
        p3d::inventory->SetCurrentSectionOnly(false);
        tRefCounted::Assign(mInteriorAnimations, p3d::find<tFrameController>("MasterController"));
    }
    GameLog_Recordf( "Interior", "SetupLightsAndAnims section=%u lightGroup=%d lights=%d sunFallback=%d masterController=%d",
        (unsigned)mSection, pLightGroup ? 1 : 0,
        pLightGroup ? pLightGroup->GetNumLights() : 0,
        sunFallbackLights, mInteriorAnimations ? 1 : 0 );
    p3d::inventory->SetCurrentSectionOnly(false);

    if(mInteriorAnimations)
    {
        mInteriorAnimations->SetCycleMode(FORCE_CYCLIC);
    }
    p3d::inventory->PopSection();
}

//==============================================================================
void InteriorManager::AttemptEntry()
{
    // If the interior zones were already resident, EVENT_INTERIOR_LOADED
    // may never fire and mInteriorLoaded stays false, leaving the player
    // outside forever.  The entry-end locator being findable proves the
    // interior data is here, so treat that as loaded.
    if( mEntryRequested && !mEntryTeleported && !mInteriorLoaded )
    {
        DirectionalLocator* pProbe = p3d::find<DirectionalLocator>( "InteriorEntryEnd" );
        if( pProbe != NULL )
        {
            GameLog_Recordf( "Interior", "Entry-end locator resident but interior not flagged loaded; treating as loaded" );
            mInteriorLoaded = true;
        }
    }
    if( mEntryRequested && mInteriorLoaded && !mEntryTeleported)
    {
        mEntryTeleported = true;
        SwitchToInterior();

        //----------------------------------------------------------------------
        // Teleport the character to the interior.
        //----------------------------------------------------------------------

        Character* pCharacter = GetCharacterManager()->GetCharacter( PLAYER_ONE );
        rAssert( pCharacter != 0 );

        p3d::inventory->PushSection();
        p3d::inventory->SelectSection(mSection);
        p3d::inventory->SetCurrentSectionOnly(true);

        // Find the end locator.
        //
        DirectionalLocator* pEndLoc = p3d::find<DirectionalLocator>( "InteriorEntryEnd" );
        if( pEndLoc == NULL )
        {
            p3d::inventory->SetCurrentSectionOnly(false);
            pEndLoc = p3d::find<DirectionalLocator>( "InteriorEntryEnd" );
            p3d::inventory->SetCurrentSectionOnly(true);
        }
        if( pEndLoc == NULL )
        {
            GameLog_Recordf( "Interior", "InteriorEntryEnd locator not found, cannot teleport (will retry)" );
            mEntryTeleported = false;
            p3d::inventory->SetCurrentSectionOnly(false);
            p3d::inventory->PopSection();
            return;
        }

        p3d::inventory->SetCurrentSectionOnly(false);
        p3d::inventory->PopSection();

        rmt::Matrix endTransform = pEndLoc->GetTransform();
        rmt::Vector standPosition;
        pEndLoc->GetLocation( &standPosition ) ;

        // Put the character in position.
        //
        rmt::Matrix transform = pEndLoc->GetTransform();
        float facingDir = choreo::GetWorldAngle( transform.Row(2).x, transform.Row(2).z );

        GameLog_Recordf( "Interior", "Teleporting player to interior entry (%.1f, %.1f, %.1f) section=%u",
            standPosition.x, standPosition.y, standPosition.z, (unsigned)mSection );
        // Round 66: remember the entry point and watch it for a
        // few seconds (see Update): a late position restore can
        // undo this teleport before the iris opens.
        mEntryPos = standPosition;
        mEntryFacing = facingDir;
        // Round 67: the re-assert window starts when the iris
        // opens (EVENT_GUI_IRIS_WIPE_OPEN), not here; fighting
        // the transition cleared the iris-open sequence.
        mEntryAssertMs = 0;
        mEntrySnapCount = 0;
        pCharacter->RelocateAndReset(standPosition, facingDir);
        // Drop stale root drivers captured at exterior dialogue
        // coordinates; they re-push next Advance and Reset()
        // from the entry root transform instead of dragging
        // the puppet back outside every frame.
        if( pCharacter->GetPuppet() && pCharacter->GetPuppet()->GetEngine() &&
            pCharacter->GetPuppet()->GetEngine()->GetRootBlender() )
        {
            pCharacter->GetPuppet()->GetEngine()->GetRootBlender()->ClearRootDrivers();
            GameLog_Recordf( "Interior", "Entry teleport: stale root drivers cleared" );
        }
        // Round 68: cut the camera to the entry now, while the iris
        // is closed, so it never lags across the map on open.
        GetSuperCamManager()->GetSCC( 0 )->DoCameraCut();
        GetSuperCamManager()->GetSCC( 0 )->Update( 16 );
        GameLog_Recordf( "Interior", "Entry teleport: camera cut to entry" );
    }

    if( !mLoadedGags && mEntryRequested && !GetLoadingManager()->IsLoading())
    {
        mLoadedGags = true;
        LoadGagNIS(mLoadedInteriorUID);
    }
    else if( mEntryRequested && mInteriorLoaded && mLoadedGags && !GetLoadingManager()->IsLoading())
    {
        GetRenderManager()->mpLayer(RenderEnums::LevelSlot)->Thaw();

        mEntryRequested = false;

        Character* pCharacter = GetCharacterManager()->GetCharacter( PLAYER_ONE );

        pCharacter->GetActionController()->Clear();
        Sequencer* pSeq = pCharacter->GetActionController()->GetNextSequencer();
        Action* pAction = 0;

        // Wait a while for camera to reorient itself
        pSeq->BeginSequence();
        pSeq->AddAction( new DelayAction(0.5f));
        pSeq->EndSequence();

        // Open Iris
        //
        pSeq->BeginSequence();
        pAction = new TriggerEventAction( EVENT_ENTER_INTERIOR_TRANSITION_END, (void*)pCharacter );
        pSeq->AddAction( pAction );
        pSeq->EndSequence();

        // Finish
        //
        pSeq->BeginSequence();
        pAction = new TriggerEventAction( EVENT_ENTER_INTERIOR_END, (void*)pCharacter );
        pSeq->AddAction( pAction );
        pSeq->EndSequence();

        GetSuperCamManager()->GetSCC( 0 )->SetIsInitialCamera(true);
    }
}


void InteriorManager::SwitchToExterior()
{
    if(!mIn)
        return;

    mCurrentInteriorUID = 0;

    mIn = false;

    // reset the exterior lights 
    //
    tView* view = GetRenderManager()->mpLayer(RenderEnums::LevelSlot)->pView( PLAYER_ONE );
    view->RemoveAllLights();

    p3d::inventory->PushSection();
    p3d::inventory->SelectSection("Default");
    tLightGroup* sun = p3d::find<tLightGroup>("sun");   
    rAssert( sun );
    p3d::inventory->PopSection();

    // Round 71: restore the exterior exactly as authored.
    // SetViewLights routes the sun ambient light back to the view
    // ambient colour; the old loop added it as a positional light
    // and never restored the ambient, so any interior ambient
    // (including the round 71 boost) leaked into the exterior.
    sun->SetViewLights( view );
    {
        tColour amb = view->GetAmbientLight();
        GameLog_Recordf( "Interior",
            "Exterior sun restored, ambient (%d,%d,%d)",
            amb.Red(), amb.Green(), amb.Blue() );
    }

    tRefCounted::Release(mInteriorAnimations);

    ClearGags();

    // Show the HUD Map.
    //
//    GetGuiSystem()->HandleMessage( GUI_MSG_SHOW_HUD_OVERLAY, HUD_MAP );


    WorldRenderLayer* pWorldRenderLayer = static_cast< WorldRenderLayer* > (GetRenderManager()->mpLayer( RenderEnums::LevelSlot ));
    pWorldRenderLayer->SetMirror(false, NULL);

    GetSuperCamManager()->GetSCC( 0 )->SetIsInitialCamera(true);

    GetEventManager()->TriggerEvent(EVENT_INTERIOR_SWITCH, 0);
}

void InteriorManager::ForceExteriorReset()
{
    if( !mIn && !mEntryRequested && mState == NONE )
    {
        return;
    }
    GameLog_Recordf( "Interior",
        "ForceExteriorReset on mission end (in=%d entry=%d state=%d loaded=%d)",
        mIn ? 1 : 0, mEntryRequested ? 1 : 0, (int)mState,
        mInteriorLoaded ? 1 : 0 );
    mEntryRequested = false;
    mEntryTeleported = false;
    mEntryAssertMs = 0;
    mState = NONE;
    // SwitchToExterior early-outs when !mIn; force the flag so lights,
    // gags, mirror and the interior-switch event all reset.
    bool wasIn = mIn;
    mIn = true;
    SwitchToExterior();
    (void)wasIn;
    mCurrentInteriorUID = 0;
    GetRenderManager()->ClearOcclusionMarks();
    GetRenderManager()->mpLayer(RenderEnums::LevelSlot)->Thaw();
    LoadGagNIS(0);
}

void InteriorManager::ExitInterior()
{
    if(mState != EXIT)
        return;

    SwitchToExterior();
    this->LoadGagNIS(0);

    Character* pCharacter = GetCharacterManager()->GetCharacter( PLAYER_ONE );
    rAssert( pCharacter != 0 );

    // position the character outside
    pCharacter->RelocateAndReset(mExitPos, mExitFacing);

    pCharacter->GetActionController()->Clear();
    Sequencer* pSeq = pCharacter->GetActionController()->GetNextSequencer();

    // Wait a while for camera to reorient itself
    pSeq->BeginSequence();
    pSeq->AddAction( new DelayAction(1.0f));
    pSeq->EndSequence();

    // Open iris, and notify anyone else that might be interested 
    // (ambient sound, etc) that we are outside again
    pSeq->BeginSequence();
    pSeq->AddAction( new TriggerEventAction( EVENT_EXIT_INTERIOR_END, (void*)pCharacter ) );
    pSeq->EndSequence();
}


//==============================================================================
// InteriorManager::LoadGagNIS
//==============================================================================
//
// Description: 
//
// Parameters:  
//
// Return:      
//
//==============================================================================
void InteriorManager::LoadGagNIS(tUID interiorUID)
{
    ClearGags();

    int totalWeight = 0;

    // Which gags are available for this interior?
    //
    int i;
    for( i = 0; i < mBindingCount; ++i )
    {
        if( (mGagBindings[i].interiorUID == interiorUID) && mGagBindings[i].random)
        {
            totalWeight += mGagBindings[i].weight;
        }
    }

    int pick = 0;
    if(totalWeight)
    {
        pick = sRandom.IntRanged(0,totalWeight-1);
    }
    totalWeight = 0;

    for( i = 0; i < mBindingCount; ++i )
    {
        if( (mGagBindings[i].interiorUID == interiorUID) && mGagBindings[i].random)
        {
            if((pick >= totalWeight) && (pick < (totalWeight + mGagBindings[i].weight)))
            {
                if( mGagCount >= MAX_GAGS ) { break; }
                HeapMgr()->PushHeap(GMA_LEVEL_OTHER);
                gags[mGagCount] = new Gag(&mGagBindings[i]);
                gags[mGagCount]->AddRef();
                mGagCount++;
                HeapMgr()->PopHeap(GMA_LEVEL_OTHER);
            }
            totalWeight += mGagBindings[i].weight;
        }
        else if( (mGagBindings[i].interiorUID == interiorUID) && !mGagBindings[i].random)
        {
            if( mGagCount >= MAX_GAGS ) { break; }
            HeapMgr()->PushHeap(GMA_LEVEL_OTHER);
            gags[mGagCount] = new Gag(&mGagBindings[i]);
            gags[mGagCount]->AddRef();
            mGagCount++;
            HeapMgr()->PopHeap(GMA_LEVEL_OTHER);
        }
    }
}

void InteriorManager::ClearGags()
{
    for(int i = 0; i < mGagCount; i++)
    {
        tRefCounted::Release(gags[i]);
    }
    mGagCount = 0;
}

void InteriorManager::GetExitPos(void)
{
    // get the position and facing of the exit locator
    rmt::Vector heading;

    Locator* loc = p3d::find<Locator>(mLoadedInteriorUID);
    if(!loc)
    {
        loc = p3d::find<Locator>(mCurrentInteriorUID);
    }
    rAssert(loc);

    loc->GetPosition(&mExitPos);
    loc->GetHeading(&heading);
    mExitFacing = choreo::GetWorldAngle( heading.x, heading.z ) + rmt::PI;
}

void InteriorManager::CollectionEffect(const char* Name, const rmt::Vector& Pos)
{
    mCollectionEffect->Init(Name, Pos, true, true);
}
