#!/usr/bin/env python3
"""Renders the effect animations as looping GIFs for the manual (docs/img/anim/).

  /usr/bin/python3 tools/animsim/docs_gifs.py

Uses the simulator's build of libs/anim (animsim.py), so the GIFs are what the Mini draws:
- <effect>.gif: the Inserts page's window, 96x48 at 2x, 4 s. Punch-in effects are pressed at 0.4 s
  and let go at 2.8 s.
- full_<effect>.gif: the full screen of a held punch-in (name and macro bar), 96x48 at 4x, for a few
  punch-only effects.
The page scales them up again with image-rendering: pixelated.
"""
import ctypes
import importlib.util
import math
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, 'docs', 'img', 'anim')

spec = importlib.util.spec_from_file_location('animsim', os.path.join(HERE, 'animsim.py'))
sim = importlib.util.module_from_spec(spec)
sys.argv = sys.argv[:1]
spec.loader.exec_module(sim)
from PIL import Image  # noqa: E402  (after animsim, which checks for it)

PUNCH_ONLY = {'Asplode', 'Tape Stop', 'Grey', 'Asplode2'}
FULL = ['Asplode', 'Asplode2', 'Tape Stop', 'Grey', 'Filter', 'Ring Mod', 'TwinBand', 'Cassette', 'Shifter']
SECONDS = 4.0
PRESS, RELEASE = 0.4, 2.8


def slug(name):
    return re.sub(r'\W+', '', name).lower()


def render(lib, idx, effect, big, scale):
    lib.lib.anim_reset()
    values = [0.0] * 16
    for i, p in enumerate(effect['params'][:16]):
        values[i] = (p['default'] - p['lo']) / (p['hi'] - p['lo']) if p['hi'] > p['lo'] else 0.0
    arr = (ctypes.c_float * 16)(*values)
    out = (ctypes.c_ubyte * (lib.w * lib.h))()
    punch = big or effect['name'] in PUNCH_ONLY
    frames = []
    for f in range(int(SECONDS * sim.FPS)):
        t = f / sim.FPS
        if punch:
            held = PRESS <= t < RELEASE
            since = t - PRESS if held else (t - RELEASE if t >= RELEASE else t + 10.0)
            amount = 1.0 if held else max(0.0, 1.0 - (t - RELEASE) * 20.0) if t >= RELEASE else 0.0
            macro = (0.3 + 0.7 * min(1.0, (t - PRESS) / 1.5)) if held and big else -1.0
        else:
            held, since, amount, macro = True, t, 1.0, -1.0
        level = 0.5 + 0.4 * math.sin(t * 12)
        if effect['name'] == 'Loopr':  # records for 2 s, then PLAY
            arr[0] = 1.0 if t >= 2.0 else 0.0
        lib.lib.anim_frame(idx, t, since, int(held), int(punch), amount, macro, level, arr, int(big),
                           effect['name'].encode(), out)
        img = Image.frombytes('RGB', (lib.w, lib.h), sim.rgb332_to_rgb(bytes(out)))
        frames.append(img.resize((lib.w * scale, lib.h * scale), Image.NEAREST))
    return frames


def save(frames, path):
    frames[0].save(path, save_all=True, append_images=frames[1:], duration=int(1000 / sim.FPS), loop=0,
                   optimize=True, disposal=1)


def main():
    lib = sim.Lib()
    err = lib.build()
    if err:
        print(err)
        sys.exit(1)
    os.makedirs(OUT, exist_ok=True)
    effects = sim.read_effects()
    for idx, e in enumerate(effects):
        if e['name'] == 'Off':
            continue
        save(render(lib, idx, e, False, 2), os.path.join(OUT, slug(e['name']) + '.gif'))
        if e['name'] in FULL:
            save(render(lib, idx, e, True, 4), os.path.join(OUT, 'full_' + slug(e['name']) + '.gif'))
    print('wrote', OUT)


if __name__ == '__main__':
    main()
