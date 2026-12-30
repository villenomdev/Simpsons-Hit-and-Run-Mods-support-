//===========================================================================
// Copyright (C) 2003 Radical Entertainment Ltd.  All rights reserved.
//
// Authors:     Tony Chu
//
// Revisions	Date		Author		Revision
//                  2003/02/26	TChu		Created
//
//===========================================================================

//===========================================================================
// Includes
//===========================================================================

#include <presentation/gui/guitextbible.h>

#include <App.h>
#include <TextBible.h>
#include <raddebug.hpp>

#include <sound/soundmanager.h>

#include <debug/gamelog.h>
#include <mission/gameplaymanager.h>
#include <mission/mission.h>

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <map>
#include <set>
#include <string>
#include <vector>

extern bool radSdlDriveFindModFile( const char* rawFileName, char* outPath, size_t outSize );
extern bool radSdlDriveFindModFileForSlot( int slot, const char* rawFileName, char* outPath, size_t outSize );

Scrooby::TextBible* CGuiTextBible::s_textBible = NULL;
Scrooby::XLLanguage CGuiTextBible::s_currentLanguage = Scrooby::XL_ENGLISH;

//===========================================================================
// Mod CustomText support (Lucas' Mod Launcher "CustomText" hack)
//
// Mods such as Cops in Springfield ship a CustomText.ini at the mod root:
//   [CustomText]            global overrides, keyed by full text-bible ID
//                           (e.g. MISSION_TITLE_L1_M1, MISSION_INFO_L1_M1)
//   [CustomTextL1M1]        per-mission overrides, keyed by the short ID
//                           the game asks for while that mission is active
//                           (e.g. MISSION_OBJECTIVE_02, INGAME_MESSAGE_00,
//                           MISSION_FAILED_*, CARD_HINT)
//   [Variables]             misc values (card titles/descriptions, ...)
//
// Without this, every briefing/objective string falls back to the vanilla
// text bible, so e.g. Cops mission m1 shows the vanilla "S-M-R-T" briefing
// and "GET INTO THE VEHICLE" objective instead of its own text.
//
// The lookup is consulted from CGuiTextBible::GetLocalizedText below and
// from Scrooby's FeTextBible::GetWChar(const char*) (briefing/HUD page
// text), via the ModCustomTextLookup() entry point at the bottom.
//===========================================================================

namespace
{

typedef std::vector< unsigned short > CustomTextString;
typedef std::map< std::string, CustomTextString > CustomTextSection;
typedef std::map< std::string, CustomTextSection > CustomTextFile;

CustomTextFile s_customText[ 2 ];
std::string s_customTextPath[ 2 ];
bool s_customTextLoaded = false;
int s_customTextRetryCounter = 0;
std::set< std::string > s_customTextLogged;

std::string ToUpper( const std::string& in )
{
    std::string out = in;
    for( size_t i = 0; i < out.size(); ++i )
    {
        out[ i ] = static_cast< char >( toupper( static_cast< unsigned char >( out[ i ] ) ) );
    }
    return out;
}

std::string Trim( const std::string& in )
{
    size_t begin = 0;
    while( begin < in.size() && ( in[ begin ] == ' ' || in[ begin ] == '\t' ||
                                  in[ begin ] == '\r' || in[ begin ] == '\n' ) )
    {
        ++begin;
    }
    size_t end = in.size();
    while( end > begin && ( in[ end - 1 ] == ' ' || in[ end - 1 ] == '\t' ||
                            in[ end - 1 ] == '\r' || in[ end - 1 ] == '\n' ) )
    {
        --end;
    }
    return in.substr( begin, end - begin );
}

// Convert an INI value to a NUL-terminated UTF-16 string, expanding the
// escape sequences Lucas' launcher supports in CustomText.ini values.
CustomTextString DecodeValue( const std::string& value )
{
    CustomTextString out;
    for( size_t i = 0; i < value.size(); ++i )
    {
        char c = value[ i ];
        if( c == '\\' && i + 1 < value.size() )
        {
            char next = value[ i + 1 ];
            if( next == 'n' )      { out.push_back( '\n' ); ++i; continue; }
            if( next == 't' )      { out.push_back( '\t' ); ++i; continue; }
            if( next == '\\' )     { out.push_back( '\\' ); ++i; continue; }
        }
        out.push_back( static_cast< unsigned char >( c ) );
    }
    out.push_back( 0 );
    return out;
}

bool ParseCustomTextFile( const char* iniPath, CustomTextFile& parsed )
{
    FILE* fp = fopen( iniPath, "r" );
    if( fp == NULL ) return false;
    std::string section;
    char line[ 4096 ];
    while( fgets( line, sizeof( line ), fp ) != NULL )
    {
        std::string text = Trim( line );
        if( text.empty() || text[ 0 ] == ';' || text[ 0 ] == '#' ) continue;
        if( text[ 0 ] == '[' )
        {
            size_t close = text.find( ']' );
            if( close != std::string::npos ) section = ToUpper( Trim( text.substr( 1, close - 1 ) ) );
            continue;
        }
        size_t eq = text.find( '=' );
        if( eq == std::string::npos || section.empty() ) continue;
        std::string key = ToUpper( Trim( text.substr( 0, eq ) ) );
        std::string value = Trim( text.substr( eq + 1 ) );
        if( !key.empty() ) parsed[ section ][ key ] = DecodeValue( value );
    }
    fclose( fp );
    return true;
}

void LoadCustomText()
{
    // Load BOTH mods' CustomText.ini (each slot resolved on its own,
    // including its redirections/handlers); lookup checks the
    // title/info remap in both mods first, then the remaining chain
    // per mod, overlay first, so a companion without text does not
    // hide the main mod's strings and a base global key cannot beat
    // an overlay per-mission key.
    bool any = false;
    for( int slot = 0; slot < 2; ++slot )
    {
        char iniPath[ 1024 ];
        if( !radSdlDriveFindModFileForSlot( slot, "CustomText.ini", iniPath, sizeof( iniPath ) ) )
        {
            s_customText[ slot ].clear();
            s_customTextPath[ slot ].clear();
            continue;
        }
        if( s_customTextPath[ slot ] == iniPath && !s_customText[ slot ].empty() )
        {
            any = true;
            continue;
        }
        CustomTextFile parsed;
        if( !ParseCustomTextFile( iniPath, parsed ) )
        {
            s_customText[ slot ].clear();
            s_customTextPath[ slot ].clear();
            continue;
        }
        s_customText[ slot ] = parsed;
        s_customTextPath[ slot ] = iniPath;
        any = true;
        int total = 0;
        for( CustomTextFile::const_iterator it = s_customText[ slot ].begin();
             it != s_customText[ slot ].end(); ++it )
            total += static_cast< int >( it->second.size() );
        GameLog_Recordf( "CustomText", "Loaded mod %d: %d strings in %d sections from '%s'",
                         slot + 1, total, static_cast< int >( s_customText[ slot ].size() ), iniPath );
    }
    s_customTextLoaded = any;
    if( any ) s_customTextLogged.clear();
}

const CustomTextString* FindInSection( int slot, const std::string& section,
                                       const std::string& key )
{
    CustomTextFile::const_iterator sec = s_customText[ slot ].find( section );
    if( sec == s_customText[ slot ].end() )
    {
        return NULL;
    }
    CustomTextSection::const_iterator it = sec->second.find( key );
    if( it == sec->second.end() )
    {
        return NULL;
    }
    return &it->second;
}

bool HasSection( int slot, const std::string& section )
{
    return s_customText[ slot ].find( section ) != s_customText[ slot ].end();
}

// Bonus/street-race missions do not use their script name in the
// [CustomText] title/info keys; Cops in Springfield numbers them as
// regular missions (sr1 -> M8, sr2 -> M9, sr3 -> M10, bm1 -> M12).
std::string TitleMissionSuffix( const std::string& missionName )
{
    if( missionName == "SR1" ) return "M8";
    if( missionName == "SR2" ) return "M9";
    if( missionName == "SR3" ) return "M10";
    if( missionName == "BM1" ) return "M12";
    return missionName;
}

void LogLookupOnce( const std::string& key, int level, const std::string& mission,
                    const char* result )
{
    if( s_customTextLogged.size() >= 200 )
    {
        return;
    }
    std::string id = key + "|" + mission + "|" + result;
    if( s_customTextLogged.insert( id ).second )
    {
        GameLog_Recordf( "CustomText", "key='%s' level=%d mission='%s' -> %s",
                         key.c_str(), level, mission.c_str(), result );
    }
}

} // anonymous namespace

extern "C" void ModCustomTextReset()
{
    s_customText[ 0 ].clear();
    s_customText[ 1 ].clear();
    s_customTextPath[ 0 ].clear();
    s_customTextPath[ 1 ].clear();
    s_customTextLoaded = false;
    s_customTextRetryCounter = 0;
    s_customTextLogged.clear();
}

// Returns a pointer to a stable, NUL-terminated UTF-16 override string for
// the given text-bible key, or NULL if the active mod does not override it.
unsigned short* ModCustomTextLookup( const char* key )
{
    if( key == NULL || key[ 0 ] == '\0' )
    {
        return NULL;
    }

    if( !s_customTextLoaded )
    {
        // The mod config may not be applied yet on the very first lookups;
        // retry occasionally instead of giving up for the whole session.
        if( ( s_customTextRetryCounter++ % 300 ) == 0 )
        {
            LoadCustomText();
        }
        if( !s_customTextLoaded )
        {
            return NULL;
        }
    }

    const std::string upperKey = ToUpper( key );

    // Current mission context (name is the script name: m0, m1, sr1, ...).
    std::string missionName;
    int level = 1;
    GameplayManager* gpm = GetGameplayManager();
    if( gpm != NULL )
    {
        level = static_cast< int >( gpm->GetCurrentLevelIndex() ) + 1;
        Mission* mission = gpm->GetCurrentMission();
        if( mission != NULL && mission->GetName() != NULL )
        {
            missionName = ToUpper( mission->GetName() );
        }
    }

    const CustomTextString* found = NULL;
    const char* result = "miss (vanilla text)";

    // Title/info remap first, overlay then base: it must win over an
    // exact-key hit in EITHER mod, not only in its own.
    for( int slot = 1; slot >= 0 && found == NULL; --slot )
    {
    // 1. Briefing title/info: the page asks for a vanilla key such as
    //    MISSION_TITLE_L2_M2 (the index math does not match mod mission
    //    numbering); substitute the active mission's own title. This must
    //    win over the exact-key hit below, because the requested key may
    //    itself exist in [CustomText] for a different mission. In the
    //    frontend mission gallery there is no current mission, so exact
    //    keys are used there as intended.
    if( !missionName.empty() &&
        ( upperKey.compare( 0, 14, "MISSION_TITLE_" ) == 0 ||
          upperKey.compare( 0, 13, "MISSION_INFO_" ) == 0 ) )
    {
        const bool isTitle = ( upperKey.compare( 0, 14, "MISSION_TITLE_" ) == 0 );
        const std::string prefix = isTitle ? "MISSION_TITLE_L" : "MISSION_INFO_L";
        const std::string suffix = TitleMissionSuffix( missionName );
        char candidate[ 64 ];
        // Prefer the current level, then L1, then L2 (mods commonly put
        // their campaign in the level01 slots).
        const int levelsToTry[ 3 ] = { level, 1, 2 };
        for( int i = 0; i < 3 && found == NULL; ++i )
        {
            if( i > 0 && levelsToTry[ i ] == level )
            {
                continue;
            }
            sprintf( candidate, "%s%d_%s", prefix.c_str(), levelsToTry[ i ],
                     suffix.c_str() );
            found = FindInSection( slot, "CUSTOMTEXT", candidate );
            if( found != NULL )
            {
                result = "hit [CustomText] title/info remap";
            }
        }
    }

    }

    for( int slot = 1; slot >= 0 && found == NULL; --slot )
    {

    // 2. Global override by full key: [CustomText] KEY=...
    if( found == NULL )
    {
        found = FindInSection( slot, "CUSTOMTEXT", upperKey );
        if( found != NULL )
        {
            result = "hit [CustomText]";
        }
    }

    // 3. Per-mission section: [CustomTextL1M1] MISSION_OBJECTIVE_02=...
    if( found == NULL && !missionName.empty() )
    {
        char section[ 64 ];
        sprintf( section, "CUSTOMTEXTL%d%s", level, missionName.c_str() );
        found = FindInSection( slot, section, upperKey );
        if( found != NULL )
        {
            result = "hit per-mission section";
        }
        else if( !HasSection( slot, section ) )
        {
            // Campaign mods live in the level01 slots even when the save
            // sits on a later level; only fall back when this level has
            // no section for the mission at all (finale missions in L2
            // keep their own sections).
            const int otherLevel = ( level == 1 ) ? 2 : 1;
            sprintf( section, "CUSTOMTEXTL%d%s", otherLevel, missionName.c_str() );
            found = FindInSection( slot, section, upperKey );
            if( found != NULL )
            {
                result = "hit per-mission section (other level)";
            }
        }
    }

    // 3b. Sunday-drive intro missions (M0SD, M1SD, ...) share the text
    // section of their base mission: [CustomTextL1M0] serves M0SD too.
    if( found == NULL && missionName.size() > 2 &&
        missionName.compare( missionName.size() - 2, 2, "SD" ) == 0 )
    {
        const std::string baseMission =
            missionName.substr( 0, missionName.size() - 2 );
        char section[ 64 ];
        sprintf( section, "CUSTOMTEXTL%d%s", level, baseMission.c_str() );
        found = FindInSection( slot, section, upperKey );
        if( found != NULL )
        {
            result = "hit per-mission section (SD base mission)";
        }
        else if( !HasSection( slot, section ) )
        {
            const int otherLevel = ( level == 1 ) ? 2 : 1;
            sprintf( section, "CUSTOMTEXTL%d%s", otherLevel,
                     baseMission.c_str() );
            found = FindInSection( slot, section, upperKey );
            if( found != NULL )
            {
                result = "hit per-mission section (SD base, other level)";
            }
        }
    }

    // 4. [Variables] fallback (card titles/descriptions and similar).
    if( found == NULL )
    {
        found = FindInSection( slot, "VARIABLES", upperKey );
        if( found != NULL )
        {
            result = "hit [Variables]";
        }
    }

    }

    LogLookupOnce( upperKey, level, missionName, result );

    if( found == NULL || found->empty() )
    {
        return NULL;
    }
    return const_cast< unsigned short* >( &( *found )[ 0 ] );
}

//===========================================================================
// Public Member Functions
//==========================================================================

CGuiTextBible::CGuiTextBible()
{
}

CGuiTextBible::~CGuiTextBible()
{
    s_textBible = NULL;
}

void
CGuiTextBible::SetTextBible( const char* textBible )
{
    rAssert( textBible != NULL );
    s_textBible = Scrooby::App::GetInstance()->GetTextBible( textBible );
}

P3D_UNICODE*
CGuiTextBible::GetLocalizedText( const char* stringID )
{
    rAssert( stringID != NULL );

    // Mod CustomText override wins over the vanilla text bible.
    unsigned short* customText = ModCustomTextLookup( stringID );
    if( customText != NULL )
    {
        return static_cast< P3D_UNICODE* >( customText );
    }

    rAssert( s_textBible != NULL );
    if( s_textBible == NULL )
    {
        return NULL;
    }

    P3D_UNICODE* localizedText = static_cast<P3D_UNICODE*>( s_textBible->GetWChar( stringID ) );

    return localizedText;
}

void
CGuiTextBible::SetCurrentLanguage( const Scrooby::XLLanguage language )
{
    Scrooby::App::GetInstance()->SetLocalizationLanguage( language );

    s_currentLanguage = language;

    GetSoundManager()->SetDialogueLanguage( language );
}

Scrooby::XLLanguage
CGuiTextBible::GetCurrentLanguage()
{
    return s_currentLanguage;
}

bool CGuiTextBible::IsTextBibleLoaded()
{
    return s_textBible != NULL;
}
