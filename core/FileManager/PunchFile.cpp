#include "PunchFile.h"

#include "Platform.h"
#include "fileManagerDefs.h"
#include "mtStructs.h"
#include "platformFeatures.h"

#if FEATURE_REALTIME_FX
#include "fx/insertFx.h"
#include "fx/punch.h"
#endif

#include <cr_section_macros.h>
#include <stdio.h>
#include <string.h>

__NOINIT(EXTERNAL_RAM) strPunch mtPunch;

namespace punchFile
{
namespace
{
struct PunchFileData
{
    struct Header
    {
        char id[4]; // "PNCH"
        uint16_t version;
        uint8_t slots, params;
    } header;
    strPunch punch;
};

constexpr uint16_t kVersion = 1;
constexpr char kFolder[] = "Punch FX";
constexpr char kDefaultPath[] = "Punch FX/Default";
constexpr char kSetupFormat[] = "Punch FX/Setup %02d";

__NOINIT(EXTERNAL_RAM) PunchFileData fileData;

void emptySlot(strPunchSlot& slot)
{
    slot = strPunchSlot{};
#if FEATURE_REALTIME_FX
    const punch::Settings s = punch::defaultSettings(insertfx::kOff);
    slot.macroTarget = s.macroTarget;
    slot.envTarget = s.envTarget;
    slot.envAmount = s.envAmount;
    slot.envAttack = s.envAttack;
    slot.envDecay = s.envDecay;
    slot.wet = s.wet;
#endif
}

#if FEATURE_REALTIME_FX
void defaultSlot(strPunchSlot& slot, insertfx::Type type)
{
    emptySlot(slot);
    insertfx::Slot fx;
    insertfx::setDefaults(fx, type);
    slot.type = fx.type;
    memcpy(slot.params, fx.params, sizeof(slot.params));
    const punch::Settings s = punch::defaultSettings(type);
    slot.macroTarget = s.macroTarget;
    slot.envTarget = s.envTarget;
}
#endif

// A slot read from a file: unknown effects become empty, values are kept in their range. A
// punch-only effect a second time (only from a broken file) is refused later, when it is loaded.
void sanitize(strPunchSlot& slot)
{
#if FEATURE_REALTIME_FX
    if (slot.type >= insertfx::kTypeCount)
    {
        emptySlot(slot);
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
    if (slot.macroTarget >= punch::kTargetCount)
        slot.macroTarget = punch::kTargetNone;
    if (slot.envTarget >= punch::kTargetAttack)
        slot.envTarget = punch::kTargetNone;
    if (slot.envAmount < -punch::kAmountMax || slot.envAmount > punch::kAmountMax)
        slot.envAmount = 0;
    if (slot.envAttack > punch::kTimeMax)
        slot.envAttack = punch::kTimeMax;
    if (slot.envDecay > punch::kTimeMax)
        slot.envDecay = punch::kTimeMax;
    if (slot.wet > punch::kWetMax)
        slot.wet = punch::kWetMax;
    slot.reserved = 0;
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

    if (bytesRead != static_cast<int32_t>(sizeof(fileData)) || strncmp(fileData.header.id, "PNCH", 4) != 0 ||
        fileData.header.version != kVersion || fileData.header.slots != kPunchSlots ||
        fileData.header.params != kInsertParams)
    {
        return false;
    }
    for (strPunchSlot& slot : fileData.punch.slot)
    {
        sanitize(slot);
    }
    return true;
}

bool write(FileSystem* fileSystem, const char* path)
{
    memcpy(fileData.header.id, "PNCH", 4);
    fileData.header.version = kVersion;
    fileData.header.slots = kPunchSlots;
    fileData.header.params = kInsertParams;

    auto [isOpen, file] = fileSystem->openFile(path, FileSystem::FileOpenMode::kWriteOpen);
    if (!isOpen)
    {
        return false;
    }
    const int32_t written = fileSystem->writeFile(&fileData, sizeof(fileData), file);
    fileSystem->closeFile(file);
    return written == static_cast<int32_t>(sizeof(fileData));
}

// A setup or template: the slots only.
bool writeSlots(FileSystem* fileSystem, const char* path)
{
    if (!fileSystem->exists(kFolder))
    {
        fileSystem->mkdir(0, kFolder);
    }
    memcpy(fileData.punch.slot, mtPunch.slot, sizeof(fileData.punch.slot));
    fileData.punch.armedTracks = 0;
    return write(fileSystem, path);
}
} // namespace

void setBuiltIn()
{
#if FEATURE_REALTIME_FX
    defaultSlot(mtPunch.slot[0], insertfx::kAsplode);
    defaultSlot(mtPunch.slot[1], insertfx::kTapeStop);
    defaultSlot(mtPunch.slot[2], insertfx::kOff);
#else
    for (strPunchSlot& slot : mtPunch.slot)
    {
        emptySlot(slot);
    }
#endif
    mtPunch.armedTracks = 0;
}

void loadDefault(FileSystem* fileSystem)
{
    if (read(fileSystem, kDefaultPath))
    {
        memcpy(mtPunch.slot, fileData.punch.slot, sizeof(mtPunch.slot));
        mtPunch.armedTracks = 0;
    }
    else
    {
        setBuiltIn();
    }
}

void loadFromWorkspace(FileSystem* fileSystem)
{
    if (read(fileSystem, cWorkspacePunchFilePath))
    {
        mtPunch = fileData.punch;
    }
    else
    {
        loadDefault(fileSystem);
    }
}

void saveToWorkspace(FileSystem* fileSystem)
{
    fileData.punch = mtPunch;
    write(fileSystem, cWorkspacePunchFilePath);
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

bool saveAsDefault(FileSystem* fileSystem)
{
    return writeSlots(fileSystem, kDefaultPath);
}

int exportSetup(FileSystem* fileSystem)
{
    char path[40];
    for (int number = 1; number <= kMaxSetup; number++)
    {
        snprintf(path, sizeof(path), kSetupFormat, number);
        if (!fileSystem->exists(path))
        {
            return writeSlots(fileSystem, path) ? number : 0;
        }
    }
    return 0;
}

bool importSetup(FileSystem* fileSystem, int number)
{
    char path[40];
    snprintf(path, sizeof(path), kSetupFormat, number);
    if (number < 1 || number > kMaxSetup || !read(fileSystem, path))
    {
        return false;
    }
    memcpy(mtPunch.slot, fileData.punch.slot, sizeof(mtPunch.slot));
    return true;
}
} // namespace punchFile
