#include "fileManagerDefs.h"
#include "patternImages.h"
#include "mtStructs.h"

#include "mtSequencer.h"

#include "fileManager.h"
#include "InsertsFile.h"
#include "PunchFile.h"
#include "SubPatternsFile.h"
#include "subPatterns.h"
#include "mtAudioEngine.h"

#include <cstring>

bool cFileManager::createNewProjectInWorkspace()
{
    addCurrentProjectToRecentList();

    clearWorkspace();
    createWorkspaceDirs();

    report(" crating new project ");

    strcpy(currentProjectName, cNewProjectName);
    currentProjectPatch[0] = 0;

    getDefaultProject(&mtProject);
    insertsFile::clear(); // clearWorkspace() above removed the inserts file
    punchFile::loadDefault(fileSystem); // and the punch file: a new project starts from the template
    subPatterns::clearAll(); // and the sub-patterns file
    patternImages::clearAll(); // CE-CC: the song grid's images, read again
    engine.refreshInserts();
    mtProject.values.projectNotSavedFlag = 2; // nie zapiany do folderu Projects
    mtProject.values.actualPattern = 1;

    // saveActualPattern(cWorkspacePatternsPath, mtProject.values.actualPattern);
    sequencer.clearAllPatternSlots(); // czyszczenie sekwencji przed pierwszym zapisem
    changesFlags.pattern[mtProject.values.actualPattern] = 1;
    savePatternToWorkspace();
    sequencer.saveToFileDone(); // xxx ?

    changesFlags.project = 1;
    saveProjectFileToWorkspace();
    currentOperationStep = 0;

    return true;
}

bool cFileManager::createWorkspaceDirs()
{
    if (!fileSystem->exists(cWorkspacePath))
    {
        fileSystem->mkdir(1, cWorkspacePath);
    }

    if (!fileSystem->exists(cWorkspaceInstrumentsPath))
    {
        fileSystem->mkdir(1, cWorkspaceInstrumentsPath);
    }

    if (!fileSystem->exists(cWorkspacePatternsPath))
    {
        fileSystem->mkdir(1, cWorkspacePatternsPath);
    }

    if (!fileSystem->exists(cWorkspaceSamplesPath))
    {
        fileSystem->mkdir(1, cWorkspaceSamplesPath);
    }

    return true;
}

void cFileManager::clearWorkspace()
{
    fileSystem->removeDirWithFiles(cWorkspacePath);
}
