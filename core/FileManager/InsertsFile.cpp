#include "InsertsFile.h"

#include "Platform.h"
#include "fileManager.h"
#include "fileManagerDefs.h"
#include "mtConfig.h"
#include "mtStructs.h"
#include "platformFeatures.h"

#if FEATURE_REALTIME_FX
#include "fx/insertChannels.h"
#include "fx/insertFx.h"
#include "fx/lfo.h"
#endif

#include <cr_section_macros.h>
#include <stddef.h>
#include <string.h>
#include <initializer_list>

__NOINIT(EXTERNAL_RAM) strInsertSlot mtInsertSlots[kInsertChannels][kInsertSlots];
uint8_t mtInsertGroupOf[kGroupSources]; // zeroed at boot (not SDRAM): everything to the mix until a project loads

namespace insertsFile
{
namespace
{
constexpr int kGroupBytes = 12; // kGroupSources, padded
static_assert(kGroupBytes >= kGroupSources);
struct InsertsFileData
{
    struct Header
    {
        char id[4]; // "INSR"
        uint16_t version;
        uint8_t channels, slots, params, reserved;
    } header;
    strInsertSlot slot[kInsertChannels][kInsertSlots];
    uint8_t groupOf[kGroupBytes]; // version 4: each track's and synth part's group, then 0
};

// 1: up to 1.1.36b. 2: 1.1.37b, the slots' LFO (4 bytes more at their end; version 1's slots are
// the same up to there). 3: 1.1.41b, + the line in's channel after the master (versions 1 and 2 have
// 12 channels; the line in loads empty).
// 4: 1.1.58b, + the group buses GRP1, GRP2 after the line in, and the tracks' and synths' groups at
// the end (versions 1-3: the groups load empty, everything to the mix).
// 5: 1.1.59b, the slots' bypass and macros A/B with two destinations each (8 bytes more at their
// end; older slots load with setInsertV5Defaults).
constexpr uint16_t kVersion = 5;
// CE-CC 1.1.92b: the header's reserved byte (written 0 before, and not checked, so older firmware still
// reads the file): kLengthsMark says Loopr's LENGTH has 1/128 and 1/64 before 1/32; without it +2.
constexpr uint8_t kLengthsMark = 1;
constexpr int kVersion2Channels = 12;
constexpr int kVersion3Channels = 13;
constexpr size_t kVersion1SlotSize = offsetof(strInsertSlot, lfoTo);
constexpr size_t kVersion4SlotSize = offsetof(strInsertSlot, bypass);
static_assert(kVersion4SlotSize == kVersion1SlotSize + 4, "versions 2-4: the LFO after the params");
static_assert(kVersion1SlotSize == 2 + 2 * kInsertParams, "version 1's slots: type, reserved, params");
constexpr size_t kSlotCount = kInsertChannels * kInsertSlots;

__NOINIT(EXTERNAL_RAM) InsertsFileData fileData;
__NOINIT(EXTERNAL_RAM) uint8_t rawData[sizeof(InsertsFileData)];

// A slot read from a file: unknown effects become empty, parameters are kept in their range.
void sanitize(strInsertSlot& slot)
{
#if FEATURE_REALTIME_FX
    if (slot.type >= insertfx::kTypeCount || insertfx::isPunchOnly(static_cast<insertfx::Type>(slot.type)))
    {
        slot = emptyInsertSlot();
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
    // 1..count a parameter; CE-CC 1.1.61: kInsertParams + 1 and + 2 macro A and B
    if (slot.lfoTo > d.count && slot.lfoTo != kInsertParams + 1 && slot.lfoTo != kInsertParams + 2)
        slot.lfoTo = 0;
    if (slot.macroTo > d.count && slot.macroTo != kInsertMacroNone)
        slot.macroTo = 0;
    for (uint8_t* to : { &slot.macroTo2, &slot.macroBTo, &slot.macroBTo2 })
    {
        if (*to > d.count)
            *to = 0;
    }
    for (int8_t* amt : { &slot.macroAmt, &slot.macroAmt2, &slot.macroBAmt, &slot.macroBAmt2 })
    {
        if (*amt < -100 || *amt > 100)
            *amt = 100;
    }
    slot.bypass = slot.bypass ? 1 : 0;
    if (slot.lfoShape >= lfo::kShapeCount)
        slot.lfoShape = 0;
    if (slot.lfoRate > lfo::kRateMax)
        slot.lfoRate = lfo::kRateMax;
    if (slot.lfoAmount < -100 || slot.lfoAmount > 100)
        slot.lfoAmount = 0;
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
    if (size <= sizeof(rawData))
    {
        bytesRead = fileSystem->readFile(rawData, size, file);
    }
    fileSystem->closeFile(file);

    InsertsFileData::Header header;
    if (bytesRead != static_cast<int32_t>(size) || size < sizeof(header))
    {
        return false;
    }
    memcpy(&header, rawData, sizeof(header));
    const size_t slotSize = header.version == 1   ? kVersion1SlotSize
                            : header.version < 5 ? kVersion4SlotSize
                                                 : sizeof(strInsertSlot);
    const int channels = header.version < 3   ? kVersion2Channels
                         : header.version < 4 ? kVersion3Channels
                                              : kInsertChannels;
    const size_t fileSlots = static_cast<size_t>(channels) * kInsertSlots;
    const size_t groupBytes = header.version >= 4 ? kGroupBytes : 0;
    if (strncmp(header.id, "INSR", 4) != 0 || header.version < 1 || header.version > kVersion ||
        header.channels != channels || header.slots != kInsertSlots || header.params != kInsertParams ||
        size != sizeof(header) + fileSlots * slotSize + groupBytes)
    {
        return false;
    }
    fileData.header = header;
    // the channels are in order, so an older file's slots are the first ones
    strInsertSlot* slots = &fileData.slot[0][0];
    for (size_t i = 0; i < kSlotCount; i++)
    {
        slots[i] = strInsertSlot{};
        setInsertV5Defaults(slots[i]); // for a slot of version 4 or older, or one not in the file
        if (i >= fileSlots)
            continue; // the line in or the groups, in an older file: empty
        setInsertLfoDefaults(slots[i]); // for a version 1 slot
        memcpy(&slots[i], rawData + sizeof(header) + i * slotSize, slotSize);
#if FEATURE_REALTIME_FX
        if (header.reserved < kLengthsMark && slots[i].type == insertfx::kLoopr)
            slots[i].params[insertfx::kLooprLength] += insertfx::kLooprLengthsAdded;
#endif
    }
    memset(fileData.groupOf, 0, sizeof(fileData.groupOf));
    if (groupBytes > 0)
        memcpy(fileData.groupOf, rawData + sizeof(header) + fileSlots * slotSize, kGroupBytes);
    return true;
}

void write(FileSystem* fileSystem, const char* path)
{
    memcpy(fileData.header.id, "INSR", 4);
    fileData.header.version = kVersion;
    fileData.header.channels = kInsertChannels;
    fileData.header.slots = kInsertSlots;
    fileData.header.params = kInsertParams;
    fileData.header.reserved = kLengthsMark;

    auto [isOpen, file] = fileSystem->openFile(path, FileSystem::FileOpenMode::kWriteOpen);
    if (isOpen)
    {
        fileSystem->writeFile(&fileData, sizeof(fileData), file);
        fileSystem->closeFile(file);
    }
}
} // namespace

uint32_t loads = 0;
uint32_t generation()
{
    return loads;
}

void clear()
{
    loads++;
    for (auto& channel : mtInsertSlots)
    {
        for (auto& slot : channel)
        {
            slot = strInsertSlot{};
            setInsertV5Defaults(slot);
        }
    }
    memset(mtInsertGroupOf, 0, sizeof(mtInsertGroupOf));
}

void loadFromWorkspace(FileSystem* fileSystem)
{
    loads++;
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
    for (int i = 0; i < kGroupSources; i++)
        mtInsertGroupOf[i] = fileData.groupOf[i] <= kInsertGroups ? fileData.groupOf[i] : 0;
}

void saveToWorkspace(FileSystem* fileSystem)
{
    memcpy(fileData.slot, mtInsertSlots, sizeof(fileData.slot));
    memset(fileData.groupOf, 0, sizeof(fileData.groupOf));
    memcpy(fileData.groupOf, mtInsertGroupOf, kGroupSources);
    write(fileSystem, cWorkspaceInsertsFilePath);
}

bool adoptLegacyMasterCassette()
{
#if FEATURE_REALTIME_FX
    auto& cfg = mtConfig.common;
    if (!cfg.cassetteEnable)
    {
        return false;
    }
    cfg.cassetteEnable = 0;
    saveConfigAsap();

    for (strInsertSlot& slot : mtInsertSlots[insertfx::kMaster])
    {
        if (slot.type != insertfx::kOff)
        {
            continue;
        }
        auto to127 = [](uint8_t v) { return static_cast<int16_t>(v > 100 ? 127 : (v * 127 + 50) / 100); };
        slot = emptyInsertSlot();
        setInsertLfoDefaults(slot);
        slot.type = insertfx::kCassette;
        slot.params[insertfx::kCassetteDrive] = to127(cfg.cassetteDrive);
        slot.params[insertfx::kCassetteWow] = to127(cfg.cassetteWow);
        slot.params[insertfx::kCassetteFlutter] = to127(cfg.cassetteFlutter);
        slot.params[insertfx::kCassetteHiss] = to127(cfg.cassetteHiss);
        slot.params[insertfx::kCassetteDropout] = to127(cfg.cassetteDropout);
        slot.params[insertfx::kCassetteStereo] = to127(cfg.cassetteStereo);
        slot.params[insertfx::kCassetteLowCut] = to127(cfg.cassetteLowCut);
        slot.params[insertfx::kCassetteHighCut] = to127(cfg.cassetteHighCut);
        slot.params[insertfx::kCassetteMix] = to127(cfg.cassetteWet);
        return true;
    }
#endif
    return false; // every master slot is taken: the setting is dropped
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
