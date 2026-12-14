#!/usr/bin/env python3
"""CE-CC: renders the manual's audio examples with the Mini's own effect code.

Builds core/libs/Audio/fx for the computer (a few ARM-only lines swapped for plain C++ in a
temporary copy; the firmware's files are not touched), runs render.cpp, and writes AAC files to
docs/audio/ (the manual's effect reference plays them).

    python3 tools/audiosim/render.py            # build, render, convert
    python3 tools/audiosim/render.py --wav DIR  # keep the WAVs in DIR too
    python3 tools/audiosim/render.py --only a,b # convert only these (AAC isn't byte-identical
                                                # from run to run: leave the others alone)
"""
import glob, os, re, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
FX = os.path.join(ROOT, 'core/libs/Audio/fx')
POLYVERB = os.path.join(ROOT, 'core/libs/Audio/Polyverb')
SDK = os.path.join(ROOT, 'synth/include/PolySynth/sdk/SynthVoiceSDK.h')
OUT = os.path.join(ROOT, 'docs/audio')


def build(tmp):
    src, inc = os.path.join(tmp, 'src'), os.path.join(tmp, 'inc')
    os.makedirs(src)
    os.makedirs(os.path.join(inc, 'PolySynth/sdk'))
    for f in glob.glob(os.path.join(FX, '*.cpp')):
        s = open(f).read()
        if 'asm volatile("dmb"' in s:  # a barrier for the audio interrupt
            s = '#include <atomic>\n' + s.replace('asm volatile("dmb" ::: "memory");',
                                                  'std::atomic_thread_fence(std::memory_order_seq_cst);')
        open(os.path.join(src, os.path.basename(f)), 'w').write(s)
    for f in glob.glob(os.path.join(POLYVERB, '*.h')):
        shutil.copy(f, inc)
    u = os.path.join(inc, 'util.h')  # Clip16's ssat
    s = open(u).read()
    s = re.sub(r'int32_t result;\s*__asm\("ssat[^;]*;\s*return result;',
               'return x > 32767 ? 32767 : x < -32768 ? -32768 : x;', s)
    open(u, 'w').write(s)
    open(os.path.join(inc, 'cr_section_macros.h'), 'w').write(
        '#pragma once\n#define __NOINIT(x)\n#define __DATA(x)\n#define __BSS(x)\n')
    open(os.path.join(inc, 'interruptsControl.h'), 'w').write(
        '#pragma once\n#define DISABLE_AUDIO_INTERRUPTS()\n#define ENABLE_AUDIO_INTERRUPTS()\n')
    # the effects use two of the synth SDK's helpers: copy those, not the SDK (boost, fmt, ...)
    sdk = open(SDK).read()
    helpers = re.search(r'(inline float fastSine.*?\n}\n).*?(inline float fastPow2.*?\n}\n)', sdk, re.S)
    open(os.path.join(inc, 'PolySynth/sdk/SynthVoiceSDK.h'), 'w').write(
        '#pragma once\n#include <algorithm>\n#include <cmath>\n#include <cstdint>\n'
        'namespace polysynth::sdk {\n' + helpers.group(1) + helpers.group(2) + '}\n')
    exe = os.path.join(tmp, 'render')
    cmd = ['clang++', '-std=c++17', '-O2', '-DPLATFORM_IMX', '-w', '-I' + inc, '-I' + FX,
           '-I' + os.path.join(ROOT, 'core/include'), '-o', exe, os.path.join(HERE, 'render.cpp')] + \
          sorted(glob.glob(os.path.join(src, '*.cpp')))
    subprocess.run(cmd, check=True)
    return exe


def main():
    keep = sys.argv[sys.argv.index('--wav') + 1] if '--wav' in sys.argv else None
    only = set(sys.argv[sys.argv.index('--only') + 1].split(',')) if '--only' in sys.argv else None
    with tempfile.TemporaryDirectory() as tmp:
        exe = build(tmp)
        wav = keep or os.path.join(tmp, 'wav')
        os.makedirs(wav, exist_ok=True)
        subprocess.run([exe, wav], check=True)
        os.makedirs(OUT, exist_ok=True)
        for f in sorted(glob.glob(os.path.join(wav, '*.wav'))):
            if only is not None and os.path.basename(f)[:-4] not in only:
                continue
            dst = os.path.join(OUT, os.path.basename(f)[:-4] + '.m4a')
            subprocess.run(['afconvert', '-f', 'm4af', '-d', 'aac', '-b', '128000', f, dst], check=True)
        print('wrote', len(glob.glob(os.path.join(OUT, '*.m4a'))), 'files to', os.path.relpath(OUT, ROOT))


if __name__ == '__main__':
    main()
