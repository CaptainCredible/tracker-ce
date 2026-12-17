#include "fileManagerDefs.h"
#include "mtStructs.h"

#include "fileManager.h"
#include "fileTransfer.h"
#include "util_string.h"
#include <cr_section_macros.h>
#include <vector>

__NOINIT(EXTERNAL_RAM) static char s_drawWaveformPath[PATCH_SIZE];

// waveform draw import
uint32_t samplesCount = 0;
uint32_t waveformfileSizeLeft = 0;
int waveformChannels = 0;
float waveformStepSamples;
uint16_t waveBytesPerSample;
uint16_t waveformIndex;
std::vector<int8_t*>* waveformStepLower;
std::vector<int8_t*>* waveformStepUpper;
// CE-CC 1.1.92: the part drawn (zoom), 0..MAX_16BIT of the file, and where it starts and how long it is
static uint16_t waveformFrom = 0, waveformTo = MAX_16BIT;
static uint32_t waveformDataStart = 0, waveformFirstFrame = 0, waveformFrames = 0;

uint16_t waveformAudioFormat;
uint16_t waveformBitsPerSample;

static inline int16_t getConvertedSample(uint32_t& sample);

void cFileManager::updateDrawSampleWaveform()
{
    switch (currentOperationStep)
    {
        case 0: drawSampleWaveformInit(); break;
        case 1: drawSampleWaveformUpdate(); break;
        case 2: drawSampleWaveformFinish(); break;
        default: stopOperationWithError(fmDrawingSampleWaveformError); break;
    }
}

uint32_t cFileManager::getImportingSamplesCount()
{
    return samplesCount;
}

void cFileManager::drawSampleWaveformInit()
{
    if (fileSystem->isFileOpen(wavfile))
    {
        fileSystem->closeFile(wavfile, false);
    }

    [[maybe_unused]] auto [isOpen, fileHandle] =
      fileSystem->openFile(s_drawWaveformPath, FileSystem::FileOpenMode::kRead, &wavfile);

    if (!isOpen)
    {
        stopOperationWithError(fmDrawingSampleWaveformError);
        return;
    }

    strWavFileHeader wavHeader;
    if (!readHeader(&wavHeader, wavfile) || !checkSampleValid(wavHeader))
    {
        fileSystem->closeFile(wavfile, false);
        stopOperationWithError(fmDrawingSampleWaveformError);
        return;
    }

    size_t fileAvailable = fileSystem->getFileAvailable(wavfile);

    waveBytesPerSample = (wavHeader.bitsPerSample / 8) * wavHeader.numChannels;
    waveformBitsPerSample = wavHeader.bitsPerSample;
    waveformAudioFormat = wavHeader.AudioFormat;
    waveformfileSizeLeft =
      (fileAvailable <= wavHeader.subchunk2Size) ? fileAvailable : wavHeader.subchunk2Size;

    samplesCount = waveformfileSizeLeft / waveBytesPerSample;
    waveformDataStart = static_cast<uint32_t>(fileSystem->getFileSize(wavfile) - fileAvailable);
    waveformFirstFrame = static_cast<uint32_t>(static_cast<uint64_t>(samplesCount) * waveformFrom / MAX_16BIT);
    waveformFrames = static_cast<uint32_t>(static_cast<uint64_t>(samplesCount) * (waveformTo - waveformFrom) / MAX_16BIT);
    if (waveformFirstFrame + waveformFrames > samplesCount)
        waveformFrames = samplesCount - waveformFirstFrame;

    waveformStepLower->erase(waveformStepLower->begin() +
                               std::min<int>(wavHeader.numChannels, waveformStepLower->size()),
                             waveformStepLower->end());
    waveformStepUpper->erase(waveformStepUpper->begin() +
                               std::min<int>(wavHeader.numChannels, waveformStepUpper->size()),
                             waveformStepUpper->end());

    if (samplesCount == 0 || waveformfileSizeLeft == 0)
    {
        status = fmDrawingSampleWaveformEnd;
        currentOperationStep = 0;
        currentOperation = fmNoOperation;
        waveformStepLower->clear();
        waveformStepUpper->clear();

        if (fileSystem->isFileOpen(wavfile))
        {
            fileSystem->closeFile(wavfile, false);
        }

        return;
    }

    waveformStepSamples = waveformFrames / 600.0f;
    if (waveformStepSamples < 1)
    {
        waveformStepSamples = 1;
    }

    waveformIndex = 0;

    moveToNextOperationStep();
}

void cFileManager::drawSampleWaveformUpdate()
{
    if (fileSystem->isFileOpen(wavfile))
    {
        uint32_t samplein;
        int16_t sampleout;

        // CE-CC 1.1.92: each column reads its own frame (from the part drawn), so a zoomed-in view
        // stays in step and stereo files no longer drift
        while (waveformIndex < 600 && (waveformStepSamples * waveformIndex) < waveformFrames)
        {
            assert(waveformStepLower->size() == waveformStepUpper->size());
            const uint32_t frame = waveformFirstFrame + static_cast<uint32_t>(waveformStepSamples * waveformIndex);
            fileSystem->seekFile(waveformDataStart + frame * waveBytesPerSample, wavfile);
            for (int channel = 0; channel < (int)waveformStepLower->size(); channel++)
            {
                fileSystem->readFile(&samplein, 4, wavfile);
                sampleout = getConvertedSample(samplein);

                if (sampleout > 0)
                {
                    (*waveformStepUpper)[channel][waveformIndex] = sampleout / 300;
                    (*waveformStepLower)[channel][waveformIndex] = -(sampleout / 300);
                }
                else if (sampleout < 0)
                {
                    (*waveformStepUpper)[channel][waveformIndex] = -(sampleout / 300);
                    (*waveformStepLower)[channel][waveformIndex] = sampleout / 300;
                }
                else
                {
                    (*waveformStepUpper)[channel][waveformIndex] = 0;
                    (*waveformStepLower)[channel][waveformIndex] = 0;
                }

                fileSystem->seekFileCur((waveBytesPerSample / (int)waveformStepLower->size() - 4),
                                        wavfile);
            }

            waveformIndex++;
        }
        // columns past the end of a short file: empty
        for (uint16_t i = waveformIndex; i < 600; i++)
        {
            for (int channel = 0; channel < (int)waveformStepLower->size(); channel++)
            {
                (*waveformStepUpper)[channel][i] = 0;
                (*waveformStepLower)[channel][i] = 0;
            }
        }
    }

    fileSystem->closeFile(wavfile, false);

    moveToNextOperationStep();
}

static inline int16_t getConvertedSample(uint32_t& sample)
{
    uint8_t* inputData = (uint8_t*)&sample;

    switch (waveformAudioFormat)
    {
        case wavFormatPCM:
            switch (waveformBitsPerSample)
            {
                case 8: return (((int16_t)*inputData) - 128) << 8;
                case 16: return *(int16_t*)(inputData);
                case 24:
                {
                    // to avoid unaligned access
                    uint8_t lowerByte = inputData[1];
                    uint8_t upperByte = inputData[2];

                    return (int16_t)((uint16_t)lowerByte | (uint16_t)upperByte << 8);
                }
                case 32: return *(int16_t*)(&inputData[2]);
                default: return 0; // unsupported format
            }
        case wavFormatFloat: return (int16_t)(*((float*)inputData) * INT16_MAX);
        default: return 0; // unsupported format
    }
}

void cFileManager::drawSampleWaveformFinish()
{
    if (fileSystem->isFileOpen(wavfile))
    {
        fileSystem->closeFile(wavfile, false);
    }

    status = fmDrawingSampleWaveformEnd;
    currentOperationStep = 0;
    currentOperation = fmNoOperation;
}

bool cFileManager::drawSampleWaveform(const char* filePath,
                                      std::vector<int8_t*>& lower,
                                      std::vector<int8_t*>& upper,
                                      uint16_t from,
                                      uint16_t to)
{
    stopAutosave();

    if (status != fmIdle)
        return false;
    if (currentOperation != fmNoOperation)
        return false;
    if (filePath == nullptr || filePath[0] == '\0')
        return false;

    polystrncpy(s_drawWaveformPath, filePath, sizeof(s_drawWaveformPath));
    waveformStepLower = &lower;
    waveformStepUpper = &upper;
    waveformFrom = from;
    waveformTo = to > from ? to : MAX_16BIT;

    status = fmDrawingSampleWaveform;
    currentOperationStep = 0;
    currentOperation = fmDrawSampleWaveform;

    return true;
}
