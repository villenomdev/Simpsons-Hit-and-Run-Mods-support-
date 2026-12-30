//=============================================================================
// Copyright (C) 2001 Radical Entertainment Ltd.  All rights reserved.
//
// File:        soundresourcemanager.hpp
//
// Subsystem:   Dark Angel - Sound Resource Management System
//
// Description: Description of the DA sound resource manager
//
// Revisions:
//  + Created October 11, 2001 -- breimer
//
//=============================================================================

#ifndef _SOUNDRESOURCEMANAGER_HPP
#define _SOUNDRESOURCEMANAGER_HPP

//=============================================================================
// Included Files
//=============================================================================

#include <map>

#include <sound/soundrenderer/idasoundresource.h>
#include <sound/soundrenderer/soundresource.h>

//=============================================================================
// Global namespace forward declarations
//=============================================================================

//=============================================================================
// Namespace
//=============================================================================

namespace Sound {

// Vanilla creates roughly 4,300 of these (3,885 English dialog
// resources alone), so 5,000 left almost no room for a main mod:
// its dialog.spt only allocates for names vanilla does not already
// have, and a large mod adds well over 700 new ones. Build 148
// crashed exactly there (see CreateResourceData). 32,766 matches
// the sound namespace BTree pool raised in round 50 -- every
// resource data also needs one BTree node, and node indices are
// short, so a larger array could never be registered by name.
// At ~32 bytes per daSoundResourceData this costs about 1 MB.
const unsigned int MAX_SOUND_DATA_RESOURCES = 32766;

//=============================================================================
// Prototypes
//=============================================================================

class daSoundResourceManager;

//=============================================================================
// Forward declarations
//=============================================================================

class daSoundAllocatedResource;

//=============================================================================
// Class Declarations
//=============================================================================

//
// The sound player manager passes information into the various sound
// players.  It also keeps track of these players, gives them to people
// who ask for them, and makes sure they do not cause to much trouble :)
//
class daSoundResourceManager : public IRefCount,
                               public radRefCount
{
public:
    IMPLEMENT_REFCOUNTED( "daSoundResourceManager" );

    //
    // Constructor and destructor
    //
    daSoundResourceManager( void );
    
    virtual ~daSoundResourceManager( );

    inline static daSoundResourceManager* GetInstance( void );

    // Controlled by the resource data
    void AllocateResource( IDaSoundResource* pResource );
    void DeallocateResource( IDaSoundResource* pResource );

    // Resource lockdown
    void SetResourceLockdown( bool lockdown );

    // Allocated resources
    daSoundAllocatedResource* FindAllocatedResource
    (
        IDaSoundResource* pResource
    );

    // Get a sound file's size
    unsigned int GetSoundFileSize
    (
        const char* filename
    );

    //
    // IDaSoundResourceManager
    //
    IDaSoundResource* FindResource(
        daResourceName resourceName );
        
    IDaSoundResource* FindResource(
        daResourceKey resourceKey );

    unsigned int GetLargestFileSize( IDaSoundResource* pResource );
    unsigned int GetTotalSize( IDaSoundResource* pResource );


    bool GetResourceLockdown( void );

    void SetActiveResource( IRadNameSpace* activeNamespace );
    void ReleaseActiveResource( IRadNameSpace* inactiveNamespace );
    
    unsigned int GetNumResourceDatas( void );
    daSoundResourceData* GetResourceDataAt( unsigned int );
    daSoundResourceData* CreateResourceData( void );
    
protected:
    //
    // Calculate some debug info
    //

    unsigned int GetNumAllocatedResources( );

private:
    // This is a singleton
    static daSoundResourceManager*          s_pSingleton;

    //
    // Store the sound namespace
    //
    IRadNameSpace*                          m_pSoundNamespace;

    //
    // Store all allocated resources (referenced by the resource's
    // address)
    //
    std::map< IDaSoundResource*, ref< daSoundAllocatedResource > > m_AllocatedResources;

    //
    // Are the resources locked down?
    //
    bool                                    m_ResourceLockdown;

    //
    // Store active secondary namespace
    //
    IRadNameSpace* m_secondaryNamespace;
    
    daSoundResourceData m_ResourceData[ MAX_SOUND_DATA_RESOURCES ];
    unsigned int m_NumResourceDatas;
    
    daSoundResourceData::FileId* m_pFileIdMemory;
};

inline daSoundResourceManager* daSoundResourceManager::GetInstance( void )
{
    return s_pSingleton;
}

} // Sound Namespace
#endif //_SOUNDRESOURCEMANAGER_HPP


