#ifndef MODLOADER_LUA_HPP
#define MODLOADER_LUA_HPP

#include <string>
#include <vector>
#include <map>

struct ModPathHandlerRule
{
    std::string pattern;
    std::string scriptPath;
    int ownerSlot; // 0 base, 1 overlay
};

// General first-person camera support declared by a mod in Meta.ini:
// RequiredHack=FirstPersonCameraSupport and/or a [FirstPersonCamera]
// section. Any mod may declare it; the engine never checks mod names.
struct FirstPersonCameraConfig
{
    bool enabled;
    bool startInFirstPerson;
    float fovDegrees;      // vertical, 0 = engine default
    float carFovDegrees;   // vertical, 0 = fovDegrees
    float eyeOffset;       // metres above the head joint
    float eyeAhead;        // metres ahead of the eyes
    bool hideCharacter;    // on foot only
    float carLookReturn;   // seconds, 0 = never
    FirstPersonCameraConfig()
        : enabled( false ), startInFirstPerson( false ),
          fovDegrees( 0.0f ), carFovDegrees( 0.0f ),
          eyeOffset( 0.05f ), eyeAhead( 0.15f ),
          hideCharacter( true ), carLookReturn( 2.5f ) {}
};

struct ModSetting
{
    std::string name;
    std::string type;
    std::string defaultValue;
    std::string currentValue;
};

// One context per active mod. Both share a single lua_State (handler
// globals must survive across mods), but identity, settings, hacks,
// title/version and PathHandler rules are per owner.
struct ModLuaContext
{
    std::string name;
    std::string path;
    std::string title;
    std::string version;
    std::string internalName;
    bool isMain;
    FirstPersonCameraConfig firstPersonCamera;
    std::map<std::string, ModSetting> settings;
    std::vector<std::string> requiredHacks;
    ModLuaContext() : isMain( false ) {}
};

class ModLoaderLua
{
public:
    static ModLoaderLua& GetInstance();

    void Initialize( const char* modsDir, const char* activeMod, const char* gameDir );
    void InitializeMods( const char* dir1, const char* name1,
                         const char* dir2, const char* name2,
                         const char* gameDir );
    void Reset();

    void AddPathHandler( const std::string& pattern, const std::string& scriptPath );
    void AddPathHandlerForSlot( int slot, const std::string& pattern, const std::string& scriptPath );
    void ClearPathHandlers();

    bool HandleFileRequest( const char* cleanFileName, std::string& outResolvedPath );
    bool HandleFileRequestForSlot( int slot, const char* cleanFileName, std::string& outResolvedPath );

    std::string ResolveGameDataPath( const std::string& path );

    // Identity answers for the mod whose script is currently running,
    // falling back to the main/base mod outside script execution.
    const std::string& GetActiveModPath() const;
    const std::string& GetGameDirPath() const { return m_gameDirPath; }
    const std::string& GetActiveModName() const;
    const std::string& GetModTitle() const;
    const std::string& GetModVersion() const;
    const std::string& GetMainModName() const;
    bool IsModEnabled( const char* name ) const;
    int GetEnabledModCount() const;
    const std::string& GetEnabledModName( int index ) const;

    bool GetSetting( const std::string& name, ModSetting& outSetting ) const;
    bool IsHackRequired( const std::string& name ) const;
    // Overlay slot wins when it declares the camera, else base slot.
    bool GetFirstPersonCameraConfig( FirstPersonCameraConfig& out ) const;
    bool EnsureDirectoryExists( const std::string& path );

private:
    ModLoaderLua();
    ~ModLoaderLua();

    bool InitLuaState();
    void CloseLuaState();
    bool MatchPattern( const char* pattern, const char* path );
    void ParseMetaIni( int slot, const std::string& metaPath );
    void SetupContext( int slot, const char* dir, const char* name );
    const ModLuaContext* CurrentContext() const;
    const ModLuaContext* MainContext() const;

    void* m_pLuaState;
    bool m_initialized;
    std::string m_gameDirPath;
    std::string m_cacheDir;
    ModLuaContext m_contexts[2];
    int m_currentSlot; // -1 outside script execution
    std::vector<ModPathHandlerRule> m_rules;
};

#endif // MODLOADER_LUA_HPP
