#ifndef SOURCE_MTSLICEDETECTOR_H_
#define SOURCE_MTSLICEDETECTOR_H_

#include "mtStructs.h"

// CE-CC 1.1.92: Auto slice, rewritten. The sample is read in hops of kHop frames (5.8 ms); each hop's
// level is taken twice, of the sound and of its slope (the treble weighted, so a hi-hat shows over a
// held bass). A hit is a hop whose level, in dB, is well above the level two and three hops before it
// (by sensitivity: 9 dB at 0 %, 2 dB at 100 %), more than either neighbour, louder than -55 dBFS and at
// least the shortest gap after the last hit. Its slice starts where the attack starts, on the band that
// showed it: the first frame after the quietest moment before the peak that is a quarter of the way
// up, then 2 ms back to a zero crossing.
// Up to MAX_SLICE_NUMBER; a slice at the very start when there is sound before the first hit.
class mtSliceDetector
{
  public:
    // sensitivity: 0..100 % (mtConfig.common.autoSliceSensitivity)
    void start(int16_t* addr, uint32_t len, uint16_t* sliceTab, uint8_t* sliceNumber, uint8_t sensitivity = 50);
    void update(); // a part of the sample a call, until it is done
    uint8_t getState();
    uint8_t getProgress();

    static constexpr uint32_t kHop = 256;
    static constexpr uint32_t kHopsPerUpdate = 48;

  private:
    enum struct detectState
    {
        ended,
        inProgress
    };

    void hop();         // measures hop number hopIndex and decides on the one before it
    void addSlice(uint32_t frame);
    uint32_t attackStart(uint32_t hopOfHit, uint8_t onSlope) const;

    detectState state = detectState::ended;
    int16_t* address = nullptr;
    uint16_t* slice = nullptr;
    uint8_t* sliceNumberToWrite = nullptr;
    uint32_t length = 0;
    uint32_t hops = 0;
    uint32_t hopIndex = 0;
    uint8_t currentSlice = 0;

    float threshold = 5.5f; // dB
    uint32_t minGap = 0;    // frames between hits
    // per band (0 the sound, 1 its slope): the last four hops' levels in dB, newest last
    float level[2][4];
    float onset[3];         // the last three hops' onset strength, newest last
    bool loud[3];           // and whether they were above the floor
    uint8_t band[2];        // the last two hops' stronger band (1: the slope), newest last
    int64_t lastHit = 0;    // frame of the last slice (minus minGap at the start)
    bool soundBeforeHit = false;
    int16_t prev = 0;       // the frame before the hop, for the slope
};

extern mtSliceDetector sliceDetector;

#endif /* SOURCE_MTSLICEDETECTOR_H_ */
