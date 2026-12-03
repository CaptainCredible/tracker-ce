#ifndef FILEMANAGER_SUBPATTERNSFILE_H_
#define FILEMANAGER_SUBPATTERNSFILE_H_

// Sub-patterns (subPatterns::data, see subPatterns.h) are kept in their own file, "subpatterns",
// beside the project file in the workspace and in each project folder, the way the inserts file
// is. The project and pattern files are unchanged, so projects still open on stock CE (which
// ignores this file and the Sub-pattern fx). A missing or unreadable file means empty sub-patterns.

class FileSystem;

namespace subPatternsFile
{
// Reads the workspace file into subPatterns::data (empty sub-patterns if it is missing or invalid).
void loadFromWorkspace(FileSystem* fileSystem);

// Writes subPatterns::data to the workspace file, or removes the file when they are all empty.
void saveToWorkspace(FileSystem* fileSystem);

// Copies the file from src to dest; when src does not exist, dest is removed, so a project
// without sub-patterns does not pick up stale ones.
void copy(FileSystem* fileSystem, const char* src, const char* dest);
} // namespace subPatternsFile

#endif /* FILEMANAGER_SUBPATTERNSFILE_H_ */
