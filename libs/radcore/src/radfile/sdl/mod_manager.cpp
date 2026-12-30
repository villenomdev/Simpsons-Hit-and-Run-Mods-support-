#include "mod_manager.hpp"
#include "mod_archive.hpp"
#include "modloader_lua.hpp"
#include <radfile.hpp>

extern void radSdlDriveSetActiveMods( bool enabled, const char* modsDir, const char* activeMod, const char* activeMod2 );

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>

#if defined(RAD_ANDROID)
#include <android/log.h>
#define LOG_TAG "SHAR_ModManager"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)
#else
#define LOGI(...) printf(__VA_ARGS__)
#define LOGE(...) fprintf(stderr, __VA_ARGS__)
#endif

ModManager& ModManager::GetInstance()
{
    static ModManager s_instance;
    return s_instance;
}

ModManager::ModManager()
:   m_scanned( false ),
    m_bootInitialized( false ),
    m_modsEnabled( true ),
    m_persistenceCallback( NULL ),
    m_logCallback( NULL )
{
    m_activeModIndex[0] = m_activeModIndex[1] = 0;
    m_activeModName[0][0] = m_activeModName[1][0] = '\0';
    m_effectiveModDir[0][0] = m_effectiveModDir[1][0] = '\0';
    m_lastError[ 0 ] = '\0';
    strncpy( m_baseModsDir, "/storage/emulated/0/Simpsons Hit and Run/mods", sizeof(m_baseModsDir) - 1 );
    m_baseModsDir[ sizeof(m_baseModsDir) - 1 ] = '\0';
}

ModManager::~ModManager()
{
}

void ModManager::NotifyLog( const char* category, const char* fmt, ... )
{
    char buf[512];
    va_list args;
    va_start( args, fmt );
    vsnprintf( buf, sizeof(buf), fmt, args );
    va_end( args );

    LOGI( "[%s] %s", category, buf );
    if( m_logCallback != NULL )
    {
        m_logCallback( category, buf );
    }
}

void ModManager::ParseMetaIniInfo( const std::string& folderOrArchive, ModEntry& entry )
{
    // Try to find Meta.ini in folder
    std::string metaPath = folderOrArchive + "/Meta.ini";
    FILE* f = fopen( metaPath.c_str(), "r" );
    if( !f )
    {
        // Try subfolder
        std::string subMeta = folderOrArchive + "/" + entry.name + "/Meta.ini";
        f = fopen( subMeta.c_str(), "r" );
    }

    if( f )
    {
        char line[512];
        while( fgets( line, sizeof(line), f ) )
        {
            char* p = line;
            while( *p == ' ' || *p == '\t' ) p++;
            char* eq = strchr( p, '=' );
            if( eq )
            {
                *eq = '\0';
                char* key = p;
                char* val = eq + 1;
                // trim val
                size_t vlen = strlen( val );
                while( vlen > 0 && ( val[vlen - 1] == '\r' || val[vlen - 1] == '\n' || val[vlen - 1] == ' ' ) )
                {
                    val[--vlen] = '\0';
                }
                if( strcasecmp( key, "Title" ) == 0 && entry.displayName == entry.name )
                {
                    entry.displayName = val;
                }
                else if( strcasecmp( key, "Description" ) == 0 )
                {
                    entry.description = val;
                }
                else if( strcasecmp( key, "Version" ) == 0 )
                {
                    entry.version = val;
                }
            }
        }
        fclose( f );
    }
}

void ModManager::ScanAvailableMods()
{
    m_mods.clear();

    // Entry 0 is always "None (Vanilla)"
    ModEntry noneEntry;
    noneEntry.name = "None";
    noneEntry.displayName = "None (Vanilla)";
    noneEntry.description = "Play original game without any mods loaded";
    noneEntry.version = "";
    noneEntry.fullPath = "";
    noneEntry.isArchive = false;
    noneEntry.isActive = ( m_activeModName[0][0] == '\0' && m_activeModName[1][0] == '\0' );
    m_mods.push_back( noneEntry );

    DIR* dir = opendir( m_baseModsDir );
    if( dir != NULL )
    {
        std::vector<ModEntry> foundMods;
        struct dirent* ent;
        while( ( ent = readdir( dir ) ) != NULL )
        {
            if( ent->d_name[0] == '.' ) continue;
            if( strcasecmp( ent->d_name, "CustomFiles" ) == 0 ||
                strcasecmp( ent->d_name, "AdditionalFiles" ) == 0 ||
                strcasecmp( ent->d_name, ".mod_cache" ) == 0 )
            {
                continue;
            }

            char fullPath[1024];
            snprintf( fullPath, sizeof(fullPath), "%s/%s", m_baseModsDir, ent->d_name );
            struct stat st;
            if( stat( fullPath, &st ) != 0 ) continue;

            if( S_ISDIR( st.st_mode ) )
            {
                ModEntry entry;
                entry.name = ent->d_name;
                entry.displayName = ent->d_name;
                entry.fullPath = fullPath;
                entry.isArchive = false;
                entry.isActive = false;
                ParseMetaIniInfo( fullPath, entry );
                foundMods.push_back( entry );
            }
            else if( S_ISREG( st.st_mode ) )
            {
                const char* dot = strrchr( ent->d_name, '.' );
                if( dot != NULL && ( strcasecmp( dot, ".lmlm" ) == 0 || strcasecmp( dot, ".zip" ) == 0 ) )
                {
                    std::string baseName( ent->d_name, dot - ent->d_name );
                    ModEntry entry;
                    entry.name = baseName;
                    entry.displayName = baseName;
                    entry.fullPath = fullPath;
                    entry.isArchive = true;
                    entry.isActive = false;
                    // Check if already extracted in cache to parse Meta.ini
                    char cacheDir[1024];
                    snprintf( cacheDir, sizeof(cacheDir), "/storage/emulated/0/Simpsons Hit and Run/files/.mod_cache/%s", baseName.c_str() );
                    ParseMetaIniInfo( cacheDir, entry );
                    foundMods.push_back( entry );
                }
            }
        }
        closedir( dir );

        // Sort found mods alphabetically
        std::sort( foundMods.begin(), foundMods.end(), []( const ModEntry& a, const ModEntry& b ) {
            return strcasecmp( a.displayName.c_str(), b.displayName.c_str() ) < 0;
        });

        for( size_t i = 0; i < foundMods.size(); ++i )
        {
            m_mods.push_back( foundMods[i] );
        }
    }

    for( int slot = 0; slot < 2; ++slot )
    {
        m_activeModIndex[slot] = 0;
        if( !IsVanillaName( m_activeModName[slot] ) )
        {
            int idx = FindModIndex( m_activeModName[slot] );
            if( idx > 0 && idx != m_activeModIndex[0] )
            {
                m_activeModIndex[slot] = idx;
                m_mods[idx].isActive = true;
                m_mods[0].isActive = false;
            }
        }
    }

    m_scanned = true;
    LOGI( "[ModManager] Discovered %u mods in '%s' (Active 1: '%s', Active 2 overlay: '%s')",
          (unsigned int)m_mods.size() - 1, m_baseModsDir,
          m_activeModName[0][0] ? m_activeModName[0] : "None",
          m_activeModName[1][0] ? m_activeModName[1] : "None" );
}


bool ModManager::IsVanillaName( const char* modName )
{
    return modName == NULL || modName[0] == '\0' || strcasecmp( modName, "None" ) == 0;
}

int ModManager::FindModIndex( const char* modName ) const
{
    if( IsVanillaName( modName ) ) return 0;
    for( size_t i = 1; i < m_mods.size(); ++i )
    {
        if( strcasecmp( m_mods[i].name.c_str(), modName ) == 0 ||
            strcasecmp( m_mods[i].displayName.c_str(), modName ) == 0 )
        {
            return (int)i;
        }
    }
    return -1;
}

bool ModManager::ResolveModDir( int matchIdx, char* outDir, size_t outSize,
                                ModProgressCallback pfnProgress, void* userData )
{
    ModEntry& selected = m_mods[matchIdx];
    if( selected.isArchive )
    {
        // Each archive keeps its own .mod_cache/<name> extraction, so
        // two active archives never share or clobber a cache folder.
        char cacheDir[1024];
        snprintf( cacheDir, sizeof(cacheDir), "/storage/emulated/0/Simpsons Hit and Run/files/.mod_cache/%s", selected.name.c_str() );
        if( !ModArchive::IsExtractionUpToDate( selected.fullPath.c_str(), cacheDir ) )
        {
            NotifyLog( "Mods", "Unpacking mod archive '%s' to cache...", selected.name.c_str() );
            if( !ModArchive::ExtractArchive( selected.fullPath.c_str(), cacheDir, pfnProgress, userData ) )
            {
                snprintf( m_lastError, sizeof(m_lastError), "Failed to unpack '%s'. Archive may be corrupt or storage is full.", selected.name.c_str() );
                return false;
            }
        }
        else if( pfnProgress != NULL )
        {
            pfnProgress( 1.0f, "Cached", userData );
        }
        std::string effectiveRoot = ModArchive::FindEffectiveModRoot( cacheDir );
        if( effectiveRoot.empty() || access( effectiveRoot.c_str(), R_OK ) != 0 )
        {
            snprintf( m_lastError, sizeof(m_lastError), "Extracted files for '%s' are missing or unreadable.", selected.name.c_str() );
            return false;
        }
        strncpy( outDir, effectiveRoot.c_str(), outSize - 1 );
        outDir[ outSize - 1 ] = '\0';
        return true;
    }
    if( access( selected.fullPath.c_str(), R_OK ) != 0 )
    {
        snprintf( m_lastError, sizeof(m_lastError), "Mod folder '%s' cannot be read.", selected.name.c_str() );
        return false;
    }
    strncpy( outDir, selected.fullPath.c_str(), outSize - 1 );
    outDir[ outSize - 1 ] = '\0';
    return true;
}

bool ModManager::SetActiveMods( const char* modName, const char* modName2,
                                ModProgressCallback pfnProgress, void* userData )
{
    m_lastError[ 0 ] = '\0';
    if( !m_scanned ) ScanAvailableMods();

    int idx[2];
    idx[0] = FindModIndex( modName );
    idx[1] = FindModIndex( modName2 );
    if( idx[0] < 0 || idx[1] < 0 )
    {
        const char* missing = ( idx[0] < 0 ) ? modName : modName2;
        snprintf( m_lastError, sizeof(m_lastError), "Mod '%s' not found in available mods list.", missing ? missing : "" );
        NotifyLog( "Mods", "ERROR: %s", m_lastError );
        return false;
    }
    // Normalize: overlay alone becomes base; same mod twice keeps one.
    if( idx[0] == 0 && idx[1] > 0 ) { idx[0] = idx[1]; idx[1] = 0; }
    if( idx[1] == idx[0] ) idx[1] = 0;

    char dirs[2][1024];
    dirs[0][0] = dirs[1][0] = '\0';
    for( int slot = 0; slot < 2; ++slot )
    {
        if( idx[slot] > 0 && !ResolveModDir( idx[slot], dirs[slot], sizeof(dirs[slot]), pfnProgress, userData ) )
        {
            // Keep the previous pair untouched on failure.
            NotifyLog( "Mods", "ERROR: %s", m_lastError );
            return false;
        }
    }

    for( size_t i = 0; i < m_mods.size(); ++i )
    {
        m_mods[i].isActive = ( (int)i == idx[0] || (int)i == idx[1] ) && i > 0;
    }
    m_mods[0].isActive = ( idx[0] == 0 && idx[1] == 0 );
    for( int slot = 0; slot < 2; ++slot )
    {
        m_activeModIndex[slot] = idx[slot];
        if( idx[slot] > 0 )
        {
            strncpy( m_activeModName[slot], m_mods[idx[slot]].name.c_str(), sizeof(m_activeModName[slot]) - 1 );
            m_activeModName[slot][ sizeof(m_activeModName[slot]) - 1 ] = '\0';
            strncpy( m_effectiveModDir[slot], dirs[slot], sizeof(m_effectiveModDir[slot]) - 1 );
            m_effectiveModDir[slot][ sizeof(m_effectiveModDir[slot]) - 1 ] = '\0';
        }
        else
        {
            m_activeModName[slot][0] = '\0';
            m_effectiveModDir[slot][0] = '\0';
        }
    }

    if( m_persistenceCallback != NULL )
    {
        // Persist "none", not "": empty used to mean auto-discovery.
        // The config callback pushes the drive config itself (with
        // the configured enable_mods/safe_frontend), and the drive
        // owns Lua initialization; doing either here as well used to
        // reset Lua and then strand the ini PathHandlers when the
        // drive saw an unchanged pair and returned early.
        m_persistenceCallback( idx[0] > 0 ? m_activeModName[0] : "none",
                               idx[1] > 0 ? m_activeModName[1] : "none" );
    }
    else
    {
        radSdlDriveSetActiveMods( m_modsEnabled, m_baseModsDir,
                                  idx[0] > 0 ? m_activeModName[0] : "none",
                                  idx[1] > 0 ? m_activeModName[1] : "none" );
    }
    NotifyLog( "Mods", "Active mods set to: 1='%s' (dir '%s'), 2 overlay='%s' (dir '%s')",
               idx[0] > 0 ? m_activeModName[0] : "None", m_effectiveModDir[0],
               idx[1] > 0 ? m_activeModName[1] : "None", m_effectiveModDir[1] );
    return true;
}

bool ModManager::SetActiveMod( const char* modName, ModProgressCallback pfnProgress, void* userData )
{
    // Legacy single-mod callers change the base and keep the overlay,
    // unless that would duplicate it or clear everything.
    if( IsVanillaName( modName ) )
    {
        return SetActiveMods( "none", "none", pfnProgress, userData );
    }
    const char* overlay = HasActiveMod( 1 ) ? m_activeModName[1] : "none";
    return SetActiveMods( modName, overlay, pfnProgress, userData );
}

bool ModManager::ToggleMod( int index, ModProgressCallback pfnProgress, void* userData )
{
    if( !m_scanned ) ScanAvailableMods();
    if( index < 0 || index >= (int)m_mods.size() ) return false;
    if( index == 0 )
    {
        return SetActiveMods( "none", "none", pfnProgress, userData );
    }
    if( index == m_activeModIndex[0] )
    {
        // Removing the base promotes the overlay.
        return SetActiveMods( HasActiveMod( 1 ) ? m_activeModName[1] : "none", "none",
                              pfnProgress, userData );
    }
    if( index == m_activeModIndex[1] )
    {
        return SetActiveMods( m_activeModName[0], "none", pfnProgress, userData );
    }
    if( !HasActiveMod( 0 ) )
    {
        return SetActiveMods( m_mods[index].name.c_str(), "none", pfnProgress, userData );
    }
    // Fill or replace the overlay slot; base stays.
    return SetActiveMods( m_activeModName[0], m_mods[index].name.c_str(),
                          pfnProgress, userData );
}

void ModManager::CycleMod( int direction )
{
    if( !m_scanned ) ScanAvailableMods();
    if( m_mods.empty() ) return;
    // Options left/right cycles the base mod only, skipping the
    // overlay so the pair never duplicates; None clears both.
    int newIdx = m_activeModIndex[0];
    for( int step = 0; step < (int)m_mods.size(); ++step )
    {
        newIdx += direction;
        if( newIdx < 0 ) newIdx = (int)m_mods.size() - 1;
        if( newIdx >= (int)m_mods.size() ) newIdx = 0;
        if( newIdx == 0 || newIdx != m_activeModIndex[1] ) break;
    }
    if( newIdx == 0 )
    {
        SetActiveMods( "none", "none" );
    }
    else
    {
        SetActiveMods( m_mods[newIdx].name.c_str(),
                       HasActiveMod( 1 ) ? m_activeModName[1] : "none" );
    }
}

void ModManager::InitializeOnBoot( const char* baseModsDir, const char* activeModFromConfig,
                                   const char* activeMod2FromConfig )
{
    if( m_bootInitialized ) return;
    m_bootInitialized = true;
    if( baseModsDir && baseModsDir[0] != '\0' )
    {
        strncpy( m_baseModsDir, baseModsDir, sizeof(m_baseModsDir) - 1 );
        m_baseModsDir[ sizeof(m_baseModsDir) - 1 ] = '\0';
    }
    const char* names[2] = { activeModFromConfig, activeMod2FromConfig };
    for( int slot = 0; slot < 2; ++slot )
    {
        if( !IsVanillaName( names[slot] ) )
        {
            strncpy( m_activeModName[slot], names[slot], sizeof(m_activeModName[slot]) - 1 );
            m_activeModName[slot][ sizeof(m_activeModName[slot]) - 1 ] = '\0';
        }
        else
        {
            m_activeModName[slot][0] = '\0';
        }
    }
    ScanAvailableMods();
    if( m_activeModName[0][0] != '\0' || m_activeModName[1][0] != '\0' )
    {
        // A stale config naming a removed mod must not block boot:
        // drop only the missing slot, keep the other.
        char keep[2][256];
        for( int slot = 0; slot < 2; ++slot )
        {
            bool ok = m_activeModName[slot][0] != '\0' && FindModIndex( m_activeModName[slot] ) > 0;
            strncpy( keep[slot], ok ? m_activeModName[slot] : "none", sizeof(keep[slot]) - 1 );
            keep[slot][ sizeof(keep[slot]) - 1 ] = '\0';
            if( !ok && m_activeModName[slot][0] != '\0' )
            {
                NotifyLog( "Mods", "Configured mod %d '%s' not found; clearing that slot", slot + 1, m_activeModName[slot] );
            }
        }
        if( !SetActiveMods( keep[0], keep[1] ) )
        {
            // Boot must not keep a broken pair marked active (empty
            // effective dirs, Lua pointing at a bare name, retrying
            // every boot). Fall back to whichever single mod loads,
            // else Vanilla, and persist that.
            NotifyLog( "Mods", "ERROR: configured pair failed to load (%s); trying single mods", m_lastError );
            bool recovered = false;
            if( strcmp( keep[0], "none" ) != 0 )
                recovered = SetActiveMods( keep[0], "none" );
            if( !recovered && strcmp( keep[1], "none" ) != 0 )
                recovered = SetActiveMods( keep[1], "none" );
            if( !recovered )
                SetActiveMods( "none", "none" );
        }
    }
}

void ModManager::GetOptionsDisplayString( char* outBuf, size_t outSize ) const
{
    if( outBuf == NULL || outSize == 0 ) return;
    if( !HasActiveMod() )
    {
        snprintf( outBuf, outSize, "Mods: [None]" );
        return;
    }
    char combined[128];
    if( HasActiveMod( 0 ) && HasActiveMod( 1 ) )
    {
        snprintf( combined, sizeof(combined), "%s + %s",
                  m_mods[m_activeModIndex[0]].displayName.c_str(),
                  m_mods[m_activeModIndex[1]].displayName.c_str() );
    }
    else
    {
        int slot = HasActiveMod( 0 ) ? 0 : 1;
        snprintf( combined, sizeof(combined), "%s",
                  m_mods[m_activeModIndex[slot]].displayName.c_str() );
    }
    if( strlen( combined ) > 24 )
    {
        combined[21] = '.'; combined[22] = '.'; combined[23] = '.'; combined[24] = '\0';
    }
    snprintf( outBuf, outSize, "Mods: [%s]", combined );
}
