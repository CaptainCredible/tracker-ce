#include "SubPatternsFile.h"

#include "Platform.h"
#include "fileManager.h"
#include "fileManagerDefs.h"
#include "subPatterns.h"

#include <cr_section_macros.h>
#include <string.h>

namespace subPatternsFile
{
namespace
{
struct SubPatternsFileData
{
    struct Header
    {
        char id[4]; // "SUBP"
        uint16_t version;
        uint8_t count, reserved;
        uint16_t steps, reserved2;
    } header;
    subPatterns::strSubPattern sp[subPatterns::kCount];
};

constexpr uint16_t kVersion = 1;

__NOINIT(EXTERNAL_RAM) SubPatternsFileData fileData;

bool read(FileSystem* fileSystem, const char* path)
{
    if (!fileSystem->exists(path))
    {
        return false;
    }

    auto [isOpen, file] = fileSystem->openFile(path, FileSystem::FileOpenMode::kRead);
    if (!isOpen)
    {
        return false;
    }
    const size_t size = fileSystem->getFileSize(file);
    int32_t bytesRead = 0;
    if (size == sizeof(fileData))
    {
        bytesRead = fileSystem->readFile(&fileData, sizeof(fileData), file);
    }
    fileSystem->closeFile(file);

    return bytesRead == static_cast<int32_t>(sizeof(fileData)) &&
           strncmp(fileData.header.id, "SUBP", 4) == 0 && fileData.header.version == kVersion &&
           fileData.header.count == subPatterns::kCount && fileData.header.steps == subPatterns::kSteps;
}

void write(FileSystem* fileSystem, const char* path)
{
    memcpy(fileData.header.id, "SUBP", 4);
    fileData.header.version = kVersion;
    fileData.header.count = subPatterns::kCount;
    fileData.header.reserved = 0;
    fileData.header.steps = subPatterns::kSteps;
    fileData.header.reserved2 = 0;

    if (fileSystem->exists(path))
    {
        fileSystem->remove(path);
    }
    auto [isOpen, file] = fileSystem->openFile(path, FileSystem::FileOpenMode::kWriteOpen);
    if (isOpen)
    {
        fileSystem->writeFile(&fileData, sizeof(fileData), file);
        fileSystem->closeFile(file);
    }
}
} // namespace

void loadFromWorkspace(FileSystem* fileSystem)
{
    if (!read(fileSystem, cWorkspaceSubPatternsFilePath))
    {
        subPatterns::clearAll();
        return;
    }

    for (int i = 0; i < subPatterns::kCount; i++)
    {
        subPatterns::data[i] = fileData.sp[i];
        subPatterns::sanitize(subPatterns::data[i]);
    }
}

void saveToWorkspace(FileSystem* fileSystem)
{
    bool allEmpty = true;
    for (const subPatterns::strSubPattern& sp : subPatterns::data)
    {
        allEmpty = allEmpty && subPatterns::isEmpty(sp);
    }

    if (allEmpty)
    {
        if (fileSystem->exists(cWorkspaceSubPatternsFilePath))
        {
            fileSystem->remove(cWorkspaceSubPatternsFilePath);
        }
        return;
    }

    memcpy(fileData.sp, subPatterns::data, sizeof(fileData.sp));
    write(fileSystem, cWorkspaceSubPatternsFilePath);
}

void copy(FileSystem* fileSystem, const char* src, const char* dest)
{
    if (read(fileSystem, src))
    {
        write(fileSystem, dest);
    }
    else if (fileSystem->exists(dest))
    {
        fileSystem->remove(dest);
    }
}
} // namespace subPatternsFile
