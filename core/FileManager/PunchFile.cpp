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
#include <stddef.h>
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

// 1: 1.1.24b, one chain (3 slots). 2: two chains (6 slots). 3: 1.1.34b, slots with the LFO (4 bytes
// more at their end; older slots are the same up to there). 4: 1.1.35b, + the envelope's sustain and 3
// spare bytes. The header says how many slots follow.
constexpr uint16_t kVersion = 4;
// CE-CC 1.1.92b: a slot's first spare byte (written 0 before, and not read, so older firmware still
// reads the file): kLengthsMark says Loopr's LENGTH has 1/128 and 1/64 before 1/32; without it +2.
constexpr uint8_t kLengthsMark = 1;
constexpr size_t kOldSlotSize = offsetof(strPunchSlot, modMode);
constexpr size_t kVersion3SlotSize = offsetof(strPunchSlot, envSustain);
static_assert(sizeof(strPunchSlot) == kVersion3SlotSize + 4, "version 4's slots: sustain and 3 spare bytes");
static_assert(kOldSlotSize == 8 + 2 * kInsertParams, "versions 1 and 2's slots: the settings and the params");
constexpr int kVersion1Slots = 3;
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
    slot.release = s.release;
    slot.modMode = s.modMode;
    slot.lfoShape = s.lfoShape;
    slot.lfoRate = s.lfoRate;
    slot.lfoAmount = s.lfoAmount;
    slot.envSustain = s.envSustain;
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
    if (slot.release > punch::kTimeMax)
        slot.release = punch::kTimeMax;
    if (slot.modMode >= punch::kModCount)
        slot.modMode = punch::kModEnvelope;
    if (slot.lfoShape >= punch::kLfoShapeCount)
        slot.lfoShape = 0;
    if (slot.lfoRate > punch::kLfoRateMax)
        slot.lfoRate = punch::kLfoRateMax;
    if (slot.lfoAmount < -punch::kAmountMax || slot.lfoAmount > punch::kAmountMax)
        slot.lfoAmount = 0;
    if (slot.envSustain > punch::kSustainMax)
        slot.envSustain = punch::kSustainMax;
    memset(slot.spare, 0, sizeof(slot.spare));
#else
    (void)slot;
#endif
}

static_assert(sizeof(PunchFileData) ==
              sizeof(PunchFileData::Header) + kPunchSlots * sizeof(strPunchSlot) + sizeof(uint32_t),
              "the file is the header, the slots and the armed tracks, unpadded");
__NOINIT(EXTERNAL_RAM) uint8_t rawData[sizeof(PunchFileData)];

// Into fileData; a version 1 file fills PFX1, and PFX2 is empty.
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
    if (size <= sizeof(rawData))
    {
        bytesRead = fileSystem->readFile(rawData, size, file);
    }
    fileSystem->closeFile(file);

    PunchFileData::Header header;
    if (bytesRead != static_cast<int32_t>(size) || size < sizeof(header))
    {
        return false;
    }
    memcpy(&header, rawData, sizeof(header));
    const int slots = header.version == 1 ? kVersion1Slots : kPunchSlots;
    const size_t slotSize = header.version < 3 ? kOldSlotSize : header.version == 3 ? kVersion3SlotSize : sizeof(strPunchSlot);
    const size_t expected = sizeof(header) + slots * slotSize + sizeof(uint32_t);
    if (strncmp(header.id, "PNCH", 4) != 0 || header.version < 1 || header.version > kVersion ||
        header.slots != slots || header.params != kInsertParams || size != expected)
    {
        return false;
    }
    fileData.header = header;
    for (int s = 0; s < kPunchSlots; s++)
    {
        if (s < slots)
        {
            emptySlot(fileData.punch.slot[s]); // the newer settings' defaults, for an older slot
            memcpy(&fileData.punch.slot[s], rawData + sizeof(header) + s * slotSize, slotSize);
#if FEATURE_REALTIME_FX
            if (fileData.punch.slot[s].spare[0] < kLengthsMark && fileData.punch.slot[s].type == insertfx::kLoopr)
                fileData.punch.slot[s].params[insertfx::kLooprLength] += insertfx::kLooprLengthsAdded;
#endif
            sanitize(fileData.punch.slot[s]);
        }
        else
        {
            emptySlot(fileData.punch.slot[s]);
        }
    }
    memcpy(&fileData.punch.armedTracks, rawData + sizeof(header) + slots * slotSize, sizeof(uint32_t));
    return true;
}

bool write(FileSystem* fileSystem, const char* path)
{
    memcpy(fileData.header.id, "PNCH", 4);
    fileData.header.version = kVersion;
    fileData.header.slots = kPunchSlots;
    fileData.header.params = kInsertParams;
    for (strPunchSlot& slot : fileData.punch.slot)
        slot.spare[0] = kLengthsMark;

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
    for (strPunchSlot& slot : mtPunch.slot)
    {
        defaultSlot(slot, insertfx::kOff);
    }
    defaultSlot(mtPunch.slot[0], insertfx::kAsplode);                // PFX1 slot 1 (Shift+FX1)
    defaultSlot(mtPunch.slot[1], insertfx::kTapeStop);               // PFX1 slot 2
    defaultSlot(mtPunch.slot[kInsertSlots], insertfx::kFadeToGrey);  // PFX2 slot 1 (Shift+FX2)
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
