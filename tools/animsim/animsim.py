#!/usr/bin/env python3
"""CE-CC: the effect animation simulator.

Runs the Tracker Mini's own animation code (core/libs/anim) on the computer, as the Mini shows it:
the 96 x 48 RGB332 canvas scaled 4x (the Inserts page's window) or 8x (full screen). Edit
core/libs/anim/*.cpp or a PNG in assets/sprites and save: it rebuilds and carries on with the new
code (build errors show at the bottom; the last good build keeps running).

  python3 tools/animsim/animsim.py

The effects and their parameters are read from core/libs/Audio/fx/insertFx.cpp. Hold the PUNCH
button (or the space bar) to trigger the effect as a punch-in; Level stands in for the music.

macOS's own Python has Tk 8.5, which may draw controls blank. If it does, use Homebrew's:
  brew install python-tk@3.14 && python3.14 -m pip install --break-system-packages pillow
  python3.14 tools/animsim/animsim.py
"""

import os

os.environ.setdefault('TK_SILENCE_DEPRECATION', '1')  # macOS's own Tk 8.5 warns on every start

import ctypes
import math
import random
import re
import subprocess
import sys
import tempfile
import time
import tkinter as tk
from tkinter import ttk

from PIL import Image, ImageTk

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
ANIM = os.path.join(ROOT, 'core', 'libs', 'anim')
SPRITES = os.path.join(ROOT, 'assets', 'sprites')
INSERTFX = os.path.join(ROOT, 'core', 'libs', 'Audio', 'fx', 'insertFx.cpp')
BRIDGE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'bridge.cpp')
FPS = 25


# ------------------------------------------------------------------------------------------------
# Effects and parameters, as insertFx.cpp describes them

def read_effects():
    src = open(INSERTFX).read()
    block = src[src.index('const Desc kDescs'):]
    block = block[:block.index('\n};')]
    effects = []
    for m in re.finditer(r'\{\s*"([^"]+)",\s*"([^"]+)",\s*(kFamily\w+),\s*\w+,\s*\{(.*?)\}\s*\}', block, re.S):
        name, abbr, family, body = m.groups()
        params = []
        for pm in re.finditer(r'\b(pctMax|pct|num|list|hz|lfoRate)\(([^)]*)\)', body):
            kind, args = pm.groups()
            a = [x.strip() for x in args.split(',')]
            label = a[0].strip('"')
            if kind in ('pct', 'hz', 'lfoRate'):  # hz: 20 Hz-20 kHz, lfoRate: 0.05-20 Hz, both 0..127
                lo, hi, d = 0, 127, int(a[1])
            elif kind == 'num':
                lo, hi, d = int(a[1]), int(a[2]), int(a[3])
            elif kind == 'pctMax':  # a percentage past 100%: 0..hi
                lo, hi, d = 0, int(a[1]), int(a[2])
            else:
                lo, hi, d = 0, int(a[1]), int(a[2])
            params.append({'label': label, 'kind': kind, 'lo': lo, 'hi': hi, 'default': d})
        effects.append({'name': name, 'abbr': abbr, 'family': family, 'params': params})
    return effects


# ------------------------------------------------------------------------------------------------
# Building the animation code

def sources():
    files = [os.path.join(ANIM, f) for f in os.listdir(ANIM) if f.endswith(('.cpp', '.h'))]
    files += [BRIDGE]
    if os.path.isdir(SPRITES):
        files += [os.path.join(SPRITES, f) for f in os.listdir(SPRITES) if f.endswith('.png')]
    return files


def stamp():
    return max(os.path.getmtime(f) for f in sources())


class Lib:
    def __init__(self):
        self.tmp = tempfile.mkdtemp(prefix='animsim')
        self.lib = None
        self.builds = 0

    def build(self):
        """Returns None on success, else the error text."""
        pngs_newer = os.path.isdir(SPRITES) and any(
            os.path.getmtime(os.path.join(SPRITES, f)) > os.path.getmtime(os.path.join(ANIM, 'sprites.h'))
            for f in os.listdir(SPRITES) if f.endswith('.png'))
        if pngs_newer:
            r = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'png_to_sprite.py'), SPRITES,
                                os.path.join(ANIM, 'sprites.h')], capture_output=True, text=True)
            if r.returncode:
                return r.stderr or r.stdout
        self.builds += 1
        out = os.path.join(self.tmp, 'anim%d.dylib' % self.builds)
        cpp = [os.path.join(ANIM, f) for f in os.listdir(ANIM) if f.endswith('.cpp')] + [BRIDGE]
        cmd = ['c++', '-std=gnu++17', '-O2', '-Wall', '-shared', '-fPIC', '-I' + ANIM, '-o', out] + cpp
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            return r.stderr
        lib = ctypes.CDLL(out)
        lib.anim_frame.argtypes = [ctypes.c_int, ctypes.c_float, ctypes.c_float, ctypes.c_int, ctypes.c_int,
                                   ctypes.c_float, ctypes.c_float, ctypes.c_float,
                                   ctypes.POINTER(ctypes.c_float), ctypes.c_int, ctypes.c_char_p,
                                   ctypes.POINTER(ctypes.c_ubyte)]
        lib.anim_reset.argtypes = []
        self.lib = lib
        self.w, self.h = lib.anim_w(), lib.anim_h()
        return None


def rgb332_to_rgb(data):
    # as the FT812 widens RGB332
    out = bytearray(len(data) * 3)
    for i, v in enumerate(data):
        out[i * 3] = ((v >> 5) & 7) * 255 // 7
        out[i * 3 + 1] = ((v >> 2) & 7) * 255 // 7
        out[i * 3 + 2] = (v & 3) * 255 // 3
    return bytes(out)


# ------------------------------------------------------------------------------------------------
# The window

class App:
    def __init__(self, root):
        self.root = root
        root.title('CE-CC animation simulator')
        root.configure(bg='#202020')
        self.effects = read_effects()
        self.lib = Lib()
        self.t0 = time.time()
        self.held = False
        self.press_t = self.release_t = 0.0
        self.recording = None
        self.level_phase = 0.0
        self.level_env = 0.0

        left = ttk.Frame(root, padding=6)
        left.grid(row=0, column=0, sticky='ns')
        right = ttk.Frame(root, padding=6)
        right.grid(row=0, column=1, sticky='nsew')

        ttk.Label(left, text='Effect').pack(anchor='w')
        self.effect = tk.StringVar()
        names = ['%d  %s' % (i, e['name']) for i, e in enumerate(self.effects)]
        self.effect_box = ttk.Combobox(left, values=names, textvariable=self.effect, state='readonly', width=22)
        self.effect_box.pack(anchor='w')
        self.effect_box.bind('<<ComboboxSelected>>', lambda e: self.pick_effect())

        self.punch = tk.BooleanVar(value=True)
        ttk.Checkbutton(left, text='Punch-in slot', variable=self.punch).pack(anchor='w', pady=(6, 0))
        self.big = tk.BooleanVar(value=False)
        ttk.Checkbutton(left, text='Full screen (8x)', variable=self.big, command=self.resize).pack(anchor='w')
        self.latch = tk.BooleanVar(value=False)
        ttk.Checkbutton(left, text='Latch PUNCH', variable=self.latch).pack(anchor='w')

        self.punch_btn = tk.Button(left, text='PUNCH (space)', width=18, height=2)
        self.punch_btn.pack(anchor='w', pady=6)
        self.punch_btn.bind('<ButtonPress-1>', lambda e: self.press(True))
        self.punch_btn.bind('<ButtonRelease-1>', lambda e: self.press(False))
        root.bind('<KeyPress-space>', lambda e: self.press(True))
        root.bind('<KeyRelease-space>', lambda e: self.press(False))

        self.use_macro = tk.BooleanVar(value=True)
        ttk.Checkbutton(left, text='Macro', variable=self.use_macro).pack(anchor='w')
        self.macro = tk.DoubleVar(value=1.0)
        ttk.Scale(left, from_=0, to=1, variable=self.macro, length=180).pack(anchor='w')
        ttk.Label(left, text='Level').pack(anchor='w', pady=(6, 0))
        self.level = tk.DoubleVar(value=0.5)
        ttk.Scale(left, from_=0, to=1, variable=self.level, length=180).pack(anchor='w')
        self.beat = tk.BooleanVar(value=True)
        ttk.Checkbutton(left, text='Level follows a beat', variable=self.beat).pack(anchor='w')

        ttk.Label(left, text='Parameters').pack(anchor='w', pady=(8, 0))
        self.param_frame = ttk.Frame(left)
        self.param_frame.pack(anchor='w')
        self.params = []

        ttk.Button(left, text='Record 4 s GIF', command=self.record).pack(anchor='w', pady=(10, 0))
        ttk.Button(left, text='Reset state', command=lambda: self.lib.lib and self.lib.lib.anim_reset()).pack(anchor='w')

        self.view = tk.Label(right, bg='black')
        self.view.pack()
        self.status = tk.Label(root, text='', anchor='w', justify='left', fg='#e0e0e0', bg='#202020',
                               font=('Menlo', 11))
        self.status.grid(row=1, column=0, columnspan=2, sticky='we')

        self.effect_box.current(min(23, len(names) - 1))  # Asplode
        self.pick_effect()
        self.rebuild()
        self.stamp = stamp()
        self.resize()
        self.tick()

    def press(self, down):
        now = time.time() - self.t0
        if self.latch.get():
            if not down:
                return
            down = not self.held
        if down and not self.held:
            self.held, self.press_t = True, now
            self.punch_btn.configure(relief='sunken', bg='#c04040')
        elif not down and self.held:
            self.held, self.release_t = False, now
            self.punch_btn.configure(relief='raised', bg='SystemButtonFace')

    def pick_effect(self):
        for child in self.param_frame.winfo_children():
            child.destroy()
        self.params = []
        e = self.effects[self.effect_box.current()]
        for p in e['params']:
            row = ttk.Frame(self.param_frame)
            row.pack(anchor='w')
            ttk.Label(row, text=p['label'], width=9).pack(side='left')
            var = tk.DoubleVar(value=p['default'])
            val = ttk.Label(row, width=5)
            scale = ttk.Scale(row, from_=p['lo'], to=p['hi'], variable=var, length=120)
            scale.pack(side='left')
            val.pack(side='left')
            self.params.append((p, var, val))

    def rebuild(self):
        err = self.lib.build()
        if err:
            lines = [l for l in err.splitlines() if 'error' in l][:6] or err.splitlines()[:6]
            self.status.configure(text='BUILD FAILED (still running the last good build):\n' + '\n'.join(lines),
                                  fg='#ff8080')
        else:
            self.status.configure(text='built #%d  %s' % (self.lib.builds, time.strftime('%H:%M:%S')), fg='#80ff80')

    def resize(self):
        self.scale = 8 if self.big.get() else 4

    def record(self):
        self.recording = []

    def current_level(self, now):
        base = self.level.get()
        if not self.beat.get():
            return base
        beat = now * 2.0  # 120 bpm
        if int(beat) != int(self.level_phase):
            self.level_env = 1.0 if int(beat) % 2 == 0 else 0.6
        self.level_phase = beat
        self.level_env *= 0.85
        return max(0.0, min(1.0, base * (0.4 + 0.8 * self.level_env) + random.random() * 0.05))

    def tick(self):
        self.root.after(1000 // FPS, self.tick)
        try:
            s = stamp()
        except FileNotFoundError:
            s = self.stamp
        if s != self.stamp:
            self.stamp = s
            self.rebuild()
        if not self.lib.lib:
            return
        now = time.time() - self.t0
        e = self.effects[self.effect_box.current()]
        values = [0.0] * 16
        for i, (p, var, val) in enumerate(self.params[:16]):
            v = round(var.get())
            val.configure(text=str(v))
            values[i] = (v - p['lo']) / (p['hi'] - p['lo']) if p['hi'] > p['lo'] else 0.0
        punch = self.punch.get()
        held = self.held if punch else True
        since = now - (self.press_t if self.held else self.release_t)
        if punch:
            amount = 1.0 if self.held else max(0.0, 1.0 - (now - self.release_t) / 0.2)
        else:
            amount = 1.0
        macro = self.macro.get() if self.use_macro.get() else -1.0
        arr = (ctypes.c_float * 16)(*values)
        out = (ctypes.c_ubyte * (self.lib.w * self.lib.h))()
        self.lib.lib.anim_frame(self.effect_box.current(), now, since, int(held), int(punch), amount, macro,
                                self.current_level(now), arr, int(self.big.get()), e['name'].encode(), out)
        img = Image.frombytes('RGB', (self.lib.w, self.lib.h), rgb332_to_rgb(bytes(out)))
        big = img.resize((self.lib.w * self.scale, self.lib.h * self.scale), Image.NEAREST)
        self.photo = ImageTk.PhotoImage(big)
        self.view.configure(image=self.photo)
        if self.recording is not None:
            self.recording.append(img.resize((self.lib.w * 4, self.lib.h * 4), Image.NEAREST))
            if len(self.recording) >= 4 * FPS:
                path = os.path.join(ROOT, 'build', 'anim_%s_%s.gif' % (
                    re.sub(r'\W+', '', e['name']).lower(), time.strftime('%H%M%S')))
                os.makedirs(os.path.dirname(path), exist_ok=True)
                self.recording[0].save(path, save_all=True, append_images=self.recording[1:],
                                       duration=1000 // FPS, loop=0)
                self.status.configure(text='saved ' + path, fg='#80c0ff')
                self.recording = None


def main():
    if '--frames' in sys.argv:
        # headless: render every effect's first seconds into build/anim_check/*.png (a quick check)
        lib = Lib()
        err = lib.build()
        if err:
            print(err)
            sys.exit(1)
        effects = read_effects()
        outdir = os.path.join(ROOT, 'build', 'anim_check')
        os.makedirs(outdir, exist_ok=True)
        for idx, e in enumerate(effects):
            lib.lib.anim_reset()
            values = [0.0] * 16
            for i, p in enumerate(e['params'][:16]):
                values[i] = (p['default'] - p['lo']) / (p['hi'] - p['lo']) if p['hi'] > p['lo'] else 0.0
            arr = (ctypes.c_float * 16)(*values)
            out = (ctypes.c_ubyte * (lib.w * lib.h))()
            frames = []
            for f in range(3 * FPS):
                t = f / FPS
                held = 0.5 <= t < 2.5
                since = t - 0.5 if held else (t - 2.5 if t >= 2.5 else t)
                lib.lib.anim_frame(idx, t, since, int(held), 1, 1.0 if held else 0.0, 1.0,
                                   0.5 + 0.4 * math.sin(t * 12), arr, 1, e['name'].encode(), out)
                frames.append(Image.frombytes('RGB', (lib.w, lib.h), rgb332_to_rgb(bytes(out))))
            sheet = Image.new('RGB', (lib.w * 3, lib.h))
            for k, f in enumerate((10, 30, 60)):
                sheet.paste(frames[f], (k * lib.w, 0))
            sheet.resize((lib.w * 12, lib.h * 4), Image.NEAREST).save(
                os.path.join(outdir, '%02d_%s.png' % (idx, re.sub(r'\W+', '', e['name']).lower())))
        print('wrote', outdir)
        return
    root = tk.Tk()
    App(root)
    root.mainloop()


if __name__ == '__main__':
    main()
