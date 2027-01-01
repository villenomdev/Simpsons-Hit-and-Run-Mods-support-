//===========================================================================
// Copyright (C) 2000 Radical Entertainment Ltd.  All rights reserved.
//
// Component:   CGuiScreenMissionLoad
//
// Description: Implementation of the CGuiScreenMissionLoad class.
//
// Authors:     Tony Chu
//
// Revisions		Date			Author	    Revision
//                  2002/07/04      TChu        Created for SRR2
//
//===========================================================================

//===========================================================================
// Includes
//===========================================================================
#include <camera/animatedcam.h>
#include <events/eventmanager.h>
#include <mission/gameplaymanager.h>
#include <presentation/gui/ingame/guimanageringame.h>
#include <presentation/gui/ingame/guiscreenmissionload.h>
#include <presentation/gui/ingame/guiscreenmissionselect.h>
#include <presentation/gui/guimenu.h>
#include <presentation/gui/utility/specialfx.h>
#include <p3d/utility.hpp>
#include <raddebug.hpp> // Foundation
#include <radmath/matrix.hpp>
#include <radmath/util.hpp>
#include <loading/loadingmanager.h>
#include <debug/gamelog.h>
#include <strings/unicodeString.h>

#include <App.h>
#include <Screen.h>
#include <Page.h>

#include <p3d/unicode.hpp>
#include <string.h>

#if defined(RAD_ANDROID)
#include <input/touch/touchcontextresolver.h>
#endif

//===========================================================================
// Global Data, Local Data, Local Classes
//===========================================================================
// PC briefing titles are all caps (reference screenshot), PAL included.
#define MISSION_TITLE_ALL_CAPS

#define TRANSITION_IN_TIME 250.0f

const    UnicodeChar EMPTY_MISSION_HINT = '*';
const    float startDelayTimeMs                       = 500.0f;
const    float DARKEN_ANIMATION_DELAY_BEFORE_STARTING = startDelayTimeMs;
const    float DARKEN_ANIMATION_INTRO_TIME            = 1000.0f;
int            g_BitmapPositionX;
int            g_BitmapPositionY;
int            g_BitmapSizeX;
int            g_BitmapSizeY;
int            g_TitlePositionX;
int            g_TitlePositionY;
int            g_InfoSizeX;
int            g_InfoSizeY;
int            g_InfoCenterX;
int            g_InfoCenterY;
int            g_ContinueMinX;
int            g_ContinueMinY;
int            g_ContinueMaxX;
int            g_ContinueMaxY;

int            g_BitmapPositionWagerX =   0;
int            g_BitmapPositionWagerY = 200;
int            g_BitmapSizeWagerX     =  20;
int            g_BitmapSizeWagerY     =  20;
int            g_TitlePositionWagerX  = 200;
int            g_TitlePositionWagerY  = 370;

// The briefing frame is a fixed authored layout. Extract its
// positions only once: the screen objects are rebuilt on level
// loads over the same shared Scrooby page, and re-extracting after
// the wide layout below has been applied would read back the
// already-moved text/Continue boxes and drift the layout on every
// later briefing (start wide, fail/cancel narrow over Continue).
static bool    s_NormalPositionsExtracted = false;
static bool    s_BriefingLayoutLogged     = false;

GuiSFX::Show                     g_LoadCompletedShow( "LoadCompletedShow" );
GuiSFX::ColorChange              g_LoadCompletedTransitionIn( "LoadCompletedTransitionIn" );

//===========================================================================
// Public Member Functions
//===========================================================================

//===========================================================================
// CGuiScreenMissionLoad::CGuiScreenMissionLoad
//===========================================================================
// Description: Constructor.
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
CGuiScreenMissionLoad::CGuiScreenMissionLoad
(
	Scrooby::Screen* pScreen,
	CGuiEntity* pParent
):   
    CGuiScreenMissionBase( pScreen, pParent, GUI_SCREEN_ID_MISSION_LOAD ),
    m_LoadIsDone( true ),
    m_loadingText( NULL ),
    m_elapsedIdleTime( 0 )
{
    ExtractNormalPositions();
    Scrooby::Group* loadCompleted = GetLoadCompletedGroup();
    g_LoadCompletedShow.SetDrawable( loadCompleted );

    g_LoadCompletedTransitionIn.SetDrawable( loadCompleted );
    g_LoadCompletedTransitionIn.SetStartColour( tColour( 255, 255, 255, 0   ) );
    g_LoadCompletedTransitionIn.SetEndColour  ( tColour( 255, 255, 255, 255 ) );
    g_LoadCompletedTransitionIn.SetTimeInterval( TRANSITION_IN_TIME );
    g_LoadCompletedTransitionIn.Deactivate();
    WATCH( g_LoadCompletedTransitionIn, GetWatcherName() );

    g_LoadCompletedShow.        SetNextTransition( g_LoadCompletedTransitionIn  );
    g_LoadCompletedTransitionIn.SetNextTransition( NULL                         );

    AddTransition( g_LoadCompletedTransitionIn );

    AddListeners();

    // get loading text
    //
    Scrooby::Page* pPage = m_pScroobyScreen->GetPage( "LoadingText" );
    if( pPage != NULL )
    {
        m_loadingText = pPage->GetText( "Loading" );
        rAssert( m_loadingText != NULL );
        m_loadingText->SetVisible( false ); // hide by default
    }
}


//===========================================================================
// CGuiScreenMissionLoad::~CGuiScreenMissionLoad
//===========================================================================
// Description: Destructor.
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
CGuiScreenMissionLoad::~CGuiScreenMissionLoad()
{
    RemoveListeners();
    p3d::pddi->DrawSync();
}

//===========================================================================
// CGuiScreenMissionLoad::AddListeners
//===========================================================================
// Description: Adds all the listeners this class is ever going to need
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
void CGuiScreenMissionLoad::AddListeners()
{
    GetEventManager()->AddListener( this, EVENT_GUI_MISSION_LOAD_COMPLETE );
}

//===========================================================================
// CGuiScreenMissionLoad::ExtractNormalPositions
//===========================================================================
// Description: the default positions of the objects are taken out of scrooby
//              this function actually goes and gets them
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
void CGuiScreenMissionLoad::ExtractNormalPositions()
{
    if( s_NormalPositionsExtracted )
    {
        return;
    }
    s_NormalPositionsExtracted = true;

    // extract the position of the mission loading bitmap
    Scrooby::Drawable* missionStartBitmap = GetMissionStartBitmap();
    missionStartBitmap->GetOriginPosition(  g_BitmapPositionX, g_BitmapPositionY );
    missionStartBitmap->GetBoundingBoxSize( g_BitmapSizeX,     g_BitmapSizeY     );

    // extract the position of the title
    Scrooby::Text* text = GetTitleText();
    text->GetOriginPosition( g_TitlePositionX, g_TitlePositionY );

    Scrooby::Text* info = GetMissionInfoText();
    info->GetBoundingBoxSize( g_InfoSizeX, g_InfoSizeY );
    info->GetBoundingBoxCenter( g_InfoCenterX, g_InfoCenterY );

    if( m_buttonIcons[ BUTTON_ICON_ACCEPT ] != NULL )
    {
        m_buttonIcons[ BUTTON_ICON_ACCEPT ]->GetBoundingBox(
            g_ContinueMinX, g_ContinueMinY, g_ContinueMaxX, g_ContinueMaxY );
    }
}

//===========================================================================
// CGuiScreenMissionLoad::HandleEvent
//===========================================================================
// Description: 
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
void
CGuiScreenMissionLoad::HandleEvent( EventEnum id, void* pEventData )
{
    if( id == EVENT_GUI_MISSION_LOAD_COMPLETE )
    {
        // mission load completed, show "Press Start" message
        //
        m_LoadIsDone = true;
        g_LoadCompletedShow.Activate();

        Mission* currentMission = GetGameplayManager()->GetCurrentMission();
        rAssert( currentMission != NULL );
        if( currentMission->IsWagerMission() )
        {
            this->UpdateGamblingInfo();
        }

        // hide loading text
        //
        if( m_loadingText != NULL )
        {
            m_loadingText->SetVisible( false );
        }
    }
}

//===========================================================================
// CGuiScreenMissionSuccess::HandleMessage
//===========================================================================
// Description: Handles messages, and passes them up the hierarchy when done
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
void CGuiScreenMissionLoad::HandleMessage
(
	eGuiMessage message, 
	unsigned int param1,
	unsigned int param2 
)
{
    // General rule for every mission briefing, however it is
    // entered (mission start, retry after failing, or coming back
    // after cancelling): the info text stays in the wide layout
    // justified inside the frame, with Continue below it. Applying
    // it only in InitIntro was not enough -- on re-entry the text
    // came back as a narrow centred column touching Continue --
    // so re-apply the same idempotent layout on every update.
    if( message == GUI_MSG_UPDATE )
    {
        Mission* currentMission = GetGameplayManager()->GetCurrentMission();
        if( currentMission == NULL || !currentMission->IsWagerMission() )
        {
            InitPositionsNormal();
        }
    }

    if( m_state == GUI_WINDOW_STATE_RUNNING )
    {
        switch( message )
        {
            case GUI_MSG_UPDATE:
            {
                m_elapsedIdleTime += param1;

                if( m_loadingText != NULL && !m_LoadIsDone )
                {
                    // blink loading text if idling here on this screen to satisfy
                    // TRC/TCR requirements
                    //
                    const unsigned int BLINKING_PERIOD = 250;
                    bool isBlinked = GuiSFX::Blink( m_loadingText,
                                                    static_cast<float>( m_elapsedIdleTime ),
                                                    static_cast<float>( BLINKING_PERIOD ) );
                    if( isBlinked )
                    {
                        m_elapsedIdleTime %= BLINKING_PERIOD;
                    }
                }

                break;
            }
            case GUI_MSG_CONTROLLER_SELECT:
            {
                if( m_LoadIsDone && this->IsButtonVisible( BUTTON_ICON_ACCEPT ) )
                {
                    SetPlayAnimatedCamera( true );

                    // resume game and start mission
                    //
                   

                    m_pParent->HandleMessage( GUI_MSG_RESUME_INGAME );

                    // trigger this event ONLY for wager race missions
                    //
                    Mission* currentMission = GetGameplayManager()->GetCurrentMission();
                    rAssert( currentMission != NULL );
                    if( currentMission->IsWagerMission() )
                    {
                        GetEventManager()->TriggerEvent( EVENT_ATTEMPT_TO_ENTER_GAMBLERACE );
                    }

                    GetEventManager()->TriggerEvent( EVENT_FE_CONTINUE );
                    GetEventManager()->TriggerEvent( EVENT_MISSION_BRIEFING_ACCEPTED );
                }
                break;
            }
            case GUI_MSG_CONTROLLER_BACK:
            {
                if( m_LoadIsDone && this->IsButtonVisible( BUTTON_ICON_BACK ) )
                {
                    // resume game and abort mission
                    //
                    SetPlayAnimatedCamera( false );
                    AnimatedCam::SetCamera( "" );
                    m_pParent->HandleMessage( GUI_MSG_RESUME_INGAME, ON_HUD_ENTER_ABORT_MISSION );
                    
                    GetEventManager()->TriggerEvent(EVENT_USER_CANCEL_MISSION_BRIEFING);
                    GetEventManager()->TriggerEvent( EVENT_FE_CANCEL );
                }
                break;
            }
            default:
            {
                break;
            }
        }
    }
    CGuiScreenMissionBase::HandleMessage( message, param1, param2 );
}

//===========================================================================
// CGuiScreenMissionLoad::InitializePermanentVariables
//===========================================================================
// Description: Stuff that goes into permanent memory gets initialized in 
//              here
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
void CGuiScreenMissionLoad::InitializePermanentVariables()
{
    p3d::inventory->AddSection( "DynamicHud" );
}

//===========================================================================
// CGuiScreenMissionLoad::InitIntro
//===========================================================================
// Description: 
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
void CGuiScreenMissionLoad::InitIntro()
{
    CGuiScreenMissionBase::InitIntro();

    #if defined(RAD_ANDROID)
        TouchContextResolver::GetInstance().SetMissionBriefingActive( true );
    #endif

    Scrooby::Text* missionTitle = GetTitleText();
    rAssert( missionTitle != NULL );

#ifdef MISSION_TITLE_ALL_CAPS
    // convert mission title to all caps
    //
    HeapMgr()->PushHeap( GMA_LEVEL_HUD );

    UnicodeString unicodeString;
    unicodeString.ReadUnicode( missionTitle->GetStringBuffer() );
    p3d::UnicodeStrUpr( unicodeString.GetBuffer() );

    missionTitle->SetString( missionTitle->GetIndex(), unicodeString );

    HeapMgr()->PopHeap( GMA_LEVEL_HUD );
#endif // MISSION_TITLE_ALL_CAPS

    //
    // Turn on the titles
    //
    missionTitle->SetVisible( true );
    GetMissionInfoText()->SetVisible( true );

    Scrooby::Group* loadCompleted = GetLoadCompletedGroup();
    loadCompleted->SetVisible( false );
    m_LoadIsDone = false;

    if( m_loadingText != NULL )
    {
        // hide loading text
        //
        m_loadingText->SetVisible( false );

        this->SetAlphaForLayers( 1.0f, m_foregroundLayers, m_numForegroundLayers );
    }

    m_elapsedIdleTime = 0;

    //
    // is this a normal mission or a wager mission
    //
    Mission* currentMission = GetGameplayManager()->GetCurrentMission();
    rAssert( currentMission != NULL );
    if( currentMission->IsWagerMission() )
    {
        InitPositionsWager();
    }
    else
    {
        s_BriefingLayoutLogged = false;
        InitPositionsNormal();
    }

    // only show "cancel" button for wager missions
    //
    this->SetButtonVisible( BUTTON_ICON_BACK, currentMission->IsWagerMission() );
}

//===========================================================================
// CGuiScreenMissionLoad::InitOutro
//===========================================================================
// Description: 
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
void CGuiScreenMissionLoad::InitOutro()
{
    #if defined(RAD_ANDROID)
        TouchContextResolver::GetInstance().SetMissionBriefingActive( false );
    #endif
    CGuiScreenMissionBase::InitOutro();
    rWarning( m_LoadIsDone );
    m_LoadIsDone = false;

    if( m_loadingText != NULL )
    {
        // hide loading text
        //
        m_loadingText->SetVisible( false );
    }
}

//===========================================================================
// CGuiScreenMissionLoad::InitPositionsNormal
//===========================================================================
// Description: Move scroobyelements to where they need to be for normal
//              missions
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
void CGuiScreenMissionLoad::InitPositionsNormal()
{
    Scrooby::BoundedDrawable* missionStart = GetMissionStartBitmap();
    missionStart->SetPosition       ( g_BitmapPositionX, g_BitmapPositionY );
    missionStart->SetBoundingBoxSize( g_BitmapSizeX,     g_BitmapSizeY     );

    Scrooby::Text* title = GetTitleText();
#ifndef RAD_WIN32  // temp fix.
    title->SetPosition( g_TitlePositionX, g_TitlePositionY );
#endif

    Scrooby::Text* info = GetMissionInfoText();
    info->SetHorizontalJustification( Scrooby::Center );
    info->SetTextMode( Scrooby::TEXT_WRAP );

    // Match the PC briefing exactly, generally for every mission.
    // PC fonts are twice as big as the authored layout: on Win32
    // FeText stretches the wrap box 2x (480 -> 960 in a 640-wide
    // project) so lines break after ~37 chars, centred in the
    // frame, with Continue at its authored lower-left spot. This
    // port runs the PC assets without RAD_WIN32, and the wrap
    // threshold also drifts with the current Scrooby project's
    // resolution (frontend vs ingame), which is why the same box
    // gave wide lines on mission start and a narrow column after
    // failing/cancelling. Derive the box width from the live
    // project resolution so the measured line width is always the
    // PC one: wrap when rawWidth > 1.5 * authoredInfoWidth,
    // whatever project is current. Centre on the authored info
    // centre; do not move Continue from its authored position.
    float screenW = Scrooby::App::GetInstance()->GetScreenWidth();
    float screenH = Scrooby::App::GetInstance()->GetScreenHeight();
    int infoWidth = g_InfoSizeX * 2;
    if( screenW > 0.0f && screenH > 0.0f )
    {
        infoWidth = static_cast<int>( 1.5f * g_InfoSizeX * screenW / screenH );
    }
    if( !s_BriefingLayoutLogged )
    {
        s_BriefingLayoutLogged = true;
        int curWidth = 0;
        int curHeight = 0;
        info->GetBoundingBoxSize( curWidth, curHeight );
        GameLog::Logf( "Briefing",
            "PC layout: infoWidth=%d (box was %dx%d) screen=%.0fx%.0f bitmap=%dx%d at %d,%d authoredInfo=%dx%d center=%d,%d",
            infoWidth, curWidth, curHeight, screenW, screenH,
            g_BitmapSizeX, g_BitmapSizeY, g_BitmapPositionX, g_BitmapPositionY,
            g_InfoSizeX, g_InfoSizeY, g_InfoCenterX, g_InfoCenterY );
    }
    info->SetBoundingBoxSize( infoWidth, g_InfoSizeY );
    info->SetPositionOfCenter( g_InfoCenterX, g_InfoCenterY );

    // Continue stays where the authored layout puts it (lower
    // left, below the text), as on PC.
    Scrooby::Group* continueGroup = m_buttonIcons[ BUTTON_ICON_ACCEPT ];
    if( continueGroup != NULL )
    {
        continueGroup->ResetTransformation();
    }
}

//===========================================================================
// CGuiScreenMissionLoad::InitPositionsWager
//===========================================================================
// Description: Move scrooby elements to where they need to be for wager
//              missions
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
void CGuiScreenMissionLoad::InitPositionsWager()
{
    Scrooby::BoundedDrawable* missionStart = GetMissionStartBitmap();
    missionStart->SetPosition(        g_BitmapPositionWagerX, g_BitmapPositionWagerY );
    missionStart->SetBoundingBoxSize( g_BitmapSizeWagerX,     g_BitmapSizeWagerY     );

    Scrooby::Text* title = GetTitleText();
    title->SetPosition( g_TitlePositionWagerX, g_TitlePositionWagerY );

    // turn on the flag bitmap
    Scrooby::Drawable* flag = GetFlag();
    flag->SetVisible( true );

    Scrooby::Text* info = GetMissionInfoText();
    info->SetHorizontalJustification( Scrooby::Left );
}

//===========================================================================
// CGuiScreenMissionLoad::RemoveListeners
//===========================================================================
// Description: removes all the listeners that have been set up in this class
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
void CGuiScreenMissionLoad::RemoveListeners()
{
}

//---------------------------------------------------------------------
// Private Functions
//---------------------------------------------------------------------

