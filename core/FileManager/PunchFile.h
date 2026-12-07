#ifndef FILEMANAGER_PUNCHFILE_H_
#define FILEMANAGER_PUNCHFILE_H_

// CE-CC: the punch-in effects (mtPunch) are kept in their own file, "punch", beside the project file
// in the workspace and in each project folder, like the inserts file. It also holds the perform
// screen's armed tracks. A project without one gets the default template.
//
// On the card, "Punch FX" holds the default template for new projects ("Default") and exported
// setups ("Setup 01" to "Setup 99"). Setups and the template carry only the slots, not the armed
// tracks.

#include <cstdint>

class FileSystem;

namespace punchFile
{
constexpr int kMaxSetup = 99;

// The built-in setup (in memory only): PFX1 Asplode, Tape stop, empty; PFX2 Fade to Grey, empty,
// empty; nothing armed.
void setBuiltIn();

// The default template ("Punch FX/Default", or the built-in setup without one), nothing armed.
void loadDefault(FileSystem* fileSystem);

// Reads the workspace file into mtPunch (the default template if it is missing or invalid).
void loadFromWorkspace(FileSystem* fileSystem);

// Writes mtPunch to the workspace file.
void saveToWorkspace(FileSystem* fileSystem);

// Copies the file from src to dest; when src does not exist, dest is removed (the project then
// gets the default template when it loads).
void copy(FileSystem* fileSystem, const char* src, const char* dest);

// mtPunch's slots as the default template. False if it could not be written.
bool saveAsDefault(FileSystem* fileSystem);

// mtPunch's slots as the next free "Setup NN". Returns its number, 0 if none is free or the write
// failed.
int exportSetup(FileSystem* fileSystem);

// "Setup NN" into mtPunch's slots (the armed tracks stay). False if it is missing or invalid.
bool importSetup(FileSystem* fileSystem, int number);
} // namespace punchFile

#endif /* FILEMANAGER_PUNCHFILE_H_ */
