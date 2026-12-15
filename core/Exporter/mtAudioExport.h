#ifndef EXPORTER_MTAUDIOEXPORT_H_
#define EXPORTER_MTAUDIOEXPORT_H_

#include "AudioStream.h"
#include "Platform.h"
#include "elapsedMillis.h"
#include "wavHeaderReader.h"

enum enExportType
{
    exportSong = 0,
    exportSongStems,
    exportPattern,
    exportPatternStems,

    exportPatternSelection,

    // CE-CC: a project's preview: the master for a few seconds, the song played from a set slot,
    // with a short fade at the end (setPreview() first)
    exportPreview,

    exportTypesCount
};

const uint8_t numOfAudioBlocksInPacket = 70; // ile blokow w buforze na 1 stem

class mtAudioExport
{

  public:
    enum exportStatus
    {
        statusIdle,
        statusRender,

        statusRawToWavs_init,
        statusRawToWavs_startWav,
        statusRawToWavs_update,
        statusRawToWavs_finish,
    };

    void init(FileSystem* fileSystem);
    void update();

    void start(const char* path, uint8_t mode);
    void cancel();

    uint8_t getStatus();
    uint8_t getProgress();
    void setOnLastStep();
    uint32_t getRenderLength();

    // CE-CC: what the next exportPreview plays: the song from songPos, seconds long
    void setPreview(uint8_t songPos, uint8_t seconds);
    bool isPreview() const { return selectedMode == exportPreview; }

    // CE-CC Freeze: the next selection render records these sources, summed, in place of the master
    // (no sends, groups or master effects): bits 0-7 the sample tracks' voices, 8-10 the synth parts
    // (a synth plays in its part, not in the track's voice), each as it leaves its inserts and pan.
    // Cleared when the render ends. 0: an ordinary render.
    static constexpr uint8_t kFreezeSynthBit = 8;
    void setFreezeTracks(uint16_t mask) { freezeTracks = mask; }
    uint16_t getFreezeTracks() const { return freezeTracks; }

    enum enStem
    {
        stem_tracks_start,
        stem_track_1 = stem_tracks_start,
        stem_track_2,
        stem_track_3,
        stem_track_4,
        stem_track_5,
        stem_track_6,
        stem_track_7,
        stem_track_8,

#ifdef FEATURE_SYNTH
        stem_synth_1,
        stem_synth_2,
        stem_synth_3,
#endif

        stem_reverb,
        stem_delay,

        stem_master,

        stem_totalCount,
    };

    static constexpr uint8_t kFreezeSources = kFreezeSynthBit + kSynthParts;
    static enStem freezeStem(uint8_t source)
    {
#ifdef FEATURE_SYNTH
        if (source >= kFreezeSynthBit)
            return (enStem)((int)stem_synth_1 + source - kFreezeSynthBit);
#endif
        return (enStem)((int)stem_tracks_start + source);
    }

  private:
    FileSystem* fileSystem = nullptr;

    uint16_t freezeTracks = 0;
    void mixFreezeTracks(int16_t* block); // the frozen sources' block over the master's

    elapsedMillis totalExportTimer = 0;

    uint16_t stemSelectionMask = 0b0000011111111111;

    uint32_t bytesWrittenInStem[stem_totalCount];
    uint16_t bufferedBlocks[stem_totalCount] = { 0 };

    uint8_t maxStemInCurrentExport = 0;

    uint32_t seqTimerPeriod = 0;
    uint32_t seqTimerLastExecutionTime = 0;
    float seqTimerRemainder = 0.0;

    bool lastSequenceStep = false;
    enExportType selectedMode = exportPattern;

    uint16_t songLength = 1;

    uint16_t maxBlocksForStem = numOfAudioBlocksInPacket;

    uint32_t multipacketsInRawTotal = 0; // ile multipaczek zrzucone do SD
    uint32_t lastMultipacketBlocksCount = 0;

    int consecutiveEmptyBuffers = 0;
    int fxTimeBuffers;
    int buffersAfterStop;

    bool renderFinished = false;

    // CE-CC: exportPreview
    uint8_t previewSongPos = 0;
    uint32_t previewBlocks = 0;     // how many it renders
    uint32_t previewBlocksDone = 0; // rendered so far
    static constexpr uint32_t kPreviewFadeBlocks = (uint32_t)(0.3f * 44100.0f / AUDIO_BLOCK_SAMPLES); // 0.3 s
    bool previewBlockWritten(int16_t* block); // true: the preview is finished

    static constexpr float kAudioSampleRate = 44100.0f;

    static constexpr int kMaxExportTimeAfterStopSequenceSec = 60;
    static constexpr int kMaxBuffersAfterStop =
      (kMaxExportTimeAfterStopSequenceSec * kAudioSampleRate) / AUDIO_BLOCK_SAMPLES;

    void updateRender();
    void rawToWavs_init();
    void rawToWavs_startWav();
    void rawToWavs_update();
    void rawToWavs_finish();
    void handleStem(uint8_t stemIdx);
    void handleError(uint16_t);

    bool isStemActive(int stemIdx);
    bool exportOnlyMaster();

    void saveMasterBufferToSD(uint8_t);
    void saveRawStemsBufferToSD(uint8_t closeFile);

    bool isBufferSilent(const int16_t* buffer);

    void setExternalSettings();
    void callBackExternalSettings();

    void finishRender();
    void runSequence();

    float getRawToWavProgress();

    struct strRawToWav
    {
        uint8_t stemIndex = 0;

        uint32_t currentMultipacket = 0;
        uint32_t totalPacketProcessed = 0;

    } raw;

    exportStatus status;
};

extern mtAudioExport exporter;

#endif /* EXPORTER_MTAUDIOEXPORT_H_ */
