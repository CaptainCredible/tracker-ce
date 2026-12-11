#ifndef FILEMANAGER_INSERTSFILE_H_
#define FILEMANAGER_INSERTSFILE_H_

// Insert effect settings (mtInsertSlots) are kept in their own file, "inserts", beside the project
// file in the workspace and in each project folder, the way patterns metadata is. The project file
// itself is unchanged, so projects still open on stock CE (which ignores the extra file and plays
// them without inserts). A missing or unreadable file means every slot is empty.

class FileSystem;

namespace insertsFile
{
// Every slot empty (in memory only).
void clear();

// CE-CC 1.1.59: goes up with every clear and load, so the Inserts page knows a project changed.
uint32_t generation();

// Reads the workspace file into mtInsertSlots (empty slots if it is missing or invalid).
void loadFromWorkspace(FileSystem* fileSystem);

// Writes mtInsertSlots to the workspace file.
void saveToWorkspace(FileSystem* fileSystem);

// Until 1.1.7 Cassette was a global master effect set in Config. If it is still switched on there,
// it becomes a Cassette insert in the first free master slot of the loaded project, with the same
// settings, and the old setting is switched off (so this happens once). True if a slot was filled.
bool adoptLegacyMasterCassette();

// Copies the file from src to dest; when src does not exist, dest is removed, so a project
// without inserts does not pick up stale ones.
void copy(FileSystem* fileSystem, const char* src, const char* dest);
} // namespace insertsFile

#endif /* FILEMANAGER_INSERTSFILE_H_ */
