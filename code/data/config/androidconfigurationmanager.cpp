#include <data/config/androidconfigurationmanager.h>
#include <input/touch/touchcameracontroller.h>
#include <debug/gamelog.h>
#include <mod_manager.hpp>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(RAD_ANDROID)
    #include <SDL.h>
    #include <sys/stat.h>
    #include <errno.h>
    #include <unistd.h>

extern void radSdlDriveSetModsConfig( bool enabled, const char* modsDir, const char* activeMod, bool safeFrontend = false, const char* activeMod2 = NULL );

static void OnModPersistence( const char* modName, const char* modName2 )
{
    GetAndroidConfigurationManager()->SetActiveMods( modName, modName2 );
    GetAndroidConfigurationManager()->Save();
}

static void OnModLog( const char* category, const char* message )
{
    GameLog_Recordf( category, "%s", message );
}
#else
void radSdlDriveSetModsConfig( bool, const char*, const char*, bool = false, const char* = NULL ) {}
#endif

namespace
{
    const int CURRENT_CONFIGURATION_VERSION = 1;

#if defined(RAD_ANDROID)
    const char* CONFIGURATION_FOLDER_NAME = "Simpsons_configuration";
    const char* CONFIGURATION_FILE_NAME   = "Simpsons_configuration.txt";
    const char* VERSION_FILE_NAME         = ".versionSimpsons_configuration";
#endif
}



AndroidConfigurationManager& AndroidConfigurationManager::GetInstance()
{
    static AndroidConfigurationManager sInstance;
    return sInstance;
}

AndroidConfigurationManager* GetAndroidConfigurationManager()
{
    return &AndroidConfigurationManager::GetInstance();
}

AndroidConfigurationManager::AndroidConfigurationManager()
:
    m_initialized( false ),
    m_invertCamera( true ),
    m_gamepadVibration( true ),
    m_phoneVibration( false ),
    m_enableMods( true ),
    m_safeFrontend( false ),
    m_dirty( false )
{
    strncpy( m_modsPath, "/storage/emulated/0/Simpsons Hit and Run/mods", sizeof( m_modsPath ) );
    m_modsPath[ sizeof( m_modsPath ) - 1 ] = '\0';
    m_activeMod[ 0 ] = '\0';
    m_activeMod2[ 0 ] = '\0';

#if defined(RAD_ANDROID)
    m_directoryPath[ 0 ] = '\0';
    m_configurationFilePath[ 0 ] = '\0';
    m_versionFilePath[ 0 ] = '\0';
#endif
}

void AndroidConfigurationManager::SetDefaults()
{
    m_invertCamera = true;
    m_gamepadVibration = true;
    m_phoneVibration = false;
    m_enableMods = true;
    m_safeFrontend = false;
    m_enableGamelog = true;
    m_firstPersonCamera = false;
    m_firstPersonSensitivity = 5;
    m_fpViewOffsets.clear();
    strncpy( m_modsPath, "/storage/emulated/0/Simpsons Hit and Run/mods", sizeof( m_modsPath ) );
    m_modsPath[ sizeof( m_modsPath ) - 1 ] = '\0';
    m_activeMod[ 0 ] = '\0';
    m_activeMod2[ 0 ] = '\0';
    m_dirty = false;
}

void AndroidConfigurationManager::Initialize()
{
    if( m_initialized )
    {
        return;
    }

    this->SetDefaults();

#if defined(RAD_ANDROID)
    // Ensure all base directories exist
    mkdir( "/storage/emulated/0/Simpsons Hit and Run", 0777 );
    mkdir( "/storage/emulated/0/Simpsons Hit and Run/files", 0777 );
    mkdir( "/storage/emulated/0/Simpsons Hit and Run/mods", 0777 );

    if( !this->BuildPaths() )
    {
        m_initialized = true;
        return;
    }

    this->EnsureDirectory();

    const bool loadedConfiguration = this->LoadConfigurationFile();
    const int loadedVersion = this->LoadVersionFile();

    // Ensure external mods folder exists
    mkdir( m_modsPath, 0777 );

    // Register ModManager callbacks for persistence and logging
    ModManager::GetInstance().SetModsEnabled( m_enableMods );
    ModManager::GetInstance().SetPersistenceCallback( OnModPersistence );
    ModManager::GetInstance().SetLogCallback( OnModLog );

    // Initialize ModManager on boot with discovered mods and saved active mod
    ModManager::GetInstance().InitializeOnBoot( m_modsPath, m_activeMod, m_activeMod2 );

    // Update radSdlDrive with mods settings
    radSdlDriveSetModsConfig( m_enableMods, m_modsPath, m_activeMod, m_safeFrontend, m_activeMod2 );

    // Sync GameLog enabled state with saved configuration
    GameLog::SetEnabled( m_enableGamelog );

    //
    // If the file does not exist, or the version is old/missing,
    // rewrite the configuration while preserving any values already loaded.
    //
    if( !loadedConfiguration || loadedVersion != CURRENT_CONFIGURATION_VERSION )
    {
        this->WriteConfigurationFile();
        this->WriteVersionFile();
    }
#endif

    m_initialized = true;
}

void AndroidConfigurationManager::Reload()
{
    this->SetDefaults();

#if defined(RAD_ANDROID)
    if( !this->BuildPaths() )
    {
        return;
    }

    this->EnsureDirectory();
    this->LoadConfigurationFile();
#endif
}

void AndroidConfigurationManager::Save()
{
#if defined(RAD_ANDROID)
    if( !this->BuildPaths() )
    {
        return;
    }

    this->EnsureDirectory();
    this->WriteConfigurationFile();
    this->WriteVersionFile();
    m_dirty=false;
#endif
}

void AndroidConfigurationManager::SaveIfDirty()
{
#if defined(RAD_ANDROID)
    if( !m_dirty )
    {
        return;
    }

    this->Save();
#endif
}

bool AndroidConfigurationManager::IsInvertCameraEnabled() const
{
    return m_invertCamera;
}

bool AndroidConfigurationManager::IsGamepadVibrationEnabled() const
{
    return m_gamepadVibration;
}

bool AndroidConfigurationManager::IsPhoneVibrationEnabled() const
{
    return m_phoneVibration;
}

void AndroidConfigurationManager::SetInvertCameraEnabled( bool enabled )
{
    if( m_invertCamera == enabled )
    {
        return;
    }

    m_invertCamera = enabled;
    m_dirty = true;
}

void AndroidConfigurationManager::SetGamepadVibrationEnabled( bool enabled )
{
    if( m_gamepadVibration == enabled )
    {
        return;
    }

    m_gamepadVibration = enabled;
    m_dirty = true;
}

void AndroidConfigurationManager::SetPhoneVibrationEnabled( bool enabled )
{
    m_phoneVibration = enabled;
}

bool AndroidConfigurationManager::IsModsEnabled() const
{
    return m_enableMods;
}

bool AndroidConfigurationManager::IsSafeFrontendEnabled() const
{
    return m_safeFrontend;
}

bool AndroidConfigurationManager::IsGamelogEnabled() const
{
    return m_enableGamelog;
}

bool AndroidConfigurationManager::IsFirstPersonCameraEnabled() const
{
    return m_firstPersonCamera;
}

int AndroidConfigurationManager::GetFirstPersonSensitivity() const
{
    return m_firstPersonSensitivity;
}

const char* AndroidConfigurationManager::GetModsPath() const
{
    return m_modsPath;
}

const char* AndroidConfigurationManager::GetActiveMod() const
{
    return m_activeMod;
}

const char* AndroidConfigurationManager::GetActiveMod2() const
{
    return m_activeMod2;
}

void AndroidConfigurationManager::SetModsEnabled( bool enabled )
{
    if( m_enableMods == enabled )
    {
        return;
    }
    m_enableMods = enabled;
    m_dirty = true;
    ModManager::GetInstance().SetModsEnabled( m_enableMods );
    radSdlDriveSetModsConfig( m_enableMods, m_modsPath, m_activeMod, m_safeFrontend, m_activeMod2 );
}

void AndroidConfigurationManager::SetSafeFrontendEnabled( bool enabled )
{
    if( m_safeFrontend == enabled )
    {
        return;
    }
    m_safeFrontend = enabled;
    m_dirty = true;
    radSdlDriveSetModsConfig( m_enableMods, m_modsPath, m_activeMod, m_safeFrontend, m_activeMod2 );
}

void AndroidConfigurationManager::SetGamelogEnabled( bool enabled )
{
    if( m_enableGamelog == enabled )
    {
        return;
    }
    m_enableGamelog = enabled;
    m_dirty = true;
    GameLog::SetEnabled( enabled );
}

void AndroidConfigurationManager::SetFirstPersonCameraEnabled( bool enabled )
{
    if( m_firstPersonCamera == enabled ) return;
    m_firstPersonCamera = enabled;
    m_dirty = true;
}

void AndroidConfigurationManager::SetFirstPersonSensitivity( int sensitivity )
{
    if( sensitivity < 1 ) sensitivity = 1;
    if( sensitivity > 13 ) sensitivity = 13;
    if( m_firstPersonSensitivity == sensitivity ) return;
    m_firstPersonSensitivity = sensitivity;
    m_dirty = true;
}

static void SanitizeFpViewKey( const char* key, char* out, int outSize )
{
    int j = 0;
    if( key != NULL )
    {
        for( int i = 0; key[ i ] != '\0' && j < outSize - 1; ++i )
        {
            char c = key[ i ];
            bool ok = ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) ||
                      ( c >= '0' && c <= '9' ) || c == '_' || c == '-';
            out[ j++ ] = ok ? c : '_';
        }
    }
    if( j == 0 ) { strncpy( out, "onfoot", outSize ); j = 6; }
    out[ j < outSize ? j : outSize - 1 ] = '\0';
}

static float ClampFpView( float v, float lo, float hi )
{
    if( v < lo ) return lo;
    if( v > hi ) return hi;
    return v;
}

bool AndroidConfigurationManager::GetFirstPersonViewOffset
( const char* key, float& x, float& y, float& z ) const
{
    char clean[ 64 ];
    SanitizeFpViewKey( key, clean, sizeof( clean ) );
    if( strcmp( clean, "onfoot" ) == 0 )
    {
        // Vehicle interior only: an old on-foot offset never applies.
        x = y = z = 0.0f;
        return false;
    }
    for( size_t i = 0; i < m_fpViewOffsets.size(); ++i )
    {
        if( strcmp( m_fpViewOffsets[ i ].key, clean ) == 0 )
        {
            x = m_fpViewOffsets[ i ].x;
            y = m_fpViewOffsets[ i ].y;
            z = m_fpViewOffsets[ i ].z;
            return true;
        }
    }
    x = y = z = 0.0f;
    return false;
}

void AndroidConfigurationManager::SetFirstPersonViewOffset
( const char* key, float x, float y, float z )
{
    char clean[ 64 ];
    SanitizeFpViewKey( key, clean, sizeof( clean ) );
    if( strcmp( clean, "onfoot" ) == 0 )
    {
        // Vehicle interior only: drop any old on-foot entry instead
        // of saving it again.
        return;
    }
    x = ClampFpView( x, -0.60f, 0.60f );
    y = ClampFpView( y, -0.50f, 0.60f );
    z = ClampFpView( z, -0.60f, 0.80f );
    for( size_t i = 0; i < m_fpViewOffsets.size(); ++i )
    {
        if( strcmp( m_fpViewOffsets[ i ].key, clean ) == 0 )
        {
            m_fpViewOffsets[ i ].x = x;
            m_fpViewOffsets[ i ].y = y;
            m_fpViewOffsets[ i ].z = z;
            m_dirty = true;
            return;
        }
    }
    // No limit on how many vehicles are saved: each entry is a
    // name plus three numbers, a few dozen bytes.
    FirstPersonViewOffset e;
    strncpy( e.key, clean, sizeof( e.key ) - 1 );
    e.key[ sizeof( e.key ) - 1 ] = '\0';
    e.x = x; e.y = y; e.z = z;
    m_fpViewOffsets.push_back( e );
    m_dirty = true;
}

void AndroidConfigurationManager::SetModsPath( const char* path )
{
    if( path == NULL )
    {
        return;
    }
    strncpy( m_modsPath, path, sizeof( m_modsPath ) - 1 );
    m_modsPath[ sizeof( m_modsPath ) - 1 ] = '\0';
    m_dirty = true;
    radSdlDriveSetModsConfig( m_enableMods, m_modsPath, m_activeMod, m_safeFrontend, m_activeMod2 );
}

void AndroidConfigurationManager::SetActiveMod( const char* modName )
{
    if( modName == NULL )
    {
        return;
    }
    if( strcmp( m_activeMod, modName ) == 0 )
    {
        return;
    }
    strncpy( m_activeMod, modName, sizeof( m_activeMod ) - 1 );
    m_activeMod[ sizeof( m_activeMod ) - 1 ] = '\0';
    m_dirty = true;
    radSdlDriveSetModsConfig( m_enableMods, m_modsPath, m_activeMod, m_safeFrontend, m_activeMod2 );
}

void AndroidConfigurationManager::SetActiveMods( const char* modName, const char* modName2 )
{
    if( modName == NULL ) modName = "none";
    if( modName2 == NULL ) modName2 = "none";
    if( strcmp( m_activeMod, modName ) == 0 && strcmp( m_activeMod2, modName2 ) == 0 )
    {
        return;
    }
    strncpy( m_activeMod, modName, sizeof( m_activeMod ) - 1 );
    m_activeMod[ sizeof( m_activeMod ) - 1 ] = '\0';
    strncpy( m_activeMod2, modName2, sizeof( m_activeMod2 ) - 1 );
    m_activeMod2[ sizeof( m_activeMod2 ) - 1 ] = '\0';
    m_dirty = true;
    radSdlDriveSetModsConfig( m_enableMods, m_modsPath, m_activeMod, m_safeFrontend, m_activeMod2 );
}

#if defined(RAD_ANDROID)

bool AndroidConfigurationManager::BuildPaths()
{
    const char* publicBase = "/storage/emulated/0/Simpsons Hit and Run";
    const char* extBase = SDL_AndroidGetExternalStoragePath();
    const char* basePath = NULL;

    // Check if configuration already exists in public folder
    char testPublicPath[ 512 ];
    snprintf( testPublicPath, sizeof( testPublicPath ), "%s/%s/%s", publicBase, CONFIGURATION_FOLDER_NAME, CONFIGURATION_FILE_NAME );

    // Check if configuration already exists in legacy folder
    char testLegacyPath[ 512 ];
    if( extBase && extBase[ 0 ] )
    {
        snprintf( testLegacyPath, sizeof( testLegacyPath ), "%s/%s/%s", extBase, CONFIGURATION_FOLDER_NAME, CONFIGURATION_FILE_NAME );
    }
    else
    {
        testLegacyPath[ 0 ] = '\0';
    }

    if( access( testPublicPath, R_OK ) == 0 )
    {
        basePath = publicBase;
    }
    else if( testLegacyPath[ 0 ] != '\0' && access( testLegacyPath, R_OK ) == 0 )
    {
        basePath = extBase;
    }
    else
    {
        // Default to public base directory
        mkdir( publicBase, 0777 );
        struct stat st;
        if( stat( publicBase, &st ) == 0 && S_ISDIR( st.st_mode ) )
        {
            basePath = publicBase;
        }
        else if( extBase && extBase[ 0 ] )
        {
            basePath = extBase;
        }
        else
        {
            basePath = SDL_AndroidGetInternalStoragePath();
        }
    }

    if( basePath == NULL || basePath[ 0 ] == '\0' )
    {
        return false;
    }

    snprintf( m_directoryPath,
              sizeof( m_directoryPath ),
              "%s/%s",
              basePath,
              CONFIGURATION_FOLDER_NAME );

    snprintf( m_configurationFilePath,
              sizeof( m_configurationFilePath ),
              "%s/%s",
              m_directoryPath,
              CONFIGURATION_FILE_NAME );

    snprintf( m_versionFilePath,
              sizeof( m_versionFilePath ),
              "%s/%s",
              m_directoryPath,
              VERSION_FILE_NAME );

    return true;
}

bool AndroidConfigurationManager::EnsureDirectory()
{
    if( m_directoryPath[ 0 ] == '\0' )
    {
        return false;
    }

    const int result = mkdir( m_directoryPath, 0777 );

    if( result == 0 )
    {
        return true;
    }

    return errno == EEXIST;
}

bool AndroidConfigurationManager::LoadConfigurationFile()
{
    FILE* file = fopen( m_configurationFilePath, "r" );

    if( file == NULL )
    {
        return false;
    }

    char line[ 256 ];

    while( fgets( line, sizeof( line ), file ) != NULL )
    {
        this->TrimLine( line );

        if( line[ 0 ] == '\0' || line[ 0 ] == '#' )
        {
            continue;
        }

        this->ParseLine( line );
    }

    fclose( file );

    return true;
}

int AndroidConfigurationManager::LoadVersionFile()
{
    FILE* file = fopen( m_versionFilePath, "r" );

    if( file == NULL )
    {
        return 0;
    }

    int version = 0;
    fscanf( file, "%d", &version );

    fclose( file );

    return version;
}

void AndroidConfigurationManager::WriteConfigurationFile()
{
    FILE* file = fopen( m_configurationFilePath, "w" );

    if( file == NULL )
    {
        return;
    }

    fprintf( file, "# Simpsons Hit & Run Android - Configuration\n" );
    fprintf( file, "# Restart the game after changing this file.\n" );
    fprintf( file, "\n" );

    fprintf( file, "invert_camera=%s\n", m_invertCamera ? "true" : "false" );
    fprintf( file, "gamepad_vibration=%s\n", m_gamepadVibration ? "true" : "false" );
    fprintf( file, "\n" );
    fprintf( file, "# ------------------------------------------------------------\n" );
    fprintf( file, "# Mod Loader Settings\n" );
    fprintf( file, "# ------------------------------------------------------------\n" );
    fprintf( file, "# enable_mods: true/false (load mods and loose files)\n" );
    fprintf( file, "enable_mods=%s\n", m_enableMods ? "true" : "false" );
    fprintf( file, "# safe_frontend: true/false (uses original game main menu, avoids mod frontend crashes)\n" );
    fprintf( file, "safe_frontend=%s\n", m_safeFrontend ? "true" : "false" );
    fprintf( file, "# mods_directory: Folder path on internal storage for mods (default: /storage/emulated/0/Simpsons Hit and Run/mods)\n" );
    fprintf( file, "mods_directory=%s\n", m_modsPath );
    fprintf( file, "# active_mod: Base mod folder (empty or none = vanilla, no mod loaded)\n" );
    fprintf( file, "active_mod=%s\n", m_activeMod );
    fprintf( file, "# active_mod_2: Overlay mod folder, loaded after active_mod and winning conflicts (empty or none = no overlay)\n" );
    fprintf( file, "active_mod_2=%s\n", m_activeMod2 );
    fprintf( file, "\n" );
    fprintf( file, "# ------------------------------------------------------------\n" );
    fprintf( file, "# Diagnostic & Logging Settings\n" );
    fprintf( file, "# ------------------------------------------------------------\n" );
    fprintf( file, "# enable_gamelog: true/false (generate diagnostic gamelog.txt on storage)\n" );
    fprintf( file, "enable_gamelog=%s\n", m_enableGamelog ? "true" : "false" );
    fprintf( file, "# first_person_camera: true/false (built-in first person camera in the camera cycle, no mod needed)\n" );
    fprintf( file, "first_person_camera=%s\n", m_firstPersonCamera ? "true" : "false" );
    fprintf( file, "# first_person_sensitivity: 1-13 (first person look speed, 5 = default)\n" );
    fprintf( file, "first_person_sensitivity=%d\n", m_firstPersonSensitivity );
    fprintf( file, "# fp_view_<vehicle>: Adjust First Person View eye offset (lateral,height,forward) per vehicle\n" );
    for( size_t i = 0; i < m_fpViewOffsets.size(); ++i )
    {
        fprintf( file, "fp_view_%s=%.3f,%.3f,%.3f\n",
                 m_fpViewOffsets[ i ].key,
                 m_fpViewOffsets[ i ].x,
                 m_fpViewOffsets[ i ].y,
                 m_fpViewOffsets[ i ].z );
    }

    fclose( file );
}

void AndroidConfigurationManager::WriteVersionFile()
{
    FILE* file = fopen( m_versionFilePath, "w" );

    if( file == NULL )
    {
        return;
    }

    fprintf( file, "%d\n", CURRENT_CONFIGURATION_VERSION );

    fclose( file );
}

bool AndroidConfigurationManager::ParseBool( const char* value, bool defaultValue ) const
{
    if( value == NULL )
    {
        return defaultValue;
    }

    if( strcmp( value, "true" ) == 0 ||
        strcmp( value, "1" ) == 0 ||
        strcmp( value, "on" ) == 0 ||
        strcmp( value, "yes" ) == 0 )
    {
        return true;
    }

    if( strcmp( value, "false" ) == 0 ||
        strcmp( value, "0" ) == 0 ||
        strcmp( value, "off" ) == 0 ||
        strcmp( value, "no" ) == 0 )
    {
        return false;
    }

    return defaultValue;
}

void AndroidConfigurationManager::TrimLine( char* text ) const
{
    if( text == NULL )
    {
        return;
    }

    int length = static_cast<int>( strlen( text ) );

    while( length > 0 &&
           ( text[ length - 1 ] == '\n' ||
             text[ length - 1 ] == '\r' ||
             text[ length - 1 ] == ' '  ||
             text[ length - 1 ] == '\t' ) )
    {
        text[ length - 1 ] = '\0';
        length--;
    }

    char* start = text;

    while( *start == ' ' || *start == '\t' )
    {
        start++;
    }

    if( start != text )
    {
        memmove( text, start, strlen( start ) + 1 );
    }
}

void AndroidConfigurationManager::ParseLine( const char* line )
{
    char buffer[ 256 ];
    strncpy( buffer, line, sizeof( buffer ) );
    buffer[ sizeof( buffer ) - 1 ] = '\0';

    char* separator = strchr( buffer, '=' );

    if( separator == NULL )
    {
        return;
    }

    *separator = '\0';

    char* key = buffer;
    char* value = separator + 1;

    this->TrimLine( key );
    this->TrimLine( value );

    if( strcmp( key, "invert_camera" ) == 0 )
    {
        m_invertCamera = this->ParseBool( value, m_invertCamera );
    }
    else if( strcmp( key, "gamepad_vibration" ) == 0 )
    {
        m_gamepadVibration = this->ParseBool( value, m_gamepadVibration );
    }
    else if( strcmp( key, "phone_vibration" ) == 0 )
    {
        m_phoneVibration = this->ParseBool( value, m_phoneVibration );
    }
    else if( strcmp( key, "enable_mods" ) == 0 )
    {
        m_enableMods = this->ParseBool( value, m_enableMods );
    }
    else if( strcmp( key, "safe_frontend" ) == 0 )
    {
        m_safeFrontend = this->ParseBool( value, m_safeFrontend );
    }
    else if( strcmp( key, "mods_directory" ) == 0 || strcmp( key, "mods_path" ) == 0 )
    {
        strncpy( m_modsPath, value, sizeof( m_modsPath ) - 1 );
        m_modsPath[ sizeof( m_modsPath ) - 1 ] = '\0';
    }
    else if( strcmp( key, "active_mod" ) == 0 || strcmp( key, "activate_mods" ) == 0 || strcmp( key, "active_mods" ) == 0 )
    {
        // Backward compatible: old configs have only active_mod.
        strncpy( m_activeMod, value, sizeof( m_activeMod ) - 1 );
        m_activeMod[ sizeof( m_activeMod ) - 1 ] = '\0';
    }
    else if( strcmp( key, "active_mod_2" ) == 0 || strcmp( key, "active_overlay_mod" ) == 0 )
    {
        strncpy( m_activeMod2, value, sizeof( m_activeMod2 ) - 1 );
        m_activeMod2[ sizeof( m_activeMod2 ) - 1 ] = '\0';
    }
    else if( strcmp( key, "enable_gamelog" ) == 0 || strcmp( key, "gamelog" ) == 0 )
    {
        m_enableGamelog = this->ParseBool( value, m_enableGamelog );
    }
    else if( strcmp( key, "first_person_camera" ) == 0 )
    {
        m_firstPersonCamera = this->ParseBool( value, m_firstPersonCamera );
    }
    else if( strcmp( key, "first_person_sensitivity" ) == 0 )
    {
        int sensitivity = atoi( value );
        if( sensitivity < 1 ) sensitivity = 1;
        if( sensitivity > 13 ) sensitivity = 13;
        m_firstPersonSensitivity = sensitivity;
    }
    else if( strncmp( key, "fp_view_", 8 ) == 0 && key[ 8 ] != '\0' )
    {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        if( sscanf( value, "%f,%f,%f", &x, &y, &z ) == 3 )
        {
            this->SetFirstPersonViewOffset( key + 8, x, y, z );
            m_dirty = false;
        }
    }
}

#endif // RAD_ANDROID