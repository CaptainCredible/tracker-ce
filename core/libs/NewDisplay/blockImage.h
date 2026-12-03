#ifndef LIBS_NEWDISPLAY_BLOCKIMAGE_H_
#define LIBS_NEWDISPLAY_BLOCKIMAGE_H_

// CE-CC: what the song grid draws in a pattern's track block (see core/source/patternImages.h):
// a colour from a fingerprint of the track's steps, and a bar from its first to its last used step,
// as high as the average pitch of its notes.

#include <stdint.h>

struct strBlockImage
{
    uint16_t hash;  // the fingerprint, never 0 for a track with data; 0: not known
    uint8_t first;  // the first and last used step, 0..255 of the track's length
    uint8_t last;
    uint8_t pitch;  // the average note, 0..127; kNoPitch when the track has fx or volumes only
    uint8_t reserved;

    static constexpr uint8_t kNoPitch = 255;
};

#endif // LIBS_NEWDISPLAY_BLOCKIMAGE_H_
