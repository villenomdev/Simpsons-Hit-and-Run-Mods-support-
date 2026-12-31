//=============================================================================
// Copyright (c) 2002 Radical Games Ltd.  All rights reserved.
//=============================================================================


//=============================================================================
//
// File:        sdldrive.cpp
//
// Subsystem:   Radical Drive System
//
// Description:	This file contains the implementation of the radSdlDrive class.
//
// Revisions:
//
// Notes:       We keep a serial number when the first file is opened. Then if the
//              media is removed, we don't allow ops until the original serial number
//              is detected, or all files are closed.
//=============================================================================

//=============================================================================
// Include Files
//=============================================================================

#include "pch.hpp"
#include <algorithm>
#include <limits.h>
#include "sdldrive.hpp"
#include <string>
#include <SDL.h>
#if SDL_MAJOR_VERSION < 3
#ifdef WIN32
#include <direct.h>
#else
#include <unistd.h>
#endif
#endif

#ifdef RAD_ANDROID
#include <android/log.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>     // strerror()
#include <sys/stat.h>   // stat()
#include <SDL_system.h>
#include <dirent.h>
#include <vector>
#include <unordered_set>
#include <unordered_map>
#include <cctype>
#include <strings.h>
#include <fnmatch.h>
#include <fstream>
#include <algorithm>
#include "modloader_lua.hpp"
#include "mod_archive.hpp"
#include "mod_manager.hpp"
#include "ogg_transcoder.hpp"
#endif



#if defined(RAD_ANDROID)
    typedef void (*RadSdlDriveLogHookFn)( const char* tag, const char* message );
    static RadSdlDriveLogHookFn s_pRadSdlDriveLogHook = NULL;

    extern "C" void RadSdlDrive_SetLogHook( RadSdlDriveLogHookFn hook )
    {
        s_pRadSdlDriveLogHook = hook;
    }

    extern "C" void RadSdlDrive_LogFileNotFound( const char* fileName )
    {
        if( s_pRadSdlDriveLogHook != NULL && fileName != NULL )
        {
            char failBuf[ 512 ];
            snprintf( failBuf, sizeof( failBuf ), "File not found on disk or in RCF: '%s'", fileName );
            s_pRadSdlDriveLogHook( "FileIO", failBuf );
        }
    }

    static void SdlDriveLog( const char* fmt, ... )
    {
        char buffer[ 1024 ];
        va_list args;
        va_start( args, fmt );
        vsnprintf( buffer, sizeof( buffer ), fmt, args );
        va_end( args );

        __android_log_print( ANDROID_LOG_INFO, "SimpsonsHitAndRun", "%s", buffer );
        if( s_pRadSdlDriveLogHook != NULL )
        {
            s_pRadSdlDriveLogHook( "Mods", buffer );
        }
    }
    // Bridge for modloader_lua.cpp so Lua handler errors reach gamelog.txt,
    // not only logcat.
    extern "C" void RadSdlDrive_LogModMessage( const char* fmt, ... )
    {
        char buffer[ 1024 ];
        va_list args;
        va_start( args, fmt );
        vsnprintf( buffer, sizeof( buffer ), fmt, args );
        va_end( args );

        __android_log_print( ANDROID_LOG_INFO, "SimpsonsModsLua", "%s", buffer );
        if( s_pRadSdlDriveLogHook != NULL )
        {
            s_pRadSdlDriveLogHook( "Mods", buffer );
        }
    }
    #define LOGI(...) SdlDriveLog(__VA_ARGS__)
    #define LOGE(...) SdlDriveLog(__VA_ARGS__)
    extern "C" __attribute__((weak)) void ModCustomTextReset();
#else
    #define LOGI(...) ((void)0)
    #define LOGE(...) ((void)0)
#endif

#ifdef RAD_ANDROID
static void LogPathStatus(const char* label, const char* path)
{
    struct stat st;
    int s = stat(path, &st);
    if (s == 0) {
        LOGI("%s: stat('%s') OK isDir=%d size=%lld",
             label, path, S_ISDIR(st.st_mode) ? 1 : 0, (long long)st.st_size);
    } else {
        LOGI("%s: stat('%s') FAIL errno=%d (%s)",
             label, path, errno, strerror(errno));
    }
}

//=============================================================================
// Android Mod Loader Subsystem & Fallback Paths
//=============================================================================
static bool s_ModsEnabled = true;
static char s_ModsDirectory[512] = "/storage/emulated/0/Simpsons Hit and Run/mods";
static char s_ActiveMods[2][256] = { "", "" };
static char s_MainGameDir[512] = "";
static char s_FallbackGameDir[512] = "";
static std::vector<std::string> s_DiscoveredModFoldersPrimary;
static std::vector<std::string> s_DiscoveredModFoldersFallback;
static bool s_PrimaryModFoldersScanned = false;
static bool s_FallbackModFoldersScanned = false;

struct ModPathRedirection
{
    std::string pattern;
    std::string target;
    int ownerSlot;
};
struct ModOccludedPath
{
    std::string path;
    int ownerSlot;
};

static std::vector<ModPathRedirection> s_ModPathRedirections;
static std::vector<ModOccludedPath> s_ModOccludedPaths;
static std::vector<std::string> s_ParsedIniPaths;
static bool s_ModIniParsed = false;
static int s_ModIniScanAttempts = 0;

static std::string Trim( const std::string& str )
{
    size_t first = str.find_first_not_of( " \t\r\n" );
    if( first == std::string::npos ) return "";
    size_t last = str.find_last_not_of( " \t\r\n" );
    return str.substr( first, ( last - first + 1 ) );
}

static std::string NormalizeModPath( const std::string& p )
{
    std::string res;
    res.reserve( p.size() );
    for( size_t i = 0; i < p.size(); ++i )
    {
        char c = p[i];
        if( c == '\\' ) c = '/';
        if( c == '/' )
        {
            if( !res.empty() && res.back() == '/' )
            {
                continue; // collapse consecutive slashes (e.g. \\ or //)
            }
        }
        res.push_back( c );
    }
    while( !res.empty() && ( res.front() == '/' || res.front() == '.' ) )
    {
        res.erase( 0, 1 );
    }
    while( !res.empty() && res.back() == '/' )
    {
        res.pop_back();
    }
    return res;
}

static void ParseCustomFilesIni( int slot, const char* iniPath )
{
    // Dedupe per owner slot: the same ini path reachable for both
    // slots must register its rules for each owner, not only slot 1.
    char key[1100];
    snprintf( key, sizeof(key), "%d|%s", slot, iniPath );
    for( size_t i = 0; i < s_ParsedIniPaths.size(); ++i )
        if( s_ParsedIniPaths[i] == key ) return;
    s_ParsedIniPaths.push_back( key );
    std::ifstream file( iniPath );
    if( !file.is_open() )
    {
        return;
    }

    std::string line;
    int currentSection = 0; // 1: PathRedirections, 2: Miscellaneous, 3: PathHandlers

    while( std::getline( file, line ) )
    {
        std::string trimmed = Trim( line );
        if( trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#' )
        {
            continue;
        }

        if( trimmed[0] == '[' && trimmed[trimmed.size() - 1] == ']' )
        {
            std::string sectionName = trimmed.substr( 1, trimmed.size() - 2 );
            if( strcasecmp( sectionName.c_str(), "PathRedirections" ) == 0 )
            {
                currentSection = 1;
            }
            else if( strcasecmp( sectionName.c_str(), "Miscellaneous" ) == 0 )
            {
                currentSection = 2;
            }
            else if( strcasecmp( sectionName.c_str(), "PathHandlers" ) == 0 )
            {
                currentSection = 3;
            }
            else
            {
                currentSection = 0;
            }
            continue;
        }

        if( currentSection == 1 ) // [PathRedirections]
        {
            size_t eqPos = trimmed.find( '=' );
            if( eqPos != std::string::npos )
            {
                std::string key = Trim( trimmed.substr( 0, eqPos ) );
                std::string val = Trim( trimmed.substr( eqPos + 1 ) );
                size_t cPos = val.find( ';' );
                if( cPos != std::string::npos ) val = Trim( val.substr( 0, cPos ) );
                cPos = val.find( '#' );
                if( cPos != std::string::npos ) val = Trim( val.substr( 0, cPos ) );

                if( !key.empty() && !val.empty() )
                {
                    ModPathRedirection red;
                    red.pattern = NormalizeModPath( key );
                    red.target = NormalizeModPath( val );
                    red.ownerSlot = slot;
                    s_ModPathRedirections.push_back( red );
                    LOGI("[Mods] Loaded redirection mod %d: '%s' -> '%s'", slot + 1, red.pattern.c_str(), red.target.c_str());
                }
            }
        }
        else if( currentSection == 2 ) // [Miscellaneous]
        {
            size_t eqPos = trimmed.find( '=' );
            if( eqPos != std::string::npos )
            {
                std::string key = Trim( trimmed.substr( 0, eqPos ) );
                std::string val = Trim( trimmed.substr( eqPos + 1 ) );
                size_t cPos = val.find( ';' );
                if( cPos != std::string::npos ) val = Trim( val.substr( 0, cPos ) );
                cPos = val.find( '#' );
                if( cPos != std::string::npos ) val = Trim( val.substr( 0, cPos ) );

                if( strcasecmp( key.c_str(), "OccludedPath" ) == 0 && !val.empty() )
                {
                    ModOccludedPath occ;
                    occ.path = NormalizeModPath( val );
                    occ.ownerSlot = slot;
                    s_ModOccludedPaths.push_back( occ );
                    LOGI("[Mods] Loaded occluded path mod %d: '%s'", slot + 1, occ.path.c_str());
                }
            }
        }
        else if( currentSection == 3 ) // [PathHandlers]
        {
            size_t eqPos = trimmed.find( '=' );
            if( eqPos != std::string::npos )
            {
                std::string key = Trim( trimmed.substr( 0, eqPos ) );
                std::string val = Trim( trimmed.substr( eqPos + 1 ) );
                size_t cPos = val.find( ';' );
                if( cPos != std::string::npos ) val = Trim( val.substr( 0, cPos ) );
                cPos = val.find( '#' );
                if( cPos != std::string::npos ) val = Trim( val.substr( 0, cPos ) );

                if( !key.empty() && !val.empty() )
                {
                    std::string pat = NormalizeModPath( key );
                    std::string script = NormalizeModPath( val );
                    ModLoaderLua::GetInstance().AddPathHandlerForSlot( slot, pat, script );
                    LOGI("[Mods] Loaded PathHandler mod %d: '%s' -> '%s'", slot + 1, pat.c_str(), script.c_str());
                }
            }
        }
    }
}

static bool CheckPathRedirectionForSlot( int slot, const char* cleanFileName, std::string& outRedirected )
{
    std::string current = cleanFileName;
    bool anyRedirected = false;

    for( int hop = 0; hop < 8; ++hop )
    {
        std::string norm = NormalizeModPath( current );
        bool hopFound = false;
        std::string nextTarget;

        for( size_t i = 0; i < s_ModPathRedirections.size(); ++i )
        {
            const auto& r = s_ModPathRedirections[i];
            if( r.ownerSlot != slot ) continue;
            if( strcasecmp( norm.c_str(), r.pattern.c_str() ) == 0 )
            {
                nextTarget = r.target;
                hopFound = true;
                break;
            }
            if( r.pattern.find( '*' ) != std::string::npos || r.pattern.find( '?' ) != std::string::npos )
            {
                if( fnmatch( r.pattern.c_str(), norm.c_str(), FNM_CASEFOLD ) == 0 )
                {
                    size_t patStar = r.pattern.find( '*' );
                    size_t tgtStar = r.target.find( '*' );
                    if( tgtStar == std::string::npos || patStar == std::string::npos )
                    {
                        nextTarget = r.target;
                        hopFound = true;
                        break;
                    }
                    std::string prefix = r.pattern.substr( 0, patStar );
                    std::string suffix = r.pattern.substr( patStar + 1 );
                    if( norm.size() >= prefix.size() + suffix.size() )
                    {
                        std::string matched = norm.substr( prefix.size(), norm.size() - prefix.size() - suffix.size() );
                        nextTarget = r.target.substr( 0, tgtStar ) + matched + r.target.substr( tgtStar + 1 );
                        hopFound = true;
                        break;
                    }
                }
            }
        }

        if( hopFound && nextTarget != current )
        {
            // If the original requested file is a .rsd (Radical Sound Data), but nextTarget is non-RSD (e.g. .ogg, .wav)
            // radsound cannot decode non-RSD formats. Redirecting extension to .rsd allows FindModFile to transcode on demand.
            auto EndsWithCaseInsensitive = [](const std::string& str, const std::string& suffix) -> bool {
                if (str.length() < suffix.length()) return false;
                return strcasecmp(str.c_str() + str.length() - suffix.length(), suffix.c_str()) == 0;
            };

            if (EndsWithCaseInsensitive(norm, ".rsd") && !EndsWithCaseInsensitive(nextTarget, ".rsd"))
            {
                if (EndsWithCaseInsensitive(nextTarget, ".ogg") || EndsWithCaseInsensitive(nextTarget, ".wav"))
                {
                    // Target is .ogg or .wav for an RSD request. Convert nextTarget extension to .rsd so FindModFile can locate the audio file and transcode on demand
                    size_t extDot = nextTarget.rfind('.');
                    std::string rsdTarget = nextTarget.substr(0, extDot) + ".rsd";
                    LOGI("[Mods] Redirecting RSD to audio target as RSD: '%s' -> '%s' (will transcode on demand)",
                         current.c_str(), rsdTarget.c_str());
                    nextTarget = rsdTarget;
                    current = nextTarget;
                    anyRedirected = true;
                    break;
                }
                else
                {
                    LOGI("[Mods] Bypassing redirection '%s' -> '%s' (non-RSD sound format not supported by radsound)",
                         current.c_str(), nextTarget.c_str());
                    break;
                }
            }

            current = nextTarget;
            anyRedirected = true;
        }
        else
        {
            break;
        }
    }

    if( anyRedirected )
    {
        outRedirected = current;
        return true;
    }
    return false;
}

static bool CheckPathRedirection( const char* cleanFileName, std::string& outRedirected )
{
    return CheckPathRedirectionForSlot( 1, cleanFileName, outRedirected ) ||
           CheckPathRedirectionForSlot( 0, cleanFileName, outRedirected );
}

static bool CheckModCandidate( const char* basePath, const char* subPath, const char* cleanFileName, char* outPath, size_t outSize );

static bool ScanModFolderForIni( int slot, const char* modsDir, const char* folder )
{
    if( modsDir == NULL || modsDir[0] == '\0' ) return false;
    char iniPath[1024];
    if( folder && folder[0] != '\0' )
    {
        if( CheckModCandidate( modsDir, folder, "CustomFiles.ini", iniPath, sizeof(iniPath) ) )
        {
            LOGI("[Mods] Found CustomFiles.ini: '%s'", iniPath);
            ParseCustomFilesIni( slot, iniPath );
            return true;
        }
        char subCustom[512];
        snprintf( subCustom, sizeof(subCustom), "%s/CustomFiles", folder );
        if( CheckModCandidate( modsDir, subCustom, "CustomFiles.ini", iniPath, sizeof(iniPath) ) )
        {
            LOGI("[Mods] Found CustomFiles/CustomFiles.ini: '%s'", iniPath);
            ParseCustomFilesIni( slot, iniPath );
            return true;
        }
        char nested[512];
        snprintf( nested, sizeof(nested), "%s/%s", folder, folder );
        if( CheckModCandidate( modsDir, nested, "CustomFiles.ini", iniPath, sizeof(iniPath) ) )
        {
            LOGI("[Mods] Found nested CustomFiles.ini: '%s'", iniPath);
            ParseCustomFilesIni( slot, iniPath );
            return true;
        }
        char nestedCustom[512];
        snprintf( nestedCustom, sizeof(nestedCustom), "%s/%s/CustomFiles", folder, folder );
        if( CheckModCandidate( modsDir, nestedCustom, "CustomFiles.ini", iniPath, sizeof(iniPath) ) )
        {
            LOGI("[Mods] Found nested CustomFiles/CustomFiles.ini: '%s'", iniPath);
            ParseCustomFilesIni( slot, iniPath );
            return true;
        }
    }
    else
    {
        if( CheckModCandidate( modsDir, NULL, "CustomFiles.ini", iniPath, sizeof(iniPath) ) )
        {
            LOGI("[Mods] Found root CustomFiles.ini: '%s'", iniPath);
            ParseCustomFilesIni( slot, iniPath );
            return true;
        }
        if( CheckModCandidate( modsDir, "CustomFiles", "CustomFiles.ini", iniPath, sizeof(iniPath) ) )
        {
            LOGI("[Mods] Found root CustomFiles/CustomFiles.ini: '%s'", iniPath);
            ParseCustomFilesIni( slot, iniPath );
            return true;
        }
    }
    return false;
}

static void EnsureModIniLoaded()
{
    if( s_ModIniParsed || !s_ModsEnabled ) return;
    bool complete = true;
    for( int slot = 0; slot < 2; ++slot )
    {
        if( s_ActiveMods[slot][0] == '\0' || strcasecmp( s_ActiveMods[slot], "none" ) == 0 ) continue;
        const char* effDir = ModManager::GetInstance().GetEffectiveActiveModDir( slot );
        if( effDir && effDir[0] != '\0' )
        {
            ScanModFolderForIni( slot, effDir, NULL );
        }
        else
        {
            // Effective dir not resolved yet (lookup raced config):
            // do not latch "parsed" or this mod's rules never load.
            // Per-slot dedupe makes the retry safe.
            complete = false;
        }
        ScanModFolderForIni( slot, s_ModsDirectory, s_ActiveMods[slot] );
    }
    s_ModIniParsed = complete;
}

static bool s_SafeFrontend = false;

// Safe Frontend means the whole vanilla menu: bypassing only the Scrooby
// project files (bootup/frontend.p3d) while still serving the mod's
// backend.p3d and resource/pure3d files (camset, character models) mixes
// vanilla pages with the mod's cameras/scene and breaks the new-game
// screen. Bypass the entire scrooby tree so pages and resources match.
static bool IsSafeFrontendAsset( const std::string& cleanName )
{
    static const char* kScroobyPrefix = "art/frontend/scrooby/";
    if( strncasecmp( cleanName.c_str(), kScroobyPrefix, strlen( kScroobyPrefix ) ) == 0 )
    {
        return true;
    }
    return strcasecmp( cleanName.c_str(), "art/frontend/frontend.p3d" ) == 0;
}

static bool SearchPlainLayer( int slot, const char* cname, char* outPath, size_t outSize );
static bool IsOccludedForLayer( int layer, const char* rawFileName );

static bool VanillaLooseExists( const char* cname )
{
    struct stat st;
    char candidate[1024];
    if( s_MainGameDir[0] != '\0' )
    {
        snprintf( candidate, sizeof(candidate), "%s/%s", s_MainGameDir, cname );
        if( stat( candidate, &st ) == 0 && !S_ISDIR( st.st_mode ) ) return true;
    }
    if( s_FallbackGameDir[0] != '\0' )
    {
        snprintf( candidate, sizeof(candidate), "%s/%s", s_FallbackGameDir, cname );
        if( stat( candidate, &st ) == 0 && !S_ISDIR( st.st_mode ) ) return true;
    }
    return false;
}

bool radSdlDriveGetRedirectedPath( const char* rawFileName, char* outRedirected, size_t outSize )
{
    if( !s_ModsEnabled || rawFileName == NULL || rawFileName[0] == '\0' || outRedirected == NULL || outSize == 0 )
    {
        return false;
    }

    EnsureModIniLoaded();

    if( s_SafeFrontend && IsSafeFrontendAsset( NormalizeModPath( rawFileName ) ) )
    {
        LOGI("[Mods] Safe Frontend: not redirecting menu asset '%s'", rawFileName);
        return false;
    }

    if( s_ModPathRedirections.empty() )
    {
        return false;
    }

    std::string redirected;
    if( CheckPathRedirection( rawFileName, redirected ) )
    {
        // The filesystem entry point rewrites the name before the
        // drive sees it, so a redirection to a target that exists
        // nowhere would lose the original file entirely. Keep the
        // original when it exists in a mod layer and the target
        // resolves in neither layer nor vanilla loose files. (A
        // target that only exists inside an RCF still redirects:
        // the original does not exist as a mod file then either,
        // in the usual camset-style case.)
        char probe[1024];
        std::string cleanOrig = NormalizeModPath( rawFileName );
        std::string cleanTgt = NormalizeModPath( redirected );
        bool targetExists = SearchPlainLayer( 1, cleanTgt.c_str(), probe, sizeof(probe) ) ||
                            SearchPlainLayer( 0, cleanTgt.c_str(), probe, sizeof(probe) ) ||
                            VanillaLooseExists( cleanTgt.c_str() );
        if( !targetExists &&
            ( SearchPlainLayer( 1, cleanOrig.c_str(), probe, sizeof(probe) ) ||
              SearchPlainLayer( 0, cleanOrig.c_str(), probe, sizeof(probe) ) ) )
        {
            LOGI("[Mods] Redirection '%s' -> '%s' target not found; keeping original", rawFileName, redirected.c_str());
            return false;
        }
        if( s_SafeFrontend && IsSafeFrontendAsset( NormalizeModPath( redirected ) ) )
        {
            LOGI("[Mods] Safe Frontend: not redirecting '%s' into menu asset '%s'", rawFileName, redirected.c_str());
            return false;
        }
        strncpy( outRedirected, redirected.c_str(), outSize - 1 );
        outRedirected[ outSize - 1 ] = '\0';
        LOGI("[Mods] radSdlDriveGetRedirectedPath: '%s' -> '%s'", rawFileName, outRedirected);
        return true;
    }

    return false;
}

// An occlusion blocks vanilla and every layer at or below its owner;
// a higher layer's own file still wins.
static bool IsOccludedForLayer( int layer, const char* rawFileName )
{
    if( !s_ModsEnabled || rawFileName == NULL || rawFileName[0] == '\0' ) return false;
    EnsureModIniLoaded();
    std::string norm = NormalizeModPath( rawFileName );
    for( size_t i = 0; i < s_ModOccludedPaths.size(); ++i )
    {
        const ModOccludedPath& occ = s_ModOccludedPaths[i];
        if( occ.ownerSlot < layer ) continue;
        if( strcasecmp( norm.c_str(), occ.path.c_str() ) == 0 ||
            fnmatch( occ.path.c_str(), norm.c_str(), FNM_CASEFOLD ) == 0 )
        {
            LOGI("[Mods] Occluded for layer %d: '%s' (mod %d matched '%s')",
                 layer + 1, rawFileName, occ.ownerSlot + 1, occ.path.c_str());
            return true;
        }
    }
    return false;
}

bool radSdlDriveIsOccluded( const char* rawFileName )
{
    if( !s_ModsEnabled || rawFileName == NULL || rawFileName[0] == '\0' ) return false;
    EnsureModIniLoaded();
    std::string cleanName = NormalizeModPath( rawFileName );
    if( s_SafeFrontend && IsSafeFrontendAsset( cleanName ) ) return false;
    if( !IsOccludedForLayer( -1, cleanName.c_str() ) ) return false;
    // A higher layer that actually provides the file (plain file, or
    // a redirection to an existing target) wins over a lower layer's
    // occlusion; only block when nothing above the occluder serves it.
    for( int slot = 1; slot >= 0; --slot )
    {
        if( IsOccludedForLayer( slot, cleanName.c_str() ) && slot == 1 )
        {
            // Overlay itself occludes: nothing above it can win.
            return true;
        }
        if( slot == 1 && IsOccludedForLayer( 0, cleanName.c_str() ) )
        {
            char probe[1024];
            if( SearchPlainLayer( 1, cleanName.c_str(), probe, sizeof(probe) ) )
                return false;
            std::string redirected;
            if( CheckPathRedirectionForSlot( 1, cleanName.c_str(), redirected ) )
            {
                std::string cleanTgt = NormalizeModPath( redirected );
                if( SearchPlainLayer( 1, cleanTgt.c_str(), probe, sizeof(probe) ) ||
                    SearchPlainLayer( 0, cleanTgt.c_str(), probe, sizeof(probe) ) ||
                    VanillaLooseExists( cleanTgt.c_str() ) )
                    return false;
            }
            return true;
        }
    }
    return true;
}

void radSdlDriveSetModsConfig( bool enabled, const char* modsDir, const char* activeMod, bool safeFrontend, const char* activeMod2 )
{
    const char* safeDir = ( modsDir != NULL ) ? modsDir : s_ModsDirectory;
    const char* safeMod = ( activeMod != NULL ) ? activeMod : s_ActiveMods[0];
    const char* safeMod2 = ( activeMod2 != NULL ) ? activeMod2 : s_ActiveMods[1];
    if( s_ModsEnabled == enabled && s_SafeFrontend == safeFrontend &&
        strcmp( s_ModsDirectory, safeDir ) == 0 &&
        strcmp( s_ActiveMods[0], safeMod ) == 0 &&
        strcmp( s_ActiveMods[1], safeMod2 ) == 0 )
    {
        return;
    }
    s_ModsEnabled = enabled;
    s_SafeFrontend = safeFrontend;
    if( modsDir != NULL && modsDir[0] != '\0' )
    {
        strncpy( s_ModsDirectory, modsDir, sizeof(s_ModsDirectory) - 1 );
        s_ModsDirectory[sizeof(s_ModsDirectory) - 1] = '\0';
    }
    if( activeMod != NULL )
    {
        strncpy( s_ActiveMods[0], activeMod, sizeof(s_ActiveMods[0]) - 1 );
        s_ActiveMods[0][sizeof(s_ActiveMods[0]) - 1] = '\0';
    }
    if( activeMod2 != NULL )
    {
        strncpy( s_ActiveMods[1], activeMod2, sizeof(s_ActiveMods[1]) - 1 );
        s_ActiveMods[1][sizeof(s_ActiveMods[1]) - 1] = '\0';
    }
    s_PrimaryModFoldersScanned = false;
    s_FallbackModFoldersScanned = false;
    s_ModIniParsed = false;
    s_ModIniScanAttempts = 0;
    s_ModPathRedirections.clear();
    s_ModOccludedPaths.clear();
    s_ParsedIniPaths.clear();
    if( ModCustomTextReset != NULL ) ModCustomTextReset();
    ModLoaderLua::GetInstance().Reset();
    bool anyMod = false;
    for( int slot = 0; slot < 2; ++slot )
        if( s_ActiveMods[slot][0] != '\0' && strcasecmp( s_ActiveMods[slot], "none" ) != 0 ) anyMod = true;
    if( s_ModsEnabled && anyMod )
    {
        const char* baseGameDir = ( s_MainGameDir[0] != '\0' ) ? s_MainGameDir : s_FallbackGameDir;
        ModLoaderLua::GetInstance().InitializeMods(
            ModManager::GetInstance().GetEffectiveActiveModDir( 0 ), s_ActiveMods[0],
            ModManager::GetInstance().GetEffectiveActiveModDir( 1 ), s_ActiveMods[1],
            baseGameDir );
    }
    LOGI("[Mods] Config updated: enabled=%d, dir='%s', active_mod='%s', active_mod_2='%s', safe_frontend=%d",
         s_ModsEnabled ? 1 : 0, s_ModsDirectory, s_ActiveMods[0], s_ActiveMods[1], s_SafeFrontend ? 1 : 0);
}

void radSdlDriveSetActiveMods( bool enabled, const char* modsDir, const char* activeMod, const char* activeMod2 )
{
    radSdlDriveSetModsConfig( enabled, modsDir, activeMod, s_SafeFrontend, activeMod2 );
}

static bool ResolveCaseInsensitiveRecursive( const std::string& currentDir, const std::string& remainingPath, std::string& outPath )
{
    if( remainingPath.empty() )
    {
        struct stat st;
        if( stat( currentDir.c_str(), &st ) == 0 && !S_ISDIR( st.st_mode ) )
        {
            outPath = currentDir;
            return true;
        }
        return false;
    }

    size_t nextSlash = remainingPath.find( '/' );
    std::string part = ( nextSlash == std::string::npos ) ? remainingPath : remainingPath.substr( 0, nextSlash );
    std::string nextRemaining = ( nextSlash == std::string::npos ) ? "" : remainingPath.substr( nextSlash + 1 );
    if( part.empty() || part == "." )
    {
        return ResolveCaseInsensitiveRecursive( currentDir, nextRemaining, outPath );
    }

    // 1. Direct exact match check first
    std::string exactPath = currentDir + "/" + part;
    struct stat st;
    if( stat( exactPath.c_str(), &st ) == 0 )
    {
        if( nextRemaining.empty() )
        {
            if( !S_ISDIR( st.st_mode ) )
            {
                outPath = exactPath;
                return true;
            }
        }
        else if( S_ISDIR( st.st_mode ) )
        {
            if( ResolveCaseInsensitiveRecursive( exactPath, nextRemaining, outPath ) )
            {
                return true;
            }
        }
    }

    // 2. Scan directory for case-insensitive matches (collect all candidates for backtracking)
    DIR* dir = opendir( currentDir.c_str() );
    if( !dir ) return false;

    std::vector<std::string> candidates;
    struct dirent* entry;
    while( ( entry = readdir( dir ) ) != NULL )
    {
        if( strcmp( entry->d_name, "." ) == 0 || strcmp( entry->d_name, ".." ) == 0 ) continue;
        if( strcasecmp( entry->d_name, part.c_str() ) == 0 )
        {
            // Avoid repeating exactPath if we already tested it and it failed
            if( exactPath != ( currentDir + "/" + entry->d_name ) )
            {
                candidates.push_back( entry->d_name );
            }
        }
    }
    closedir( dir );

    for( size_t i = 0; i < candidates.size(); ++i )
    {
        std::string candPath = currentDir + "/" + candidates[i];
        if( nextRemaining.empty() )
        {
            struct stat cst;
            if( stat( candPath.c_str(), &cst ) == 0 && !S_ISDIR( cst.st_mode ) )
            {
                outPath = candPath;
                return true;
            }
        }
        else
        {
            if( ResolveCaseInsensitiveRecursive( candPath, nextRemaining, outPath ) )
            {
                return true;
            }
        }
    }

    return false;
}

static bool CheckModCandidate( const char* basePath, const char* subPath, const char* cleanFileName, char* outPath, size_t outSize )
{
    char candidate[1024];
    if( subPath && subPath[0] != '\0' )
    {
        snprintf( candidate, sizeof(candidate), "%s/%s/%s", basePath, subPath, cleanFileName );
    }
    else
    {
        snprintf( candidate, sizeof(candidate), "%s/%s", basePath, cleanFileName );
    }

    // 1. Fast path: direct exact case access
    if( access( candidate, R_OK ) == 0 )
    {
        struct stat st;
        if( stat( candidate, &st ) == 0 && !S_ISDIR( st.st_mode ) )
        {
            strncpy( outPath, candidate, outSize - 1 );
            outPath[ outSize - 1 ] = '\0';
            return true;
        }
    }

    // 2. Fallback: Multi-candidate recursive backtracking resolution for Android Linux filesystem
    // Handles case collisions like sibling dirs "Missions" vs "missions" in mods
    std::string current = basePath;
    if( subPath && subPath[0] != '\0' )
    {
        current += "/";
        current += subPath;
    }

    std::string resolved;
    if( ResolveCaseInsensitiveRecursive( current, cleanFileName, resolved ) )
    {
        strncpy( outPath, resolved.c_str(), outSize - 1 );
        outPath[ outSize - 1 ] = '\0';
        return true;
    }

    return false;
}

static bool IsScriptOrTextFile( const char* filename )
{
    if( filename == NULL ) return false;
    const char* dot = strrchr( filename, '.' );
    if( !dot ) return false;
    return ( strcasecmp( dot, ".mfk" ) == 0 ||
             strcasecmp( dot, ".con" ) == 0 ||
             strcasecmp( dot, ".spt" ) == 0 ||
             strcasecmp( dot, ".ini" ) == 0 ||
             strcasecmp( dot, ".txt" ) == 0 ||
             strcasecmp( dot, ".cfg" ) == 0 ||
             strcasecmp( dot, ".dat" ) == 0 );
}


// Round 27: AdditionalFiles merge for Pure3D (.p3d) files.
//
// Lucas Launcher semantics: an AdditionalFiles file is *added to* the
// base game file of the same path, it does not replace it. Text
// scripts are concatenated above; a .p3d must be merged at chunk
// level: one P3D root whose top-level chunks are the base file's
// chunks followed by the additional file's chunks (so a same-named
// entity in the additional file is stored last). Serving the
// additional file alone loses every base entity -- e.g. a custom
// animation set in AdditionalFiles/art/chars/<char>_a.p3d then hides
// all of that character's vanilla animations, and the matching .cho
// fails on the first vanilla animation it references.
static bool ReadWholeFile( const char* path, std::string& out )
{
    FILE* f = fopen( path, "rb" );
    if( !f ) return false;
    fseek( f, 0, SEEK_END );
    long size = ftell( f );
    fseek( f, 0, SEEK_SET );
    if( size < 12 )
    {
        fclose( f );
        return false;
    }
    out.resize( (size_t)size );
    bool ok = fread( &out[0], 1, (size_t)size, f ) == (size_t)size;
    fclose( f );
    return ok;
}

static unsigned ReadU32LE( const std::string& data, size_t off )
{
    const unsigned char* b = (const unsigned char*)data.data() + off;
    return (unsigned)b[0] | ((unsigned)b[1] << 8) |
           ((unsigned)b[2] << 16) | ((unsigned)b[3] << 24);
}

// Validate a P3D root + top-level chunk walk; returns chunk count or -1.
static int ValidateP3dTopLevel( const std::string& data, unsigned& totalSize )
{
    if( data.size() < 12 || memcmp( data.data(), "P3D\xff", 4 ) != 0 )
        return -1;
    if( ReadU32LE( data, 4 ) != 12 )
        return -1;
    totalSize = ReadU32LE( data, 8 );
    if( totalSize < 12 || totalSize > data.size() )
        return -1;
    int count = 0;
    size_t off = 12;
    while( off < totalSize )
    {
        if( off + 12 > totalSize )
            return -1;
        unsigned dataSize = ReadU32LE( data, off + 4 );
        unsigned chunkTotal = ReadU32LE( data, off + 8 );
        if( dataSize < 12 || chunkTotal < dataSize || off + chunkTotal > totalSize )
            return -1;
        off += chunkTotal;
        ++count;
    }
    return ( off == totalSize ) ? count : -1;
}

static void EnsureParentDirs( const char* filePath )
{
    std::string parentDir = filePath;
    size_t lastSlash = parentDir.rfind( '/' );
    if( lastSlash == std::string::npos )
        return;
    parentDir = parentDir.substr( 0, lastSlash );
    char tmp[1024];
    snprintf( tmp, sizeof(tmp), "%s", parentDir.c_str() );
    for( char* p = tmp + 1; *p; p++ )
    {
        if( *p == '/' )
        {
            *p = '\0';
            mkdir( tmp, 0777 );
            *p = '/';
        }
    }
    mkdir( tmp, 0777 );
}

// Merge base + additional .p3d into mergedPath (cached by mtime).
// Returns true when mergedPath is ready to serve.
static bool MergeP3dAdditionalFile( const char* cname,
                                    const char* basePath,
                                    const char* additionalFilePath,
                                    const char* mergedPath )
{
    struct stat baseSt, addSt, mergedSt;
    if( stat( basePath, &baseSt ) == 0 &&
        stat( additionalFilePath, &addSt ) == 0 &&
        stat( mergedPath, &mergedSt ) == 0 &&
        mergedSt.st_mtime >= baseSt.st_mtime &&
        mergedSt.st_mtime >= addSt.st_mtime &&
        mergedSt.st_size > 12 )
    {
        return true;
    }

    std::string base, add;
    unsigned baseTotal = 0, addTotal = 0;
    int baseChunks = ReadWholeFile( basePath, base )
        ? ValidateP3dTopLevel( base, baseTotal ) : -1;
    int addChunks = ReadWholeFile( additionalFilePath, add )
        ? ValidateP3dTopLevel( add, addTotal ) : -1;
    if( baseChunks < 0 || addChunks < 0 )
    {
        LOGE( "[Mods] AdditionalFiles P3D merge skipped for '%s' "
              "(baseChunks=%d addChunks=%d); serving additional file alone",
              cname, baseChunks, addChunks );
        return false;
    }

    unsigned mergedTotal = 12 + ( baseTotal - 12 ) + ( addTotal - 12 );
    EnsureParentDirs( mergedPath );
    FILE* fOut = fopen( mergedPath, "wb" );
    if( !fOut )
        return false;
    unsigned char header[12] = { 'P', '3', 'D', 0xff,
                                 12, 0, 0, 0,
                                 (unsigned char)( mergedTotal & 0xff ),
                                 (unsigned char)( ( mergedTotal >> 8 ) & 0xff ),
                                 (unsigned char)( ( mergedTotal >> 16 ) & 0xff ),
                                 (unsigned char)( ( mergedTotal >> 24 ) & 0xff ) };
    bool ok = fwrite( header, 1, 12, fOut ) == 12 &&
              fwrite( base.data() + 12, 1, baseTotal - 12, fOut ) == baseTotal - 12 &&
              fwrite( add.data() + 12, 1, addTotal - 12, fOut ) == addTotal - 12;
    fclose( fOut );
    if( !ok )
    {
        LOGE( "[Mods] AdditionalFiles P3D merge write failed for '%s'", cname );
        return false;
    }
    LOGI( "[Mods] Merged base P3D '%s' (%u bytes, %d chunks) with "
          "AdditionalFiles '%s' (%u bytes, %d chunks) -> '%s' (%u bytes)",
          cname, baseTotal, baseChunks,
          additionalFilePath, addTotal, addChunks,
          mergedPath, mergedTotal );
    return true;
}

static bool MergeAndServeAdditionalFile( const char* effDir,
                                         const char* cname,
                                         const char* additionalFilePath,
                                         char* outPath,
                                         size_t outSize,
                                         const char* baseOverridePath = NULL )
{
    char basePath[1024];
    basePath[0] = '\0';
    if( baseOverridePath != NULL && baseOverridePath[0] != '\0' )
    {
        strncpy( basePath, baseOverridePath, sizeof(basePath) - 1 );
        basePath[sizeof(basePath) - 1] = '\0';
    }

    // A lower layer's resolved file is the merge base and wins over
    // vanilla; only look for vanilla when no layer below provided one.
    if( basePath[0] == '\0' && s_MainGameDir[0] != '\0' )
    {
        char candidate[1024];
        snprintf( candidate, sizeof(candidate), "%s/%s", s_MainGameDir, cname );
        struct stat st;
        if( stat( candidate, &st ) == 0 && !S_ISDIR( st.st_mode ) )
        {
            strncpy( basePath, candidate, sizeof(basePath) - 1 );
            basePath[sizeof(basePath) - 1] = '\0';
        }
    }

    if( basePath[0] == '\0' && s_FallbackGameDir[0] != '\0' )
    {
        char candidate[1024];
        snprintf( candidate, sizeof(candidate), "%s/%s", s_FallbackGameDir, cname );
        struct stat st;
        if( stat( candidate, &st ) == 0 && !S_ISDIR( st.st_mode ) )
        {
            strncpy( basePath, candidate, sizeof(basePath) - 1 );
            basePath[sizeof(basePath) - 1] = '\0';
        }
    }

    // Also check standard public folder
    if( basePath[0] == '\0' )
    {
        const char* pub = "/storage/emulated/0/Simpsons Hit and Run/files";
        char candidate[1024];
        snprintf( candidate, sizeof(candidate), "%s/%s", pub, cname );
        struct stat st;
        if( stat( candidate, &st ) == 0 && !S_ISDIR( st.st_mode ) )
        {
            strncpy( basePath, candidate, sizeof(basePath) - 1 );
            basePath[sizeof(basePath) - 1] = '\0';
        }
    }

    // If base game file does NOT exist, AdditionalFiles provides the file directly!
    if( basePath[0] == '\0' )
    {
        strncpy( outPath, additionalFilePath, outSize - 1 );
        outPath[ outSize - 1 ] = '\0';
        return true;
    }

    // Round 27: .p3d AdditionalFiles merge at chunk level (base
    // chunks + additional chunks), never replace the base file.
    {
        const char* dot = strrchr( cname, '.' );
        if( dot && strcasecmp( dot, ".p3d" ) == 0 )
        {
            char mergedP3dPath[1024];
            snprintf( mergedP3dPath, sizeof(mergedP3dPath), "%s/_merged/%s+%s/%s", effDir, s_ActiveMods[0][0] ? s_ActiveMods[0] : "vanilla", s_ActiveMods[1][0] ? s_ActiveMods[1] : "none", cname );
            if( MergeP3dAdditionalFile( cname, basePath, additionalFilePath, mergedP3dPath ) )
            {
                strncpy( outPath, mergedP3dPath, outSize - 1 );
                outPath[ outSize - 1 ] = '\0';
                return true;
            }
            strncpy( outPath, additionalFilePath, outSize - 1 );
            outPath[ outSize - 1 ] = '\0';
            return true;
        }
    }

    // Other binary files: do not merge bytes.
    if( !IsScriptOrTextFile( cname ) )
    {
        strncpy( outPath, additionalFilePath, outSize - 1 );
        outPath[ outSize - 1 ] = '\0';
        return true;
    }

    // Both base file and additional file exist, and it's a script/text file.
    // Merge them into <effDir>/_merged/<cname>
    char mergedPath[1024];
    snprintf( mergedPath, sizeof(mergedPath), "%s/_merged/%s+%s/%s", effDir, s_ActiveMods[0][0] ? s_ActiveMods[0] : "vanilla", s_ActiveMods[1][0] ? s_ActiveMods[1] : "none", cname );

    struct stat baseSt, addSt, mergedSt;
    bool needsMerge = true;
    if( stat( basePath, &baseSt ) == 0 &&
        stat( additionalFilePath, &addSt ) == 0 &&
        stat( mergedPath, &mergedSt ) == 0 )
    {
        if( mergedSt.st_mtime >= baseSt.st_mtime && mergedSt.st_mtime >= addSt.st_mtime )
        {
            needsMerge = false;
        }
    }

    if( needsMerge )
    {
        std::string parentDir = mergedPath;
        size_t lastSlash = parentDir.rfind( '/' );
        if( lastSlash != std::string::npos )
        {
            parentDir = parentDir.substr( 0, lastSlash );
            char tmp[1024];
            snprintf( tmp, sizeof(tmp), "%s", parentDir.c_str() );
            for( char* p = tmp + 1; *p; p++ )
            {
                if( *p == '/' )
                {
                    *p = '\0';
                    mkdir( tmp, 0777 );
                    *p = '/';
                }
            }
            mkdir( tmp, 0777 );
        }

        FILE* fBase = fopen( basePath, "rb" );
        FILE* fAdd = fopen( additionalFilePath, "rb" );
        FILE* fOut = fopen( mergedPath, "wb" );

        if( fBase && fAdd && fOut )
        {
            char buf[8192];
            size_t rd;
            while( ( rd = fread( buf, 1, sizeof(buf), fBase ) ) > 0 )
            {
                fwrite( buf, 1, rd, fOut );
            }
            const char* separator = "\n\n// --- AdditionalFiles ---\n";
            fwrite( separator, 1, strlen(separator), fOut );
            while( ( rd = fread( buf, 1, sizeof(buf), fAdd ) ) > 0 )
            {
                fwrite( buf, 1, rd, fOut );
            }
            LOGI( "[Mods] Merged base game script '%s' with AdditionalFiles '%s' -> '%s'",
                  basePath, additionalFilePath, mergedPath );
        }
        else
        {
            LOGE( "[Mods] Failed to merge '%s' and '%s' to '%s'", basePath, additionalFilePath, mergedPath );
            if( fBase ) fclose( fBase );
            if( fAdd ) fclose( fAdd );
            if( fOut ) fclose( fOut );
            unlink( mergedPath );
            return false;
        }

        if( fBase ) fclose( fBase );
        if( fAdd ) fclose( fAdd );
        if( fOut ) fclose( fOut );
    }

    strncpy( outPath, mergedPath, outSize - 1 );
    outPath[ outSize - 1 ] = '\0';
    return true;
}

static bool CheckModCandidateWithQuirks( const char* modsDir, const char* subFolder, const char* cname, char* outPath, size_t outSize )
{
    if( CheckModCandidate( modsDir, subFolder, cname, outPath, outSize ) )
    {
        return true;
    }

    // Quirk 0: Strip "sound/dialog/" if requested path begins with it
    if( strncasecmp( cname, "sound/dialog/", 13 ) == 0 )
    {
        const char* stripped = cname + 13;
        if( CheckModCandidateWithQuirks( modsDir, subFolder, stripped, outPath, outSize ) )
        {
            return true;
        }
    }

    // Quirk 1: mod audio files (or scripts) mistakenly placed under scripts/cars/sound/ or scripts/sound/
    if( strncasecmp( cname, "sound/", 6 ) == 0 )
    {
        std::string quirkPath = "scripts/cars/" + std::string( cname );
        if( CheckModCandidate( modsDir, subFolder, quirkPath.c_str(), outPath, outSize ) )
        {
            return true;
        }
        std::string quirkPath2 = "scripts/" + std::string( cname );
        if( CheckModCandidate( modsDir, subFolder, quirkPath2.c_str(), outPath, outSize ) )
        {
            return true;
        }
        std::string quirkPath3 = "scripts/cars/sound/" + std::string( cname + 6 );
        if( CheckModCandidate( modsDir, subFolder, quirkPath3.c_str(), outPath, outSize ) )
        {
            return true;
        }
        std::string quirkPath4 = std::string( cname + 6 );
        if( CheckModCandidate( modsDir, subFolder, quirkPath4.c_str(), outPath, outSize ) )
        {
            return true;
        }
    }

    // Quirk 2: character voice lines placed under scripts/<char>/ or <char>/
    const char* slash = strchr( cname, '/' );
    if( slash != NULL )
    {
        std::string charDir( cname, slash - cname );
        if( strcasecmp( charDir.c_str(), "wiggum" ) == 0 ||
            strcasecmp( charDir.c_str(), "homer" ) == 0 ||
            strcasecmp( charDir.c_str(), "bart" ) == 0 ||
            strcasecmp( charDir.c_str(), "lisa" ) == 0 ||
            strcasecmp( charDir.c_str(), "marge" ) == 0 ||
            strcasecmp( charDir.c_str(), "apu" ) == 0 ||
            strcasecmp( charDir.c_str(), "krusty" ) == 0 ||
            strcasecmp( charDir.c_str(), "quimby" ) == 0 )
        {
            std::string quirkPath = "scripts/" + std::string( cname );
            if( CheckModCandidate( modsDir, subFolder, quirkPath.c_str(), outPath, outSize ) )
            {
                return true;
            }
            std::string quirkPath2 = "scripts/cars/" + std::string( cname );
            if( CheckModCandidate( modsDir, subFolder, quirkPath2.c_str(), outPath, outSize ) )
            {
                return true;
            }
        }
    }

    // Quirk 3: mod scripts mistakenly placed under scripts/cars/ (e.g. scripts/missions/ -> scripts/cars/missions/)
    if( strncmp( cname, "scripts/", 8 ) == 0 && strncmp( cname, "scripts/cars/", 13 ) != 0 )
    {
        std::string quirkPath = "scripts/cars/" + std::string( cname + 8 );
        if( CheckModCandidate( modsDir, subFolder, quirkPath.c_str(), outPath, outSize ) )
        {
            return true;
        }
    }

    // Quirk 4: mod missions requested without scripts/ prefix
    if( strncmp( cname, "missions/", 9 ) == 0 )
    {
        std::string quirkPath = "scripts/cars/" + std::string( cname );
        if( CheckModCandidate( modsDir, subFolder, quirkPath.c_str(), outPath, outSize ) )
        {
            return true;
        }
        std::string quirkPath2 = "scripts/" + std::string( cname );
        if( CheckModCandidate( modsDir, subFolder, quirkPath2.c_str(), outPath, outSize ) )
        {
            return true;
        }
    }

    // Quirk 5: conversations placed under scripts/cars/sound/dialog/ or scripts/cars/
    if( strncasecmp( cname, "conversations/", 14 ) == 0 )
    {
        std::string quirkPath = "scripts/cars/sound/dialog/" + std::string( cname );
        if( CheckModCandidate( modsDir, subFolder, quirkPath.c_str(), outPath, outSize ) )
        {
            return true;
        }
        std::string quirkPath2 = "scripts/cars/" + std::string( cname );
        if( CheckModCandidate( modsDir, subFolder, quirkPath2.c_str(), outPath, outSize ) )
        {
            return true;
        }
    }

    return false;
}

static bool CheckModCandidateWithAudio( const char* modsDir, const char* subFolder, const char* cname, char* outPath, size_t outSize )
{
    size_t len = strlen( cname );
    bool isRsd = ( len > 4 && strcasecmp( cname + len - 4, ".rsd" ) == 0 );
    bool isOgg = ( len > 4 && strcasecmp( cname + len - 4, ".ogg" ) == 0 );
    bool isWav = ( len > 4 && strcasecmp( cname + len - 4, ".wav" ) == 0 );

    if( !isRsd && !isOgg && !isWav )
    {
        // Non-audio file, normal lookup
        return CheckModCandidateWithQuirks( modsDir, subFolder, cname, outPath, outSize );
    }

    std::string baseWithoutExt = std::string( cname, len - 4 );

    // 1. If requesting RSD, check if .rsd already exists
    if( isRsd )
    {
        if( CheckModCandidateWithQuirks( modsDir, subFolder, cname, outPath, outSize ) )
        {
            return true;
        }
    }

    // 2. Check for .ogg candidate (transcode to .rsd on demand)
    {
        std::string oggName = baseWithoutExt + ".ogg";
        char foundOgg[1024];
        if( CheckModCandidateWithQuirks( modsDir, subFolder, oggName.c_str(), foundOgg, sizeof(foundOgg) ) )
        {
            std::string rsdTarget = foundOgg;
            size_t extDot = rsdTarget.rfind( '.' );
            if( extDot != std::string::npos )
            {
                rsdTarget = rsdTarget.substr( 0, extDot ) + ".rsd";
            }
            else
            {
                rsdTarget += ".rsd";
            }

            if( TranscodeAudioToRsd( foundOgg, rsdTarget.c_str() ) )
            {
                strncpy( outPath, rsdTarget.c_str(), outSize - 1 );
                outPath[ outSize - 1 ] = '\0';
                return true;
            }
        }
    }

    // 3. Check for .wav candidate (transcode to .rsd on demand)
    {
        std::string wavName = baseWithoutExt + ".wav";
        char foundWav[1024];
        if( CheckModCandidateWithQuirks( modsDir, subFolder, wavName.c_str(), foundWav, sizeof(foundWav) ) )
        {
            std::string rsdTarget = foundWav;
            size_t extDot = rsdTarget.rfind( '.' );
            if( extDot != std::string::npos )
            {
                rsdTarget = rsdTarget.substr( 0, extDot ) + ".rsd";
            }
            else
            {
                rsdTarget += ".rsd";
            }

            if( TranscodeAudioToRsd( foundWav, rsdTarget.c_str() ) )
            {
                strncpy( outPath, rsdTarget.c_str(), outSize - 1 );
                outPath[ outSize - 1 ] = '\0';
                return true;
            }
        }
    }

    // 4. If requested was .ogg or .wav, check if a matching .rsd exists as fallback
    if( isOgg || isWav )
    {
        std::string rsdName = baseWithoutExt + ".rsd";
        if( CheckModCandidateWithQuirks( modsDir, subFolder, rsdName.c_str(), outPath, outSize ) )
        {
            return true;
        }
    }

    return false;
}

// Plain-file search inside ONE mod layer. AdditionalFiles merge is
// optional so a caller can first collect the lower layer's plain
// file as the merge base for the overlay's AdditionalFiles.
static bool SearchModSlot( int slot, const char* modsDir, const char* cname,
                           char* outPath, size_t outSize,
                           bool allowAdditional = true,
                           const char* additionalBasePath = NULL )
{
    if( modsDir == NULL || modsDir[0] == '\0' ) return false;
    struct stat st;
    if( stat( modsDir, &st ) != 0 || !S_ISDIR( st.st_mode ) ) return false;
    const char* activeMod = s_ActiveMods[slot];
    if( activeMod[0] == '\0' || strcasecmp( activeMod, "none" ) == 0 ) return false;

    const char* effDir = ModManager::GetInstance().GetEffectiveActiveModDir( slot );
    if( effDir != NULL && effDir[0] != '\0' )
    {
        if( CheckModCandidateWithAudio( effDir, "CustomFiles", cname, outPath, outSize ) ) return true;
        if( CheckModCandidateWithAudio( effDir, "CustomSounds", cname, outPath, outSize ) ) return true;
        if( allowAdditional )
        {
            char addCand[1024];
            if( CheckModCandidate( effDir, "AdditionalFiles", cname, addCand, sizeof(addCand) ) )
                return MergeAndServeAdditionalFile( effDir, cname, addCand, outPath, outSize, additionalBasePath );
        }
        if( CheckModCandidateWithAudio( effDir, NULL, cname, outPath, outSize ) ) return true;
    }
    char sub[512];
    snprintf( sub, sizeof(sub), "%s/CustomFiles", activeMod );
    if( CheckModCandidateWithAudio( modsDir, sub, cname, outPath, outSize ) ) return true;
    snprintf( sub, sizeof(sub), "%s/CustomSounds", activeMod );
    if( CheckModCandidateWithAudio( modsDir, sub, cname, outPath, outSize ) ) return true;
    if( allowAdditional )
    {
        snprintf( sub, sizeof(sub), "%s/AdditionalFiles", activeMod );
        char addCand[1024];
        if( CheckModCandidate( modsDir, sub, cname, addCand, sizeof(addCand) ) )
        {
            char modDir[1024];
            snprintf( modDir, sizeof(modDir), "%s/%s", modsDir, activeMod );
            return MergeAndServeAdditionalFile( modDir, cname, addCand, outPath, outSize, additionalBasePath );
        }
    }
    if( CheckModCandidateWithAudio( modsDir, activeMod, cname, outPath, outSize ) ) return true;
    return false;
}

// Does this layer have an AdditionalFiles entry for cname? Used to
// decide whether the resolved-below file is needed as merge base.
static bool HasAdditionalCandidate( int slot, const char* cname )
{
    char probe[1024];
    const char* effDir = ModManager::GetInstance().GetEffectiveActiveModDir( slot );
    if( effDir != NULL && effDir[0] != '\0' &&
        CheckModCandidate( effDir, "AdditionalFiles", cname, probe, sizeof(probe) ) )
        return true;
    if( s_ActiveMods[slot][0] == '\0' || strcasecmp( s_ActiveMods[slot], "none" ) == 0 )
        return false;
    char sub[512];
    snprintf( sub, sizeof(sub), "%s/AdditionalFiles", s_ActiveMods[slot] );
    if( CheckModCandidate( s_ModsDirectory, sub, cname, probe, sizeof(probe) ) )
        return true;
    const char* legacyDir = "/storage/emulated/0/simpsons_mods";
    if( strcmp( s_ModsDirectory, legacyDir ) != 0 &&
        CheckModCandidate( legacyDir, sub, cname, probe, sizeof(probe) ) )
        return true;
    return false;
}

// Plain-file resolution for exactly ONE layer. The only cross-layer
// peek is the merge base for AdditionalFiles: overlay Additional
// merges onto the base layer's resolved plain file (which itself may
// be base Additional merged onto vanilla), so both layers' additions
// stack in load order. Descending into the lower layer's plain files
// here would serve them before that layer's redirections/handlers.
static bool SearchPlainLayer( int slot, const char* cname, char* outPath, size_t outSize )
{
    if( slot < 0 || slot > 1 ) return false;
    if( s_ActiveMods[slot][0] == '\0' || strcasecmp( s_ActiveMods[slot], "none" ) == 0 )
        return false;
    if( IsOccludedForLayer( slot, cname ) ) return false;

    char lowerBase[1024];
    lowerBase[0] = '\0';
    const char* basePtr = NULL;
    if( slot == 1 && HasAdditionalCandidate( 1, cname ) &&
        SearchPlainLayer( 0, cname, lowerBase, sizeof(lowerBase) ) )
    {
        basePtr = lowerBase;
    }

    if( SearchModSlot( slot, s_ModsDirectory, cname, outPath, outSize, true, basePtr ) )
        return true;
    const char* legacyDir = "/storage/emulated/0/simpsons_mods";
    if( strcmp( s_ModsDirectory, legacyDir ) != 0 &&
        SearchModSlot( slot, legacyDir, cname, outPath, outSize, true, basePtr ) )
        return true;
    return false;
}

// Per-layer resolution, overlay first: within a layer, redirection,
// then Lua PathHandler (original then redirected name), then plain
// file, before descending. This is what lets a companion
// soundtrack's plain music file beat the main mod's music
// PathHandler. A redirection target that the redirecting layer does
// not provide is searched in the lower layers as its own request
// (their redirections/handlers apply), before falling back to the
// original name in the lower layers.
static bool FindModFileInSlots( const std::string& cleanName, int maxSlot, int minSlot,
                                std::vector<std::string>& visited,
                                char* outPath, size_t outSize )
{
    if( visited.size() >= 8 ) return false;
    for( size_t i = 0; i < visited.size(); ++i )
        if( strcasecmp( visited[i].c_str(), cleanName.c_str() ) == 0 )
            return false;
    visited.push_back( cleanName );

    for( int slot = maxSlot; slot >= minSlot; --slot )
    {
        if( s_ActiveMods[slot][0] == '\0' || strcasecmp( s_ActiveMods[slot], "none" ) == 0 ) continue;
        if( IsOccludedForLayer( slot, cleanName.c_str() ) ) continue;

        std::string redirected;
        std::string targetName = cleanName;
        bool wasRedirected = CheckPathRedirectionForSlot( slot, cleanName.c_str(), redirected );
        if( wasRedirected )
        {
            targetName = NormalizeModPath( redirected );
            LOGI("[Mods] Path redirection mod %d: '%s' -> '%s'", slot + 1, cleanName.c_str(), targetName.c_str());
            if( s_SafeFrontend && IsSafeFrontendAsset( targetName ) ) return false;
            if( IsOccludedForLayer( slot, targetName.c_str() ) ) continue;
        }

        std::string luaResolved;
        if( ModLoaderLua::GetInstance().HandleFileRequestForSlot( slot, cleanName.c_str(), luaResolved ) ||
            ( targetName != cleanName &&
              ModLoaderLua::GetInstance().HandleFileRequestForSlot( slot, targetName.c_str(), luaResolved ) ) )
        {
            strncpy( outPath, luaResolved.c_str(), outSize - 1 );
            outPath[ outSize - 1 ] = '\0';
            LOGI("[Mods] Handled by Lua PathHandler mod %d: '%s' -> '%s'", slot + 1, cleanName.c_str(), outPath);
            return true;
        }

        if( SearchPlainLayer( slot, targetName.c_str(), outPath, outSize ) )
        {
            LOGI("[Mods] Intercepted file mod %d: '%s' -> '%s'", slot + 1, cleanName.c_str(), outPath);
            return true;
        }

        if( wasRedirected && slot > minSlot )
        {
            // Target searched below as its own request before the
            // original name falls through to the lower layer.
            std::vector<std::string> subVisited = visited;
            if( FindModFileInSlots( targetName, slot - 1, minSlot, subVisited, outPath, outSize ) )
            {
                LOGI("[Mods] Redirected target served by lower layer: '%s' -> '%s'", cleanName.c_str(), outPath);
                return true;
            }
        }
        if( wasRedirected && SearchPlainLayer( slot, cleanName.c_str(), outPath, outSize ) )
        {
            return true;
        }
    }
    return false;
}

static bool FindConversationByBasename( const std::string& cleanName, char* outPath, size_t outSize );
static bool FindModFile( const char* rawFileName, char* outPath, size_t outSize )
{
    if( !s_ModsEnabled || rawFileName == NULL || rawFileName[0] == '\0' ) return false;
    EnsureModIniLoaded();
    std::string cleanName = NormalizeModPath( rawFileName );
    if( cleanName.empty() ) return false;
    if( s_SafeFrontend && IsSafeFrontendAsset( cleanName ) )
    {
        LOGI("[Mods] Safe Frontend: bypassing mod menu asset '%s'", cleanName.c_str());
        return false;
    }
    std::vector<std::string> visited;
    if( FindModFileInSlots( cleanName, 1, 0, visited, outPath, outSize ) )
        return true;
    // Dialogue line shipped under a conversations subfolder or an
    // alternate conversations root: exact-path search misses it and
    // the line cues silent (Toad convinit).  Basename fallback.
    return FindConversationByBasename( cleanName, outPath, outSize );
}

bool radSdlDriveFindModFile( const char* rawFileName, char* outPath, size_t outSize )
{
    return FindModFile( rawFileName, outPath, outSize );
}

// Full resolution inside one specific layer (its occlusion,
// redirections, PathHandlers and plain files, without descending):
// used by CustomText to load both mods' files instead of only the
// overlay's, with the same semantics a single active mod had.
bool radSdlDriveFindModFileForSlot( int slot, const char* rawFileName, char* outPath, size_t outSize )
{
    if( !s_ModsEnabled || rawFileName == NULL || slot < 0 || slot > 1 ) return false;
    EnsureModIniLoaded();
    std::string cleanName = NormalizeModPath( rawFileName );
    if( cleanName.empty() ) return false;
    if( s_SafeFrontend && IsSafeFrontendAsset( cleanName ) ) return false;
    std::vector<std::string> visited;
    return FindModFileInSlots( cleanName, slot, slot, visited, outPath, outSize );
}


// ---------------------------------------------------------------------
// Indexed conversation-file existence (round 62).
//
// Sound lockdown asks, for EVERY vanilla conversations\*.rsd in
// dialog.spt (thousands), whether a mod replaces it by path.  The
// round-61 probe called radSdlDriveFindModFile per file; that lookup
// stats and, on miss, case-insensitively rescans each directory
// component (CustomFiles, then the conversations folder itself) for
// .rsd/.ogg/.wav, both slots, legacy dir and quirk paths -- O(n^2)
// readdir on emulated storage, so boot sat on the copyright screen.
// Instead scan each mod's conversations folders ONCE into a set of
// lower-cased base paths (extension stripped, so .ogg/.wav
// replacements count like CheckModCandidateWithAudio) and answer
// each lockdown query in O(1).  Rebuilt when the active pair changes.
static std::unordered_set<std::string> s_ConversationIndex[2];
static std::unordered_map<std::string,std::string> s_ConversationBasename[2];
// Round 65: conversation-pattern files in an audio format radsound
// cannot use and the transcoder cannot decode (e.g. .mp3), kept only
// so a miss can name the file instead of looking absent.
static std::unordered_map<std::string,std::string> s_ConversationUnsupported[2];
static std::string s_ConversationIndexSignature;

static std::string LowerPath( std::string v )
{
    for( size_t i = 0; i < v.size(); ++i )
        v[i] = (char)tolower( (unsigned char)v[i] );
    return v;
}

static std::string StripAudioExt( const std::string& v )
{
    std::string out = v;
    // Trailing spaces/dots from archive node names never match a
    // request; strip them from the key (the real path is kept).
    while( !out.empty() && ( out.back() == ' ' || out.back() == '.' ) )
        out.pop_back();
    // Twice, so a double extension (name.rsd.ogg) keys as name.
    for( int i = 0; i < 2; ++i )
    {
        size_t dot = out.rfind( '.' );
        if( dot == std::string::npos ) break;
        std::string ext = LowerPath( out.substr( dot ) );
        if( ext != ".rsd" && ext != ".ogg" && ext != ".wav" ) break;
        out = out.substr( 0, dot );
        while( !out.empty() && ( out.back() == ' ' || out.back() == '.' ) )
            out.pop_back();
    }
    return out;
}

static bool IsConversationPatternBase( const std::string& base )
{
    return base.compare( 0, 2, "c_" ) == 0 ||
           base.find( "_convinit_" ) != std::string::npos ||
           base.find( "_noboxconv_" ) != std::string::npos ||
           base.find( "_tutorial_" ) != std::string::npos;
}

static bool HasUsableAudioExt( const std::string& name )
{
    std::string low = LowerPath( name );
    while( !low.empty() && ( low.back() == ' ' || low.back() == '.' ) )
        low.pop_back();
    return low.size() > 4 &&
           ( low.compare( low.size() - 4, 4, ".rsd" ) == 0 ||
             low.compare( low.size() - 4, 4, ".ogg" ) == 0 ||
             low.compare( low.size() - 4, 4, ".wav" ) == 0 );
}

// All actual paths under base matching rel (case-insensitive per
// component; case-colliding siblings both returned).
static void FindSubdirsCI( const std::string& base, const std::string& rel,
                           std::vector<std::string>& out )
{
    if( rel.empty() )
    {
        struct stat st;
        if( stat( base.c_str(), &st ) == 0 && S_ISDIR( st.st_mode ) )
            out.push_back( base );
        return;
    }
    size_t slash = rel.find( '/' );
    std::string part = ( slash == std::string::npos ) ? rel : rel.substr( 0, slash );
    std::string rest = ( slash == std::string::npos ) ? "" : rel.substr( slash + 1 );
    DIR* dir = opendir( base.c_str() );
    if( dir == NULL ) return;
    struct dirent* ent;
    while( ( ent = readdir( dir ) ) != NULL )
    {
        if( ent->d_name[0] == '.' ) continue;
        if( strcasecmp( ent->d_name, part.c_str() ) != 0 ) continue;
        std::string cand = base + "/" + ent->d_name;
        struct stat st;
        if( stat( cand.c_str(), &st ) == 0 && S_ISDIR( st.st_mode ) )
            FindSubdirsCI( cand, rest, out );
    }
    closedir( dir );
}

static void CollectConversationFiles( const std::string& dir, const std::string& relPrefix,
                                      int depth, std::unordered_set<std::string>& out, int slot )
{
    if( depth > 4 || out.size() > 200000 ) return;
    DIR* d = opendir( dir.c_str() );
    if( d == NULL ) return;
    struct dirent* ent;
    while( ( ent = readdir( d ) ) != NULL )
    {
        if( ent->d_name[0] == '.' ) continue;
        std::string full = dir + "/" + ent->d_name;
        std::string rel = relPrefix + "/" + ent->d_name;
        struct stat st;
        if( stat( full.c_str(), &st ) != 0 ) continue;
        if( S_ISDIR( st.st_mode ) )
            CollectConversationFiles( full, rel, depth + 1, out, slot );
        else if( HasUsableAudioExt( ent->d_name ) )
        {
            out.insert( StripAudioExt( LowerPath( rel ) ) );
            std::string base = StripAudioExt( LowerPath( ent->d_name ) );
            out.insert( "conversations/" + base );
            if( s_ConversationBasename[slot].find( base ) == s_ConversationBasename[slot].end() )
                s_ConversationBasename[slot][base] = full;
        }
        else
        {
            std::string base = StripAudioExt( LowerPath( ent->d_name ) );
            size_t dot = base.rfind( '.' );
            if( dot != std::string::npos ) base = base.substr( 0, dot );
            if( IsConversationPatternBase( base ) &&
                s_ConversationUnsupported[slot].find( base ) == s_ConversationUnsupported[slot].end() )
                s_ConversationUnsupported[slot][base] = full;
        }
    }
    closedir( d );
}

// Round 65: one walk of each mod sub-root collecting conversation-
// pattern audio by basename, wherever the author put it (sound/dialog
// without conversations/, a character folder, the sub-root itself,
// scripts/...).  Targeted prefixes above run first, so a file in the
// canonical conversations/ folder always wins the basename slot.
// art/movies/_merged are pruned at the first level: dialogue audio
// does not live there and they hold most of a mod's file count.
static void CollectConversationPatternFiles( const std::string& dir, int depth, int slot )
{
    if( depth > 8 ) return;
    DIR* d = opendir( dir.c_str() );
    if( d == NULL ) return;
    struct dirent* ent;
    while( ( ent = readdir( d ) ) != NULL )
    {
        if( ent->d_name[0] == '.' ) continue;
        std::string full = dir + "/" + ent->d_name;
        struct stat st;
        if( stat( full.c_str(), &st ) != 0 ) continue;
        if( S_ISDIR( st.st_mode ) )
        {
            if( strcasecmp( ent->d_name, "_merged" ) == 0 ) continue;
            if( depth == 0 &&
                ( strcasecmp( ent->d_name, "art" ) == 0 ||
                  strcasecmp( ent->d_name, "movies" ) == 0 ) ) continue;
            CollectConversationPatternFiles( full, depth + 1, slot );
        }
        else
        {
            std::string base = StripAudioExt( LowerPath( ent->d_name ) );
            if( HasUsableAudioExt( ent->d_name ) )
            {
                if( !IsConversationPatternBase( base ) ) continue;
                s_ConversationIndex[slot].insert( "conversations/" + base );
                if( s_ConversationBasename[slot].find( base ) == s_ConversationBasename[slot].end() )
                    s_ConversationBasename[slot][base] = full;
            }
            else
            {
                size_t dot = base.rfind( '.' );
                if( dot != std::string::npos ) base = base.substr( 0, dot );
                if( IsConversationPatternBase( base ) &&
                    s_ConversationUnsupported[slot].find( base ) == s_ConversationUnsupported[slot].end() )
                    s_ConversationUnsupported[slot][base] = full;
            }
        }
    }
    closedir( d );
}

static void EnsureConversationIndex()
{
    std::string sig = s_ModsDirectory;
    for( int slot = 0; slot < 2; ++slot )
    {
        const char* eff = ModManager::GetInstance().GetEffectiveActiveModDir( slot );
        sig += "|"; sig += s_ActiveMods[slot];
        sig += "|"; sig += ( eff != NULL ) ? eff : "";
        // Re-extraction under the same name/dir must rebuild: the
        // stamp (archive size+mtime) and root mtimes change with it.
        const char* stampRoots[2] = { eff, NULL };
        std::string namedRoot = std::string( s_ModsDirectory ) + "/" + s_ActiveMods[slot];
        stampRoots[1] = namedRoot.c_str();
        for( int r = 0; r < 2; ++r )
        {
            if( stampRoots[r] == NULL || stampRoots[r][0] == '\0' ) continue;
            struct stat st;
            char stampPath[1024];
            snprintf( stampPath, sizeof(stampPath), "%s/.extracted_stamp", stampRoots[r] );
            if( stat( stampPath, &st ) == 0 )
            {
                char buf[64];
                snprintf( buf, sizeof(buf), "|%lld:%lld",
                          (long long)st.st_mtime, (long long)st.st_size );
                sig += buf;
            }
            if( stat( stampRoots[r], &st ) == 0 )
            {
                char buf[64];
                snprintf( buf, sizeof(buf), "|d%lld", (long long)st.st_mtime );
                sig += buf;
            }
        }
    }
    if( sig == s_ConversationIndexSignature ) return;
    s_ConversationIndexSignature = sig;

    static const char* kSubs[] = { "CustomFiles", "CustomSounds", "AdditionalFiles", "" };
    // Quirk prefixes CheckModCandidateWithQuirks also serves
    // conversations/ from; index them under conversations/.
    static const char* kPrefixes[] = {
        "conversations",
        "scripts/cars/conversations",
        "scripts/cars/sound/dialog/conversations",
        "sound/conversations",
        "sound/dialog/conversations",
        "sound/dialog",
        "dialog",
        "dialog/conversations",
        "scripts/conversations",
        "scripts/sound/dialog/conversations",
        "scripts/dialog/conversations",
        "scripts/cars/sound/dialog"
    };
    const char* legacyDir = "/storage/emulated/0/simpsons_mods";
    for( int slot = 0; slot < 2; ++slot )
    {
        s_ConversationIndex[slot].clear();
        s_ConversationBasename[slot].clear();
        s_ConversationUnsupported[slot].clear();
        if( s_ActiveMods[slot][0] == '\0' ||
            strcasecmp( s_ActiveMods[slot], "none" ) == 0 ) continue;
        std::vector<std::string> roots;
        const char* eff = ModManager::GetInstance().GetEffectiveActiveModDir( slot );
        if( eff != NULL && eff[0] != '\0' ) roots.push_back( eff );
        roots.push_back( std::string( s_ModsDirectory ) + "/" + s_ActiveMods[slot] );
        if( strcmp( s_ModsDirectory, legacyDir ) != 0 )
            roots.push_back( std::string( legacyDir ) + "/" + s_ActiveMods[slot] );
        std::sort( roots.begin(), roots.end() );
        roots.erase( std::unique( roots.begin(), roots.end() ), roots.end() );
        for( size_t r = 0; r < roots.size(); ++r )
            for( size_t k = 0; k < sizeof(kSubs)/sizeof(kSubs[0]); ++k )
                for( size_t q = 0; q < sizeof(kPrefixes)/sizeof(kPrefixes[0]); ++q )
                {
                    std::string rel = kSubs[k][0] ? std::string(kSubs[k]) + "/" + kPrefixes[q]
                                                  : std::string(kPrefixes[q]);
                    std::vector<std::string> dirs;
                    FindSubdirsCI( roots[r], rel, dirs );
                    for( size_t i = 0; i < dirs.size(); ++i )
                        CollectConversationFiles( dirs[i], "conversations", 0,
                                                  s_ConversationIndex[slot], slot );
                }
        // Then anywhere else in the mod (basename only, pattern-gated).
        for( size_t r = 0; r < roots.size(); ++r )
        {
            for( size_t k = 0; k < sizeof(kSubs)/sizeof(kSubs[0]); ++k )
            {
                if( kSubs[k][0] == '\0' ) continue; // root handled below
                std::vector<std::string> dirs;
                FindSubdirsCI( roots[r], kSubs[k], dirs );
                for( size_t i = 0; i < dirs.size(); ++i )
                    CollectConversationPatternFiles( dirs[i], 0, slot );
            }
            // Files loose in the mod root itself (depth 8 = no recursion,
            // so the sub-roots above are not walked a second time).
            CollectConversationPatternFiles( roots[r], 8, slot );
        }
    }
    LOGI("[Mods] Conversation index built: mod1=%u mod2=%u files (basenames mod1=%u mod2=%u)",
         (unsigned)s_ConversationIndex[0].size(),
         (unsigned)s_ConversationIndex[1].size(),
         (unsigned)s_ConversationBasename[0].size(),
         (unsigned)s_ConversationBasename[1].size());
}

static bool ServeConversationBasenameHit( const std::string& foundPath,
                                          const std::string& cleanName, int slot,
                                          char* outPath, size_t outSize )
{
    struct stat st;
    if( stat( foundPath.c_str(), &st ) != 0 || !S_ISREG( st.st_mode ) )
        return false;
    std::string servePath = foundPath;
    // Round 65: a subfolder/AdditionalFiles .ogg/.wav must transcode
    // like the exact-path search does; serving it raw hands radsound
    // a non-RSD file and the cue fails despite the fallback hit.
    if( !HasUsableAudioExt( foundPath ) ) return false;
    std::string low = LowerPath( foundPath );
    while( !low.empty() && ( low.back() == ' ' || low.back() == '.' ) )
        low.pop_back();
    if( low.compare( low.size() - 4, 4, ".rsd" ) != 0 )
    {
        std::string rsdTarget = foundPath.substr( 0, foundPath.rfind( '.' ) ) + ".rsd";
        if( !TranscodeAudioToRsd( foundPath.c_str(), rsdTarget.c_str() ) )
        {
            LOGI("[Mods] Conversation basename hit but transcode failed mod %d: '%s' -> '%s'",
                 slot + 1, cleanName.c_str(), foundPath.c_str());
            return false;
        }
        servePath = rsdTarget;
    }
    strncpy( outPath, servePath.c_str(), outSize - 1 );
    outPath[ outSize - 1 ] = '\0';
    LOGI("[Mods] Conversation basename fallback mod %d: '%s' -> '%s'",
         slot + 1, cleanName.c_str(), outPath);
    return true;
}

static bool FindConversationByBasename( const std::string& cleanName, char* outPath, size_t outSize )
{
    std::string clean = LowerPath( cleanName );
    size_t slash = clean.rfind( '/' );
    std::string base = StripAudioExt( slash == std::string::npos
                                      ? clean : clean.substr( slash + 1 ) );
    // Only conversation requests: a conversations/ path, or a
    // conversation-pattern basename under some other prefix.
    if( clean.find( "conversations/" ) == std::string::npos &&
        !IsConversationPatternBase( base ) )
        return false;
    EnsureConversationIndex();

    // Candidate basenames: the request itself, then each layer's
    // redirection target (a redirect to a file outside the exact
    // conversations/ path used to dead-end here).
    std::vector<std::string> candidates;
    candidates.push_back( base );
    for( int slot = 1; slot >= 0; --slot )
    {
        std::string redirected;
        if( CheckPathRedirectionForSlot( slot, clean.c_str(), redirected ) )
        {
            std::string tgt = LowerPath( NormalizeModPath( redirected ) );
            size_t tSlash = tgt.rfind( '/' );
            std::string tgtBase = StripAudioExt( tSlash == std::string::npos
                                                 ? tgt : tgt.substr( tSlash + 1 ) );
            if( tgtBase != base )
                candidates.push_back( tgtBase );
        }
    }

    for( size_t c = 0; c < candidates.size(); ++c )
        for( int slot = 1; slot >= 0; --slot )
        {
            if( IsOccludedForLayer( slot, clean.c_str() ) ) continue;
            std::unordered_map<std::string,std::string>::const_iterator it =
                s_ConversationBasename[slot].find( candidates[c] );
            if( it != s_ConversationBasename[slot].end() &&
                ServeConversationBasenameHit( it->second, cleanName, slot,
                                              outPath, outSize ) )
                return true;
        }

    // Miss: name what almost matched, so the gamelog alone separates
    // "author did not ship it / shipped it under another name" from
    // "shipped somewhere the index does not look".
    for( int slot = 1; slot >= 0; --slot )
    {
        std::unordered_map<std::string,std::string>::const_iterator uit =
            s_ConversationUnsupported[slot].find( base );
        if( uit != s_ConversationUnsupported[slot].end() )
            LOGI("[Mods] Conversation file in unsupported format mod %d: '%s' -> '%s'",
                 slot + 1, cleanName.c_str(), uit->second.c_str());
    }
    std::string family = base;
    size_t u1 = base.find( '_' );
    size_t u2 = ( u1 == std::string::npos ) ? std::string::npos
                                            : base.find( '_', u1 + 1 );
    if( u2 != std::string::npos ) family = base.substr( 0, u2 + 1 );
    std::string speaker;
    size_t conv = base.find( "_convinit_" );
    if( conv == std::string::npos ) conv = base.find( "_noboxconv_" );
    if( conv != std::string::npos )
    {
        size_t codeStart = base.find( '_', conv + 1 );
        if( codeStart != std::string::npos )
        {
            size_t codeEnd = base.find( '_', codeStart + 1 );
            speaker = base.substr( codeStart,
                ( codeEnd == std::string::npos ? base.size() : codeEnd ) - codeStart + 1 );
        }
    }
    int nearLogged = 0;
    for( int slot = 1; slot >= 0 && nearLogged < 8; --slot )
        for( std::unordered_map<std::string,std::string>::const_iterator it =
                 s_ConversationBasename[slot].begin();
             it != s_ConversationBasename[slot].end() && nearLogged < 8; ++it )
        {
            if( it->first == base ) continue;
            if( it->first.compare( 0, family.size(), family ) == 0 ||
                ( speaker.size() > 2 &&
                  it->first.find( speaker ) != std::string::npos ) )
            {
                LOGI("[Mods] Conversation near-miss mod %d: wanted '%s', mod has '%s'",
                     slot + 1, base.c_str(), it->second.c_str());
                ++nearLogged;
            }
        }
    LOGI("[Mods] Conversation file not in any mod layer: '%s' (index mod1=%u mod2=%u, near-misses=%d)",
         cleanName.c_str(),
         (unsigned)s_ConversationBasename[0].size(),
         (unsigned)s_ConversationBasename[1].size(), nearLogged);
    return false;
}

bool radSdlDriveModProvidesConversationFile( const char* rawFileName )
{
    if( !s_ModsEnabled || rawFileName == NULL || rawFileName[0] == '\0' )
        return false;
    EnsureModIniLoaded();
    std::string clean = LowerPath( NormalizeModPath( rawFileName ) );
    if( clean.compare( 0, 14, "conversations/" ) != 0 ) return false;
    EnsureConversationIndex();
    std::string base = StripAudioExt( clean );
    for( int slot = 1; slot >= 0; --slot )
    {
        if( IsOccludedForLayer( slot, clean.c_str() ) ) continue;
        if( s_ConversationIndex[slot].count( base ) ) return true;
        // Redirection (e.g. conversations/*_kan*.rsd -> no.rsd):
        // provided when the target itself is in a mod layer.
        std::string redirected;
        if( CheckPathRedirectionForSlot( slot, clean.c_str(), redirected ) )
        {
            std::string tgtBase = StripAudioExt(
                LowerPath( NormalizeModPath( redirected ) ) );
            if( s_ConversationIndex[1].count( tgtBase ) ||
                s_ConversationIndex[0].count( tgtBase ) )
                return true;
        }
    }
    return false;
}

static bool CheckFallbackGamePath( const char* rawFileName, char* outPath, size_t outSize )
{
    if( s_FallbackGameDir[0] == '\0' || rawFileName == NULL || rawFileName[0] == '\0' )
    {
        return false;
    }

    std::string cleanName = NormalizeModPath( rawFileName );

    if( cleanName.empty() )
    {
        return false;
    }

    return CheckModCandidate( s_FallbackGameDir, NULL, cleanName.c_str(), outPath, outSize );
}

static bool DirectoryHasGameFiles( const char* dirPath )
{
    if( dirPath == NULL || dirPath[0] == '\0' )
    {
        return false;
    }

    DIR* dir = opendir( dirPath );
    if( dir == NULL )
    {
        return false;
    }

    bool hasFiles = false;
    struct dirent* ent;
    while( ( ent = readdir( dir ) ) != NULL )
    {
        if( ent->d_name[0] == '.' )
        {
            continue;
        }

        const char* dot = strrchr( ent->d_name, '.' );
        if( dot != NULL && strcasecmp( dot, ".rcf" ) == 0 )
        {
            hasFiles = true;
            break;
        }

        if( strcasecmp( ent->d_name, "scripts" ) == 0 ||
            strcasecmp( ent->d_name, "art" ) == 0 ||
            strcasecmp( ent->d_name, "sound" ) == 0 )
        {
            hasFiles = true;
            break;
        }
    }
    closedir( dir );
    return hasFiles;
}
#else
void radSdlDriveSetModsConfig( bool, const char*, const char*, bool, const char* ) {}
void radSdlDriveSetActiveMods( bool, const char*, const char*, const char* ) {}
#endif


//=============================================================================
// Public Functions 
//=============================================================================

//=============================================================================
// Function:    radSdlDriveFactory
//=============================================================================
// Description: This member is responsible for constructing a radSdlDriveObject.
//
// Parameters:  pointer to receive drive object
//              pointer to the drive name
//              allocator
//              
// Returns:     
//------------------------------------------------------------------------------

void radSdlDriveFactory
( 
    radDrive**         ppDrive, 
    const char*        pDriveName,
    radMemoryAllocator alloc
)
{
    //
    // Simply constuct the drive object.
    //
    *ppDrive = new( alloc ) radSdlDrive( pDriveName, alloc );
    rAssert( *ppDrive != NULL );
}


//=============================================================================
// Public Member Functions
//=============================================================================

//=============================================================================
// Function:    radSdlDrive::radSdlDrive
//=============================================================================

/*
radSdlDrive::radSdlDrive( const char* pdrivespec, radMemoryAllocator alloc )
    : 
    radDrive( ),
    m_OpenFiles( 0 ),
    m_pMutex( NULL )
{
    //
    // Create a mutex for lock/unlock
    //
    radThreadCreateMutex( &m_pMutex, alloc );
    rAssert( m_pMutex != NULL );

    //
    // Create the drive thread.
    //
    m_pDriveThread = new( alloc ) radDriveThread( m_pMutex, alloc );
    rAssert( m_pDriveThread != NULL );

    //
    // Copy the drivename
    //
    radGetDefaultDrive( m_DriveName );
    if ( strcmp(m_DriveName, pdrivespec ) != 0 )
    {
        strncpy( m_DriveName, pdrivespec, radFileDrivenameMax );
        strncpy( m_DrivePath, pdrivespec, radFileFilenameMax );
        m_DriveName[radFileDrivenameMax] = '\0';
        m_DrivePath[radFileFilenameMax] = '\0';
        SDL_strupr( m_DriveName );
        SDL_strlwr( m_DrivePath );
    }

    if(!m_DrivePath[0])
    {
#if SDL_MAJOR_VERSION < 3
#ifdef WIN32
        _getcwd( m_DrivePath, radFileFilenameMax );
        strncat(m_DrivePath, "/", radFileFilenameMax);
#else
        getcwd( m_DrivePath, radFileFilenameMax );
        strncat(m_DrivePath, "/", radFileFilenameMax);
#endif
#else
        char* cwd = SDL_GetCurrentDirectory();
        strncpy(m_DrivePath, cwd, radFileFilenameMax);
        SDL_free(cwd);
#endif
        m_DrivePath[radFileFilenameMax] = '\0';
    }

#if SDL_MAJOR_VERSION < 3
    m_Capabilities = ( radDriveWriteable | radDriveFile );
#else
    m_Capabilities = ( radDriveEnumerable | radDriveWriteable | radDriveDirectory | radDriveFile );
#endif
}
*/

//android change function
  /*
radSdlDrive::radSdlDrive(const char* pdrivespec, radMemoryAllocator alloc)
    :
    radDrive(),
    m_OpenFiles(0),
    m_pMutex(NULL)
{
    radThreadCreateMutex(&m_pMutex, alloc);
    rAssert(m_pMutex != NULL);

    m_pDriveThread = new(alloc) radDriveThread(m_pMutex, alloc);
    rAssert(m_pDriveThread != NULL);

    radGetDefaultDrive(m_DriveName);

    // ============================================================
    // CAMBIO AQUÍ: En Android IGNORAMOS pdrivespec para que NO pise
    // el root (a ti te llega "/" y te rompe m_DrivePath).
    // ============================================================
#if defined(RAD_ANDROID)
    (void)pdrivespec; // CAMBIO AQUÍ: evitar warning y NO usar pdrivespec
#else
    // Si te pasan drive spec (ej: "D:"), lo respetas
    if (pdrivespec && strcmp(m_DriveName, pdrivespec) != 0)
    {
        strncpy(m_DriveName, pdrivespec, radFileDrivenameMax);
        strncpy(m_DrivePath, pdrivespec, radFileFilenameMax);
        m_DriveName[radFileDrivenameMax] = '\0';
        m_DrivePath[radFileFilenameMax] = '\0';
        SDL_strupr(m_DriveName);

        // IMPORTANTE: solo lower-case en WIN32, nunca en Android
    #if defined(WIN32)
        SDL_strlwr(m_DrivePath);
    #endif
    }
#endif

    // ============================================================
    // CAMBIO AQUÍ: En Android FORZAMOS siempre el root a tu carpeta.
    // No dependemos de cwd, ni de pdrivespec, ni de nada.
    // ============================================================
#if defined(RAD_ANDROID)
    strncpy(m_DrivePath, "/data/data/org.libsdl.app/files/", radFileFilenameMax); // CAMBIO AQUÍ
    m_DrivePath[radFileFilenameMax] = '\0';                                      // CAMBIO AQUÍ
#else
    // Si no te han puesto drive path, defines el root por plataforma
    if (!m_DrivePath[0])
    {
    #if SDL_MAJOR_VERSION < 3
    #ifdef WIN32
        _getcwd(m_DrivePath, radFileFilenameMax);
    #else
        getcwd(m_DrivePath, radFileFilenameMax);
    #endif
        strncat(m_DrivePath, "/", radFileFilenameMax);
    #else
        char* cwd = SDL_GetCurrentDirectory();
        strncpy(m_DrivePath, cwd, radFileFilenameMax);
        SDL_free(cwd);
    #endif
        m_DrivePath[radFileFilenameMax] = '\0';
    }
#endif

    // ============================================================
    // CAMBIO AQUÍ: En Android NO hacemos strncat para añadir "/".
    // Ya viene con "/" en el literal; así evitas corrupción rara.
    // ============================================================
#if !defined(RAD_ANDROID)
    // (Opcional pero recomendable) asegurar "/" final siempre
    size_t len = strlen(m_DrivePath);
    if (len > 0 && m_DrivePath[len - 1] != '/' && len < radFileFilenameMax) {
        strncat(m_DrivePath, "/", radFileFilenameMax - len - 1);
    }
#endif

#if SDL_MAJOR_VERSION < 3
    m_Capabilities = (radDriveWriteable | radDriveFile);
#else
    m_Capabilities = (radDriveEnumerable | radDriveWriteable | radDriveDirectory | radDriveFile);
#endif

#ifdef RAD_ANDROID
    // Logs útiles para confirmar que ya NO sale "???p/"
    LOGI("radSdlDrive ctor: pdrivespec='%s'", pdrivespec ? pdrivespec : "(null)");
    LOGI("radSdlDrive ctor: m_DriveName='%s'", m_DriveName);
    LOGI("radSdlDrive ctor: m_DrivePath='%s'", m_DrivePath);

    // Comprueba que el root existe y que sound/ existe
    LogPathStatus("DrivePath", m_DrivePath);
    LogPathStatus("SoundDir", "/data/data/org.libsdl.app/files/sound");

    char cwd[512];
    if (getcwd(cwd, sizeof(cwd))) {
        LOGI("radSdlDrive ctor: getcwd()='%s'", cwd);
    } else {
        LOGI("radSdlDrive ctor: getcwd() FAIL errno=%d (%s)", errno, strerror(errno));
    }
#endif
}
*/
  // android change function
radSdlDrive::radSdlDrive(const char* pdrivespec, radMemoryAllocator alloc)
    :
    radDrive(),
    m_OpenFiles(0),
    m_pMutex(NULL)
{
    radThreadCreateMutex(&m_pMutex, alloc);
    rAssert(m_pMutex != NULL);

    m_pDriveThread = new(alloc) radDriveThread(m_pMutex, alloc);
    rAssert(m_pDriveThread != NULL);

    radGetDefaultDrive(m_DriveName);

    // ============================================================
    // CAMBIO AQUÍ: En Android IGNORAMOS pdrivespec para que NO pise
    // el root (a ti te llega "/" y te rompe m_DrivePath).
    // ============================================================
#if defined(RAD_ANDROID)
    (void)pdrivespec; // CAMBIO AQUÍ
#else
    // Si te pasan drive spec (ej: "D:"), lo respetas
    if (pdrivespec && strcmp(m_DriveName, pdrivespec) != 0)
    {
        strncpy(m_DriveName, pdrivespec, radFileDrivenameMax);
        strncpy(m_DrivePath, pdrivespec, radFileFilenameMax);
        m_DriveName[radFileDrivenameMax] = '\0';
        m_DrivePath[radFileFilenameMax] = '\0';
        SDL_strupr(m_DriveName);

    #if defined(WIN32)
        SDL_strlwr(m_DrivePath);
    #endif
    }
#endif

    // ============================================================
    // Android: Use unified shared storage "Simpsons Hit and Run/files/"
    // with automatic fallback to legacy "Android/data/<pkg>/files/".
    // ============================================================
#if defined(RAD_ANDROID)
    mkdir( "/storage/emulated/0/Simpsons Hit and Run", 0777 );
    mkdir( "/storage/emulated/0/Simpsons Hit and Run/files", 0777 );
    mkdir( "/storage/emulated/0/Simpsons Hit and Run/mods", 0777 );

    const char* publicFiles = "/storage/emulated/0/Simpsons Hit and Run/files/";
    const char* ext = SDL_AndroidGetExternalStoragePath();

    bool publicHasFiles = DirectoryHasGameFiles( "/storage/emulated/0/Simpsons Hit and Run/files" );
    bool legacyHasFiles = ( ext && ext[0] ) ? DirectoryHasGameFiles( ext ) : false;

    if( publicHasFiles )
    {
        strncpy( m_DrivePath, publicFiles, radFileFilenameMax );
        m_DrivePath[ radFileFilenameMax ] = '\0';

        if( ext && ext[0] )
        {
            strncpy( s_FallbackGameDir, ext, sizeof( s_FallbackGameDir ) - 1 );
            s_FallbackGameDir[ sizeof( s_FallbackGameDir ) - 1 ] = '\0';
        }
        LOGI("[Drive] Active root: public folder '%s' (fallback: '%s')", m_DrivePath, s_FallbackGameDir);
    }
    else if( legacyHasFiles )
    {
        strncpy( m_DrivePath, ext, radFileFilenameMax );
        m_DrivePath[ radFileFilenameMax ] = '\0';

        strncpy( s_FallbackGameDir, publicFiles, sizeof( s_FallbackGameDir ) - 1 );
        s_FallbackGameDir[ sizeof( s_FallbackGameDir ) - 1 ] = '\0';
        LOGI("[Drive] Active root: legacy external storage '%s' (fallback: '%s')", m_DrivePath, s_FallbackGameDir);
    }
    else
    {
        strncpy( m_DrivePath, publicFiles, radFileFilenameMax );
        m_DrivePath[ radFileFilenameMax ] = '\0';

        if( ext && ext[0] )
        {
            strncpy( s_FallbackGameDir, ext, sizeof( s_FallbackGameDir ) - 1 );
            s_FallbackGameDir[ sizeof( s_FallbackGameDir ) - 1 ] = '\0';
        }
        LOGI("[Drive] Defaulting root to public folder: '%s'", m_DrivePath);
    }

#else
    // Si no te han puesto drive path, defines el root por plataforma
    if (!m_DrivePath[0])
    {
    #if SDL_MAJOR_VERSION < 3
    #ifdef WIN32
        _getcwd(m_DrivePath, radFileFilenameMax);
    #else
        getcwd(m_DrivePath, radFileFilenameMax);
    #endif
        strncat(m_DrivePath, "/", radFileFilenameMax);
    #else
        char* cwd = SDL_GetCurrentDirectory();
        strncpy(m_DrivePath, cwd, radFileFilenameMax);
        SDL_free(cwd);
    #endif
        m_DrivePath[radFileFilenameMax] = '\0';
    }
#endif

    // ============================================================
    // CAMBIO AQUÍ: asegurar "/" final SOLO si no lo trae ya.
    // (En Android ya lo construimos con "/" al final, pero lo dejo
    //  defensivo por si cambias el snprintf en el futuro)
    // ============================================================
    size_t len = strlen(m_DrivePath);
    if (len > 0 && m_DrivePath[len - 1] != '/' && len < radFileFilenameMax) {
        strncat(m_DrivePath, "/", radFileFilenameMax - len - 1);
    }

#if defined(RAD_ANDROID)
    strncpy( s_MainGameDir, m_DrivePath, sizeof(s_MainGameDir) - 1 );
    s_MainGameDir[ sizeof(s_MainGameDir) - 1 ] = '\0';
    size_t mgLen = strlen(s_MainGameDir);
    if( mgLen > 0 && s_MainGameDir[mgLen - 1] == '/' ) {
        s_MainGameDir[mgLen - 1] = '\0';
    }

    size_t fLen = strlen(s_FallbackGameDir);
    if (fLen > 0 && s_FallbackGameDir[fLen - 1] != '/' && fLen < sizeof(s_FallbackGameDir)) {
        strncat(s_FallbackGameDir, "/", sizeof(s_FallbackGameDir) - fLen - 1);
    }
#endif

#if SDL_MAJOR_VERSION < 3
    m_Capabilities = (radDriveWriteable | radDriveFile);
#else
    m_Capabilities = (radDriveEnumerable | radDriveWriteable | radDriveDirectory | radDriveFile);
#endif

#ifdef RAD_ANDROID
    // CAMBIO AQUÍ: logs para verificar que ya apunta donde toca
    //LOGI("radSdlDrive ctor: ext='%s'", ext ? ext : "(null)");
    //LOGI("radSdlDrive ctor: m_DriveName='%s'", m_DriveName);
    //LOGI("radSdlDrive ctor: m_DrivePath='%s'", m_DrivePath);

    LogPathStatus("DrivePath", m_DrivePath);

    // CAMBIO AQUÍ: comprobar subcarpeta sound relativa a root
    // (evita hardcodear /data/data/..., ahora cuelga de m_DrivePath)
    char soundPath[radFileFilenameMax + 1];
    snprintf(soundPath, sizeof(soundPath), "%ssound", m_DrivePath);
    LogPathStatus("SoundDir", soundPath);
#endif
}

  
  
//=============================================================================
// Function:    radSdlDrive::~radSdlDrive
//=============================================================================

radSdlDrive::~radSdlDrive( void )
{
    m_pMutex->Release( );
    m_pDriveThread->Release( );
}

//=============================================================================
// Function:    radSdlDrive::Lock
//=============================================================================
// Description: Start a critical section
//
// Parameters:  
//
// Returns:     
//------------------------------------------------------------------------------

void radSdlDrive::Lock( void )
{
    m_pMutex->Lock( );
}

//=============================================================================
// Function:    radSdlDrive::Unlock
//=============================================================================
// Description: End a critical section
//
// Parameters:  
//
// Returns:     
//------------------------------------------------------------------------------

void radSdlDrive::Unlock( void )
{
    m_pMutex->Unlock( );
}

//=============================================================================
// Function:    radSdlDrive::GetCapabilities
//=============================================================================

unsigned int radSdlDrive::GetCapabilities( void )
{
    return m_Capabilities;
}

//=============================================================================
// Function:    radGcnDVDDrive::GetDriveName
//=============================================================================

const char* radSdlDrive::GetDriveName( void )
{
    return m_DriveName;
}

//=============================================================================
// Function:    radSdlDrive::Initialize
//=============================================================================

radDrive::CompletionStatus radSdlDrive::Initialize( void )
{
    SetMediaInfo();

    //
    // Success
    //
    m_LastError = Success;
    return Complete;
}

//=============================================================================
// Function:    radSdlDrive::OpenFile
//=============================================================================

radDrive::CompletionStatus radSdlDrive::OpenFile
( 
    const char*         fileName, 
    radFileOpenFlags    flags, 
    bool                writeAccess, 
    radFileHandle*      pHandle, 
    unsigned int*       pSize 
)
{
    //
    // Build the full filename
    //
    char fullName[ radFileFilenameMax + 1 ];
    BuildFileSpec( fileName, fullName, radFileFilenameMax + 1 );

#if defined(RAD_ANDROID)
    char modFileSpec[ 1024 ];
    // Mods intercept reads only: a write (save/config) must never be
    // redirected into a mod folder or shadowed by a mod file.
    if( flags == OpenExisting && !writeAccess &&
        FindModFile( fileName, modFileSpec, sizeof(modFileSpec) ) )
    {
        LOGI("[Mods] Intercepted file: '%s' -> '%s'", fileName, modFileSpec);
        strncpy( fullName, modFileSpec, radFileFilenameMax );
        fullName[ radFileFilenameMax ] = '\0';
    }
    else if( flags == OpenExisting && access( fullName, R_OK ) != 0 )
    {
        char fallbackSpec[ 1024 ];
        if( CheckFallbackGamePath( fileName, fallbackSpec, sizeof(fallbackSpec) ) )
        {
            LOGI("[Drive] Fallback game file: '%s' -> '%s'", fileName, fallbackSpec);
            strncpy( fullName, fallbackSpec, radFileFilenameMax );
            fullName[ radFileFilenameMax ] = '\0';
        }
        else if( ( fileName && strstr( fileName, "empty.spt" ) != NULL ) || strstr( fullName, "empty.spt" ) != NULL )
        {
            const char* dummyPath = "/data/local/tmp/shar_empty.spt";
            int fd = open( dummyPath, O_CREAT | O_RDWR, 0666 );
            if( fd < 0 )
            {
                dummyPath = "/tmp/shar_empty.spt";
                fd = open( dummyPath, O_CREAT | O_RDWR, 0666 );
            }
            if( fd >= 0 )
            {
                close( fd );
                LOGI("[Drive] Generated dummy empty script for '%s' -> '%s'", fileName, dummyPath);
                strncpy( fullName, dummyPath, radFileFilenameMax );
                fullName[ radFileFilenameMax ] = '\0';
            }
        }
    }
#endif

    //
    // Translate flags to SDL
    //
    const char* createFlags;
    switch( flags )
    {
    case OpenExisting:
        createFlags = writeAccess ? "rb+" : "rb";
        break;
    case OpenAlways:
        createFlags = "ab+";
        break;
    case CreateAlways:
        createFlags = "wb+";
        break;
    default:
        rAssertMsg( false, "radFileSystem: sdldrive: attempting to open file with unknown flag" );
        return Error;
    }
	
	
    #if defined(RAD_ANDROID) && defined(RAD_DEBUG)
    LOGI("OpenFile: fileName='%s' -> fullName='%s' mode='%s'",
         fileName ? fileName : "(null)",
         fullName,
         createFlags ? createFlags : "(null)");

    // ¿Existe? ¿se puede leer?
    errno = 0;
    int a = access(fullName, R_OK);
    LOGI("OpenFile: access(R_OK)=%d errno=%d (%s)", a, errno, strerror(errno));
#endif


#if SDL_MAJOR_VERSION < 3
    *pHandle = SDL_RWFromFile(fullName, createFlags);
#else
#if defined(RAD_ANDROID) && defined(RAD_DEBUG)
        LOGI("OpenFile FAILED: fullName='%s' errno=%d (%s) SDL_GetError='%s'",
             fullName, errno, strerror(errno), SDL_GetError());
#endif

    *pHandle = SDL_IOFromFile( fullName, createFlags );
#endif

    if ( *pHandle )
    {
        m_OpenFiles++;
#if SDL_MAJOR_VERSION < 3
        *pSize = SDL_RWsize( (SDL_RWops*)*pHandle );
#else
        *pSize = SDL_GetIOSize( (SDL_IOStream*)*pHandle );
#endif
        m_LastError = Success;
        return Complete;
    }
    else
    {
#if defined(RAD_ANDROID)
        // Read misses on loose disk normally fall back to radCementLibraryAfterDrive (.rcf);
        // FileOpenRequest logs genuinely missing files after RCF lookup fails. Only log write open failures here.
        if( s_pRadSdlDriveLogHook != NULL && createFlags != NULL &&
            ( strchr( createFlags, 'w' ) != NULL || strchr( createFlags, '+' ) != NULL ) )
        {
            char failBuf[ 512 ];
            snprintf( failBuf, sizeof( failBuf ), "Failed to open file for write: '%s' (full path: '%s', mode: '%s', SDL_Error: '%s')",
                      fileName ? fileName : "(null)", fullName, createFlags, SDL_GetError() );
            s_pRadSdlDriveLogHook( "FileIO", failBuf );
        }
#endif
        m_LastError = FileNotFound;
        return Error;
    }
}

//=============================================================================
// Function:    radSdlDrive::CloseFile
//=============================================================================

radDrive::CompletionStatus radSdlDrive::CloseFile( radFileHandle handle, const char* fileName )
{
#if SDL_MAJOR_VERSION < 3
    SDL_RWclose( (SDL_RWops*)handle );
#else
    SDL_CloseIO( (SDL_IOStream*)handle );
#endif
    m_OpenFiles--;
    return Complete;
}

//=============================================================================
// Function:    radSdlDrive::ReadFile
//=============================================================================

radDrive::CompletionStatus radSdlDrive::ReadFile
( 
    radFileHandle   handle, 
    const char*     fileName,
    IRadFile::BufferedReadState buffState,
    unsigned int    position, 
    void*           pData, 
    unsigned int    bytesToRead, 
    unsigned int*   bytesRead, 
    radMemorySpace  pDataSpace 
)
{
    rAssertMsg( pDataSpace == radMemorySpace_Local, 
                "radFileSystem: radSdlDrive: External memory not supported for reads." );

    //
    // set file pointer
    //
#if SDL_MAJOR_VERSION < 3
    if ( SDL_RWseek( (SDL_RWops*)handle, position, RW_SEEK_SET ) >= 0 )
    {
        if (SDL_RWread( (SDL_RWops*)handle, pData, 1, bytesToRead ) > 0 )
        {
#else
    if ( SDL_SeekIO( (SDL_IOStream*)handle, position, SDL_IO_SEEK_SET ) >= 0 )
    {
        if ( SDL_ReadIO( (SDL_IOStream*)handle, pData, bytesToRead ) > 0 )
        {
#endif
            //
            // Successful read!
            //
            
            //
            // Change this during buffered read!!
            //
            *bytesRead = bytesToRead;
            m_LastError = Success;
            return Complete;
        }
    }

    //
    // Failed!
    //
    m_LastError = FileNotFound;
    return Error;
}

//=============================================================================
// Function:    radSdlDrive::WriteFile
//=============================================================================

radDrive::CompletionStatus radSdlDrive::WriteFile
( 
    radFileHandle     handle,
    const char*       fileName,
    IRadFile::BufferedReadState buffState,
    unsigned int      position, 
    const void*       pData, 
    unsigned int      bytesToWrite, 
    unsigned int*     bytesWritten, 
    unsigned int*     pSize, 
    radMemorySpace    pDataSpace 
)
{
    if ( !( m_Capabilities & radDriveWriteable ) )
    {
        rWarningMsg( m_Capabilities & radDriveWriteable, "This drive does not support the WriteFile function." );
        return Error;
    }

    rAssertMsg( pDataSpace == radMemorySpace_Local, 
                "radFileSystem: radSdlDrive: External memory not supported for reads." );

    //
    // do the write
    //
#if SDL_MAJOR_VERSION < 3
    if ( SDL_RWseek( (SDL_RWops*)handle, position, RW_SEEK_SET ) >= 0 )
    {
        *bytesWritten = SDL_RWwrite( (SDL_RWops*)handle, pData, 1, bytesToWrite );
#else
    if ( SDL_SeekIO( (SDL_IOStream*)handle, position, SDL_IO_SEEK_SET ) >= 0 )
    {
        *bytesWritten = SDL_WriteIO( (SDL_IOStream*)handle, pData, bytesToWrite );
#endif
        if ( *bytesWritten == bytesToWrite )
        {
            //
            // Sucessful write
            //
#if SDL_MAJOR_VERSION < 3
            *pSize = SDL_RWsize( (SDL_RWops*)handle );
#else
            *pSize = SDL_GetIOSize( (SDL_IOStream*)handle );
#endif
            m_LastError = Success;
            return Complete;
        }
    }

    //
    // Failed!
    //
    m_LastError = FileNotFound;
    return Error;
}

#if SDL_MAJOR_VERSION > 2
//=============================================================================
// Function:    radSdlDrive::FindFirst
//=============================================================================

radDrive::CompletionStatus radSdlDrive::FindFirst
( 
    const char*                 searchSpec, 
    IRadDrive::DirectoryInfo*   pDirectoryInfo, 
    radFileDirHandle*           pHandle,
    bool                        firstSearch
)
{
    //
    // Find first
    //
    const char* pattern = strrchr(searchSpec, '\\');
    std::string path;
    if (!pattern)
        pattern = strrchr(searchSpec, '/');
    if (pattern)
        path = std::string(searchSpec, pattern - searchSpec);
    else
        pattern = searchSpec;
    path = m_DrivePath + path;
    std::replace(path.begin(), path.end(), '\\', '/');

    char** handle = SDL_GlobDirectory( path.c_str(), pattern, SDL_GLOB_CASEINSENSITIVE, NULL );
    if ( handle )
    {
        SDL_PathInfo info;
        if ( SDL_GetPathInfo( handle[0], &info))
            m_LastError = TranslateDirInfo( pDirectoryInfo, &info, pHandle );
        else
            m_LastError = TranslateDirInfo( pDirectoryInfo, NULL, pHandle );
        // HACK: We don't need the first element anymore, so use it to store the iterator
        ((char***)handle)[0] = handle;
    }
    else
    {
        m_LastError = FileNotFound;
    }

    //
    // Fill in our directory info structure
    //
    if ( m_LastError == Success )
    {
        return Complete;
    }
    else
    {
        return Error;
    }
}

//=============================================================================
// Function:    radSdlDrive::FindNext
//=============================================================================

radDrive::CompletionStatus radSdlDrive::FindNext( radFileDirHandle* pHandle, IRadDrive::DirectoryInfo* pDirectoryInfo )
{
    //
    // If we don't have a handle, return file not found.
    //
    if ( *pHandle == NULL )
    {
        m_LastError = FileNotFound;
        return Error;
    }

    //
    // Find the next entry
    //
    char*** handle = (char***)*pHandle;
    *handle++;
    SDL_PathInfo info;
    if ( SDL_GetPathInfo(  **handle, &info ))
        m_LastError = TranslateDirInfo( pDirectoryInfo, &info, pHandle );
    else
        m_LastError = TranslateDirInfo( pDirectoryInfo, NULL, pHandle );
    
    if ( m_LastError == Success )
    {
        m_LastError = Success;
        return Complete;
    }
    else
    {
        m_LastError = FileNotFound;
        return Error;
    }
}

//=============================================================================
// Function:    radSdlDrive::FindClose
//=============================================================================

radDrive::CompletionStatus radSdlDrive::FindClose( radFileDirHandle* pHandle )
{
    SDL_free( *pHandle );
    *pHandle = NULL;

    return Complete;
}

//=============================================================================
// Function:    radSdlDrive::CreateDir
//=============================================================================

radDrive::CompletionStatus radSdlDrive::CreateDir( const char* pName )
{
    rWarningMsg( m_Capabilities & radDriveDirectory, 
        "This drive does not support the CreateDir function." );

    //
    // Build the full filename
    //
    char fullSpec[ radFileFilenameMax + 1 ];
    BuildFileSpec( pName, fullSpec, radFileFilenameMax + 1 );

    if ( SDL_CreateDirectory( fullSpec ) )
    {
        m_LastError = Success;
        return Complete;
    }
    else
    {
        m_LastError = FileNotFound;
        return Error;
    }
}

//=============================================================================
// Function:    radSdlDrive::DestroyDir
//=============================================================================

radDrive::CompletionStatus radSdlDrive::DestroyDir( const char* pName )
{
    rWarningMsg( m_Capabilities & radDriveDirectory,
        "This drive does not support the DestroyDir function." );

    //
    // Someday check if pName is a dir!
    //

    //
    // Build the full filename
    //
    char fullSpec[ radFileFilenameMax + 1 ];
    BuildFileSpec( pName, fullSpec, radFileFilenameMax + 1 );

    if ( SDL_RemovePath( fullSpec ) )
    {
        m_LastError = Success;
        return Complete;
    }
    else
    {
        m_LastError = FileNotFound;
        return Error;
    }
}

//=============================================================================
// Function:    radSdlDrive::DestroyFile
//=============================================================================

radDrive::CompletionStatus radSdlDrive::DestroyFile( const char* filename )
{
    rWarningMsg( m_Capabilities & radDriveWriteable, "This drive does not support the DestroyFile function." );

    //
    // Someday check if the file is open!
    //

    //
    // Build the full filename
    //
    char fullSpec[ radFileFilenameMax + 1 ];
    BuildFileSpec( filename, fullSpec, radFileFilenameMax + 1 );

    if ( SDL_RemovePath( fullSpec ) )
    {
        m_LastError = Success;
        return Complete;
    }
    else
    {
        m_LastError = FileNotFound;
        return Error;
    }
}
#endif

//=============================================================================
// Private Member Functions
//=============================================================================

//=============================================================================
// Function:    radSdlDrive::SetMediaInfo
//=============================================================================

void radSdlDrive::SetMediaInfo( void )
{
    //
    // Get volume information.
    //
    const char* realDriveName = m_DriveName;

    //rAssert( strlen( realDriveName ) == 2 );
    strcpy(m_MediaInfo.m_VolumeName, realDriveName );
    //strcat(m_MediaInfo.m_VolumeName, "\\");

    m_MediaInfo.m_SectorSize = SDL_DEFAULT_SECTOR_SIZE;

    /*
    if(!error)
    {
        m_MediaInfo.m_MediaState = IRadDrive::MediaInfo::MediaPresent;
        m_MediaInfo.m_FreeSpace = space.free;

        //
        // No file limit, so set it to the available space
        //
        m_MediaInfo.m_FreeFiles = space.available / m_MediaInfo.m_SectorSize;
        m_LastError = Success;
    }
    else
    */
    {
        //
        // Don't have media info, so fill structure in with dummy info
        //
        m_MediaInfo.m_MediaState = IRadDrive::MediaInfo::MediaPresent;
        m_MediaInfo.m_FreeSpace = UINT_MAX;
        m_MediaInfo.m_FreeFiles = m_MediaInfo.m_FreeSpace / m_MediaInfo.m_SectorSize;
        m_LastError = Success;
    }
}

//=============================================================================
// Function:    radSdlDrive::BuildFileSpec
//=============================================================================

void radSdlDrive::BuildFileSpec( const char* fileName, char* fullName, unsigned int size )
{
    std::string path(m_DrivePath);
    path += fileName;
    std::replace(path.begin(), path.end(), '\\', '/');

    strncpy( fullName, path.c_str(), size - 1 );
    fullName[ size - 1 ] = '\0';
}

#if SDL_MAJOR_VERSION > 2
//=============================================================================
// Function:    radSdlDrive::TranslateDirInfo
//=============================================================================
// Description: Translate the directory info and return an error status. A handle
//              with value directory_iterator() means the find_first/next call
//              failed and needs to be checked if something went wrong or if the
//              search just ended.
//
// Parameters:  
//              
// Returns:     
//------------------------------------------------------------------------------

radFileError radSdlDrive::TranslateDirInfo
( 
    IRadDrive::DirectoryInfo*   pDirectoryInfo, 
    const SDL_PathInfo*         pPathInfo,
    const radFileDirHandle*     pHandle
)
{
    char*** handle = (char***)*pHandle;
    if ( !pPathInfo || !*handle )
    {
        //
        // Either we failed or we're out of games.
        //
        if ( !pPathInfo )
        {
            return FileNotFound;
        }
        else
        {
            pDirectoryInfo->m_Name[0] = '\0';
            pDirectoryInfo->m_Type = IRadDrive::DirectoryInfo::IsDone;
        }
    }
    else
    {
        strncpy( pDirectoryInfo->m_Name, **handle, radFileFilenameMax );
        pDirectoryInfo->m_Name[ radFileFilenameMax ] = '\0';

        if ( pPathInfo->type == SDL_PATHTYPE_DIRECTORY )
        {
            pDirectoryInfo->m_Type = IRadDrive::DirectoryInfo::IsDirectory;
        }
        else
        {
            pDirectoryInfo->m_Type = IRadDrive::DirectoryInfo::IsFile;
        }
    }
    return Success;
}
#endif
