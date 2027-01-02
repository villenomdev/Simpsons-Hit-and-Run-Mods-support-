#ifndef ANDROID_CONFIGURATION_MANAGER_H
#define ANDROID_CONFIGURATION_MANAGER_H

#include <vector>

class AndroidConfigurationManager
{
public:
    static AndroidConfigurationManager& GetInstance();

    void Initialize();
    void Reload();
    void Save();
    void SaveIfDirty();

    bool IsInvertCameraEnabled() const;
    bool IsGamepadVibrationEnabled() const;
    bool IsPhoneVibrationEnabled() const;
    bool IsModsEnabled() const;
    bool IsSafeFrontendEnabled() const;
    bool IsGamelogEnabled() const;
    bool IsFirstPersonCameraEnabled() const;
    int GetFirstPersonSensitivity() const;
    // Adjust First Person View: saved eye offset per vehicle
    // (key = vehicle name, mods included; vehicle interior only,
    // no limit on how many vehicles are saved).
    bool GetFirstPersonViewOffset( const char* key, float& x, float& y, float& z ) const;
    void SetFirstPersonViewOffset( const char* key, float x, float y, float z );
    const char* GetModsPath() const;
    const char* GetActiveMod() const;
    const char* GetActiveMod2() const;

    void SetInvertCameraEnabled( bool enabled );
    void SetGamepadVibrationEnabled( bool enabled );
    void SetPhoneVibrationEnabled( bool enabled );
    void SetModsEnabled( bool enabled );
    void SetSafeFrontendEnabled( bool enabled );
    void SetGamelogEnabled( bool enabled );
    void SetFirstPersonCameraEnabled( bool enabled );
    void SetFirstPersonSensitivity( int sensitivity );
    void SetModsPath( const char* path );
    void SetActiveMod( const char* modName );
    void SetActiveMods( const char* modName, const char* modName2 );

private:
    AndroidConfigurationManager();

    void SetDefaults();

#if defined(RAD_ANDROID)
    bool BuildPaths();
    bool EnsureDirectory();
    bool LoadConfigurationFile();
    int  LoadVersionFile();
    void WriteConfigurationFile();
    void WriteVersionFile();
    

    bool ParseBool( const char* value, bool defaultValue ) const;
    void TrimLine( char* text ) const;
    void ParseLine( const char* line );
#endif

private:
    bool m_initialized;

    bool m_invertCamera;
    bool m_gamepadVibration;
    bool m_phoneVibration;
    bool m_enableMods;
    bool m_safeFrontend;
    bool m_enableGamelog;
    bool m_firstPersonCamera;
    int m_firstPersonSensitivity;
    struct FirstPersonViewOffset
    {
        char key[ 64 ];
        float x, y, z;
    };
    std::vector< FirstPersonViewOffset > m_fpViewOffsets;
    bool m_dirty;

    char m_modsPath[ 512 ];
    char m_activeMod[ 256 ];
    char m_activeMod2[ 256 ];
    

#if defined(RAD_ANDROID)
    char m_directoryPath[ 512 ];
    char m_configurationFilePath[ 512 ];
    char m_versionFilePath[ 512 ];
#endif
};

AndroidConfigurationManager* GetAndroidConfigurationManager();

#endif // ANDROID_CONFIGURATION_MANAGER_H