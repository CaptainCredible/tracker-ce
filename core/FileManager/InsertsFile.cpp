#include "InsertsFile.h"

#include "Platform.h"
#include "fileManager.h"
#include "fileManagerDefs.h"
#include "mtStructs.h"
#include "platformFeatures.h"

#if FEATURE_REALTIME_FX
#include "fx/insertFx.h"
#endif

#include <cr_section_macros.h>
#include <string.h>

__NOINIT(EXTERNAL_RAM) strInsertSlot mtInsertSlots[kInsertChannels][kInsertSlots];

namespace insertsFile
{
namespace
{
struct InsertsFileData
{
    struct Header
    {
        char id[4]; // "INSR"
        uint16_t version;
        uint8_t channels, slots, params, reserved;
    } header;
    strInsertSlot slot[kInsertChannels][kInsertSlots];
};

constexpr uint16_t kVersion = 1;

__NOINIT(EXTERNAL_RAM) InsertsFileData fileData;

// A slot read from a file: unknown effects become empty, parameters are kept in their range.
void sanitize(strInsertSlot& slot)
{
#if FEATURE_REALTIME_FX
    if (slot.type >= insertfx::kTypeCount)
    {
        slot = strInsertSlot{};
        return;
    }
    const insertfx::Desc& d = insertfx::describe(static_cast<insertfx::Type>(slot.type));
    for (int i = 0; i < kInsertParams; i++)
    {
        if (i < d.count)
        {
            const insertfx::ParamDesc& p = d.p[i];
            slot.params[i] = slot.params[i] < p.min ? p.min : (slot.params[i] > p.max ? p.max : slot.params[i]);
        }
        else
        {
            slot.params[i] = 0;
        }
    }
#else
    (void)slot;
#endif
}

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
           strncmp(fileData.header.id, "INSR", 4) == 0 && fileData.header.version == kVersion &&
           fileData.header.channels == kInsertChannels && fileData.header.slots == kInsertSlots &&
           fileData.header.params == kInsertParams;
}

void write(FileSystem* fileSystem, const char* path)
{
    memcpy(fileData.header.id, "INSR", 4);
    fileData.header.version = kVersion;
    fileData.header.channels = kInsertChannels;
    fileData.header.slots = kInsertSlots;
    fileData.header.params = kInsertParams;
    fileData.header.reserved = 0;

    auto [isOpen, file] = fileSystem->openFile(path, FileSystem::FileOpenMode::kWriteOpen);
    if (isOpen)
    {
        fileSystem->writeFile(&fileData, sizeof(fileData), file);
        fileSystem->closeFile(file);
    }
}
} // namespace

void clear()
{
    for (auto& channel : mtInsertSlots)
    {
        for (auto& slot : channel)
        {
            slot = strInsertSlot{};
        }
    }
}

void loadFromWorkspace(FileSystem* fileSystem)
{
    if (!read(fileSystem, cWorkspaceInsertsFilePath))
    {
        clear();
        return;
    }

    for (int ch = 0; ch < kInsertChannels; ch++)
    {
        for (int s = 0; s < kInsertSlots; s++)
        {
            mtInsertSlots[ch][s] = fileData.slot[ch][s];
            sanitize(mtInsertSlots[ch][s]);
        }
    }
}

void saveToWorkspace(FileSystem* fileSystem)
{
    memcpy(fileData.slot, mtInsertSlots, sizeof(fileData.slot));
    write(fileSystem, cWorkspaceInsertsFilePath);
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
} // namespace insertsFile
