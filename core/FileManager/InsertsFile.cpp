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

// 1: up to 1.1.36b. 2: 1.1.37b, the slots' LFO (4 bytes more at their end; version 1's slots are
// the same up to there). 3: 1.1.41b, + the line in's channel after the master (versions 1 and 2 have
// 12 channels; the line in loads empty).
constexpr uint16_t kVersion = 3;
constexpr int kVersion2Channels = 12;
constexpr size_t kVersion1SlotSize = offsetof(strInsertSlot, lfoTo);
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
    if (slot.lfoTo > d.count)
        slot.lfoTo = 0;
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
    const size_t slotSize = header.version == 1 ? kVersion1SlotSize : sizeof(strInsertSlot);
    const int channels = header.version < 3 ? kVersion2Channels : kInsertChannels;
    const size_t fileSlots = static_cast<size_t>(channels) * kInsertSlots;
    if (strncmp(header.id, "INSR", 4) != 0 || header.version < 1 || header.version > kVersion ||
        header.channels != channels || header.slots != kInsertSlots || header.params != kInsertParams ||
        size != sizeof(header) + fileSlots * slotSize)
    {
        return false;
    }
    fileData.header = header;
    // the channels are in order, so an older file's slots are the first ones
    strInsertSlot* slots = &fileData.slot[0][0];
    for (size_t i = 0; i < kSlotCount; i++)
    {
        slots[i] = strInsertSlot{};
        if (i >= fileSlots)
            continue; // the line in, in an older file: empty
        setInsertLfoDefaults(slots[i]); // for a version 1 slot
        memcpy(&slots[i], rawData + sizeof(header) + i * slotSize, slotSize);
    }
    return true;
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
        slot = strInsertSlot{};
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
