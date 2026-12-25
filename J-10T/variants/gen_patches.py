#!/usr/bin/env python3
"""Generates the J-T extra patches: 24 Sprocket "Mini" patches and 32 Pluto "JT" patches.
Writes plugins/J-10T/src/engines/{sprocket,pluto}/presets_extra.inc (included after presets.inc).
Volumes come from vols.json (written by calibrate step); default -12 dB until calibrated."""
import json, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, '..', 'src', 'engines')
VOLS = os.path.join(HERE, 'vols.json')

def fmt(v):
    s = repr(float(v)); return s + 'f'

# ---------------------------------------------------------------- Sprocket
# osc tuple: (range 0..4 = 32',16',8',4',2'; wave 0 tri,1 saw,2 square,3 wide,4 narrow; tune ct; level %)
def sp(name, o1, o2, o3=(2, 1, 0, 0), mode=0, glide=0, legato=1, prio=0, noise=0, drive=0, vel=35,
       cut=1500, emph=25, cont=50, key=33, f=(5, 350, 25, 250), a=(3, 300, 80, 150),
       lfo=(0, 5, 0, 0), wheel=(0.5, 0), fvel=25, bend=2, ch=None, ncol=0, ph=None):
    p = [('kMode', mode), ('kGlide', glide), ('kLegato', legato), ('kMonoPrio', prio), ('kBendRange', bend)]
    for i, (r, w, t, l) in enumerate((o1, o2, o3), 1):
        p += [(f'kOsc{i}Range', r), (f'kOsc{i}Wave', w), (f'kOsc{i}Tune', t), (f'kOsc{i}Level', l)]
    p += [('kNoise', noise), ('kDrive', drive), ('kVelSens', vel), ('kCutoff', cut), ('kEmphasis', emph),
          ('kContour', cont), ('kKeyTrack', key), ('kFAttack', f[0]), ('kFDecay', f[1]), ('kFSustain', f[2]),
          ('kFRelease', f[3]), ('kAAttack', a[0]), ('kADecay', a[1]), ('kASustain', a[2]), ('kARelease', a[3]),
          ('kLfoShape', lfo[0]), ('kLfoRate', lfo[1]), ('kLfoPitch', lfo[2]), ('kLfoFilter', lfo[3]),
          ('kWheelPitch', wheel[0]), ('kWheelFilter', wheel[1]), ('kFilterVel', fvel), ('kNoiseColor', ncol)]
    if ch:  # (speed, depth, spread, intensity, mix)
        p += [('kChOn', 1), ('kChSpeed', ch[0]), ('kChDepth', ch[1]), ('kChSpread', ch[2]), ('kChIntensity', ch[3]), ('kChMix', ch[4])]
    if ph:  # (rate, depth, center, feedback, stages idx, mix)
        p += [('kPhOn', 1), ('kPhRate', ph[0]), ('kPhDepth', ph[1]), ('kPhCenter', ph[2]), ('kPhFeedback', ph[3]), ('kPhStages', ph[4]), ('kPhMix', ph[5])]
    return name, p, ('poly' if mode == 1 else 'mono')

SP = [
 # ---- classic
 sp('Mini 01 Classic Bass', (1,1,0,100), (1,2,0,80), (0,1,0,60), cut=330, emph=32, cont=62, key=40, f=(2,320,20,160), a=(2,350,85,110), vel=45),
 sp('Mini 02 Pedal Bass', (0,2,0,100), (0,1,-4,70), (1,1,5,40), cut=240, emph=28, cont=48, key=30, f=(3,420,35,200), a=(3,600,90,180)),
 sp('Mini 03 Rubber Pluck Bass', (1,1,0,100), (1,1,-6,85), cut=260, emph=48, cont=78, key=45, f=(1,170,0,90), a=(1,260,30,90), vel=55),
 sp('Mini 04 Porta Lead', (2,1,0,100), (2,1,7,90), (1,1,-7,60), glide=0.8, cut=2400, emph=30, cont=45, key=60, f=(8,500,60,250), a=(4,300,88,200), lfo=(0,5.2,0.12,0), wheel=(1.5,0)),
 sp('Mini 05 Singing Square Lead', (2,2,0,100), (2,1,5,60), (3,2,-5,40), glide=0.6, cut=1900, emph=38, cont=40, key=66, f=(12,600,55,250), a=(6,300,90,220), lfo=(0,5.8,0.2,0), wheel=(2,0)),
 sp('Mini 06 Octave Stack Lead', (2,1,0,100), (3,1,2,75), (1,2,0,60), cut=3200, emph=22, cont=35, key=60, f=(4,420,70,220), a=(3,300,90,200)),
 sp('Mini 07 Whistle Lead', (3,0,0,100), (3,2,3,25), cut=4200, emph=10, cont=15, key=80, f=(20,400,80,200), a=(25,300,95,260), lfo=(0,5.5,0.25,0), wheel=(2,0), vel=25),
 sp('Mini 08 Funky Pulse Clav', (2,4,0,100), (2,2,12,50), cut=900, emph=34, cont=70, key=70, f=(1,140,0,70), a=(1,200,25,70), vel=60),
 sp('Mini 09 Mini Brass', (2,1,0,100), (2,1,6,90), (1,1,-6,70), cut=1100, emph=18, cont=58, key=50, f=(60,380,65,200), a=(30,300,90,180), vel=50),
 sp('Mini 10 Poly Strings', (2,1,0,100), (2,1,11,80), (3,1,-11,50), mode=1, cut=2200, emph=12, cont=22, key=70, f=(280,900,70,600), a=(260,500,88,700), ch=(0.6,40,85,40,45)),
 sp('Mini 11 Wow Funk Bass', (1,1,0,100), (1,2,3,70), cut=300, emph=62, cont=85, key=45, f=(5,260,8,120), a=(2,300,80,100), vel=60, fvel=45),
 sp('Mini 12 Space Blip', (3,2,0,100), (3,1,7,70), cut=1600, emph=55, cont=75, key=60, f=(1,180,0,100), a=(1,230,20,100), lfo=(3,6.5,0,25), glide=0.4),
 # ---- modern
 sp('Mini 13 Reese Bass', (1,1,-22,100), (1,1,0,100), (1,1,22,100), cut=620, emph=28, cont=20, key=25, f=(10,500,60,300), a=(5,300,92,160), lfo=(0,0.4,0,22), drive=20),
 sp('Mini 14 Sub Pressure', (0,0,0,100), (1,2,0,55), cut=420, emph=15, cont=20, key=20, f=(2,300,60,150), a=(3,300,95,140), drive=35),
 sp('Mini 15 Wobble Eighth', (1,1,0,100), (1,1,5,85), (0,2,0,60), cut=520, emph=44, cont=8, key=28, f=(5,300,60,200), a=(3,300,92,140), lfo=(0,4.2,0,72), drive=18),
 sp('Mini 16 Acid Squelch', (1,1,0,100), (1,1,2,0), cut=360, emph=78, cont=88, key=48, f=(1,200,5,100), a=(1,250,70,90), glide=0.8, legato=1, vel=60, fvel=40, drive=25),
 sp('Mini 17 Supersaw Lead', (2,1,-14,100), (2,1,0,100), (2,1,14,100), glide=0.3, cut=5200, emph=16, cont=30, key=70, f=(3,400,70,200), a=(3,300,90,240), drive=12, ch=(0.5,40,90,35,40)),
 sp('Mini 18 Trance Pluck', (2,1,-9,100), (2,4,9,90), mode=1, cut=1100, emph=36, cont=72, key=65, f=(1,200,10,140), a=(1,280,30,180), vel=50, ch=(0.45,35,80,30,40)),
 sp('Mini 19 Future Stab', (2,1,-12,100), (2,1,12,100), (3,1,0,60), mode=1, cut=1500, emph=28, cont=68, key=55, f=(1,260,18,200), a=(2,300,60,260), drive=22, ch=(0.55,45,90,40,50)),
 sp('Mini 20 Rave Lead', (2,1,-16,100), (2,2,16,90), (1,1,0,70), glide=0.5, cut=3000, emph=40, cont=42, key=60, f=(3,350,55,200), a=(3,300,90,200), drive=30, lfo=(0,5,0.1,0)),
 sp('Mini 21 Wide Pad', (2,1,-13,100), (2,1,13,100), (3,1,0,50), mode=1, cut=1700, emph=14, cont=30, key=60, f=(500,1200,65,900), a=(450,500,88,1100), ch=(0.35,55,100,45,55)),
 sp('Mini 22 Bright Arp Pluck', (2,2,0,100), (3,1,7,70), mode=1, cut=1300, emph=30, cont=70, key=75, f=(1,170,0,100), a=(1,220,0,110), vel=55, ph=(0.35,45,1400,25,1,25)),
 sp('Mini 23 Glass Lead', (3,0,0,100), (2,0,12,80), (4,0,-7,35), glide=0.2, cut=6500, emph=8, cont=15, key=75, f=(4,300,70,200), a=(3,300,88,300), lfo=(0,5.2,0.15,0), ch=(0.5,40,90,30,35)),
 sp('Mini 24 Growl Lead', (2,1,-8,100), (1,2,0,90), (2,1,8,80), glide=0.4, cut=1300, emph=52, cont=55, key=55, f=(3,300,50,200), a=(3,300,90,180), drive=60, lfo=(0,6,0,28)),
]

# ---------------------------------------------------------------- Pluto
# range 0..4 = 32',16',8',4',2'; wave 0 tri,1 saw,2 pulse,3 square; mode 0 poly,1 dual,2 unison,3 solo
def pl(name, o1=(2,1,50), o2=(2,1,50), tune=0, sync=0, xmod=0, lv=(100,80), noise=0, ep=(0,0), mode=0, detune=12, spread=60,
       porta=0, legato=1, hpf=20, cut=3000, reso=20, slope=1, envamt=40, key=50, vel=40,
       f=(5,400,30,300), a=(3,300,80,250), lfo=(0,5,0,0,0,0,0), wheel=(0.5,0), ch=None, ph=None, bend=2):
    p = [('kMode', mode), ('kPorta', porta), ('kLegato', legato), ('kDetune', detune), ('kSpread', spread), ('kBendRange', bend),
         ('kO1Range', o1[0]), ('kO1Wave', o1[1]), ('kO1PW', o1[2]), ('kO2Range', o2[0]), ('kO2Wave', o2[1]), ('kO2PW', o2[2]),
         ('kO2Tune', tune), ('kSync', sync), ('kXMod', xmod), ('kO1Level', lv[0]), ('kO2Level', lv[1]), ('kNoise', noise),
         ('kEnvPitch', ep[0]), ('kEnvDest', ep[1]), ('kHpf', hpf), ('kCutoff', cut), ('kReso', reso), ('kSlope', slope),
         ('kEnvAmt', envamt), ('kKeyFollow', key), ('kVelSens', vel),
         ('kFAttack', f[0]), ('kFDecay', f[1]), ('kFSustain', f[2]), ('kFRelease', f[3]),
         ('kAAttack', a[0]), ('kADecay', a[1]), ('kASustain', a[2]), ('kARelease', a[3]),
         ('kLfoShape', lfo[0]), ('kLfoRate', lfo[1]), ('kLfoDelay', lfo[2]), ('kLfoPitch', lfo[3]), ('kLfoPW', lfo[4]),
         ('kLfoFilter', lfo[5]), ('kLfoAmp', lfo[6]), ('kWheelPitch', wheel[0]), ('kWheelFilter', wheel[1])]
    if ph: p += [('kPhOn', 1), ('kPhRate', ph[0]), ('kPhDepth', ph[1]), ('kPhCenter', ph[2]), ('kPhFeedback', ph[3]), ('kPhStages', ph[4]), ('kPhMix', ph[5])]
    if ch: p += [('kChOn', 1), ('kChSpeed', ch[0]), ('kChDepth', ch[1]), ('kChSpread', ch[2]), ('kChIntensity', ch[3]), ('kChMix', ch[4])]
    return name, p, ('poly' if mode in (0, 1) else 'mono')

CH = (0.5, 50, 90, 40, 55)
PL = [
 # ---- classic
 pl('JT 01 Brass Swell', (2,1,50), (2,1,50), tune=8, cut=900, reso=14, envamt=55, f=(160,600,55,300), a=(90,300,90,260), vel=55, ch=CH),
 pl('JT 02 String Ensemble', (2,1,50), (2,1,50), tune=9, cut=2600, reso=8, envamt=18, key=70, f=(300,900,70,700), a=(260,400,88,800), ch=(0.45,55,95,45,60), spread=90),
 pl('JT 03 PWM Strings', (2,2,50), (2,2,50), tune=-8, lv=(100,90), cut=2400, reso=6, envamt=15, key=60, f=(200,800,80,600), a=(220,300,90,700), lfo=(0,0.7,0,0,45,0,0), ch=CH, spread=90),
 pl('JT 04 Warm Poly Pad', (2,1,50), (3,0,50), tune=6, cut=1400, reso=12, envamt=22, key=70, f=(600,1200,65,1000), a=(500,500,85,1300), ch=CH),
 pl('JT 05 Sync Lead Solo', (2,1,50), (3,1,50), sync=1, lv=(25,100), ep=(7,1), mode=3, porta=1, cut=5200, reso=22, envamt=35, f=(3,650,35,250), a=(2,300,88,200), vel=50, lfo=(0,5.5,300,0.1,0,0,0), ch=CH),
 pl('JT 06 Cross Mod Bell', (2,0,50), (3,0,50), xmod=45, lv=(100,60), cut=7000, reso=10, envamt=25, key=90, f=(1,500,10,400), a=(1,1200,0,900), vel=60, ch=(0.4,45,85,35,45)),
 pl('JT 07 Eighties Poly Stab', (2,1,50), (2,2,38), tune=7, cut=1500, reso=18, envamt=60, f=(1,300,12,200), a=(1,350,45,260), vel=60, ch=CH),
 pl('JT 08 Octave Mono Bass', (1,1,50), (1,3,50), mode=3, cut=420, reso=18, envamt=55, key=40, f=(2,320,18,150), a=(2,280,85,100), vel=50),
 pl('JT 09 Hollow Choir', (2,0,50), (3,2,28), tune=5, hpf=180, cut=1700, reso=16, envamt=15, f=(250,700,70,500), a=(220,300,90,650), lfo=(0,5,500,0.05,0,0,0), ch=CH, spread=85),
 pl('JT 10 Glass Pluck', (3,1,50), (3,0,50), tune=10, cut=2600, reso=22, envamt=62, key=85, f=(1,260,0,160), a=(1,500,0,300), vel=55, ch=(0.4,45,80,30,45)),
 pl('JT 11 Soft Flute Lead', (2,0,50), (3,0,50), mode=3, porta=1, noise=4, cut=2400, reso=5, envamt=20, f=(5,400,50,250), a=(45,300,90,160), lfo=(0,5,700,0.12,0,0,0), vel=35),
 pl('JT 12 Analog Clav', (2,2,28), (2,1,50), tune=2, hpf=140, cut=1700, reso=24, envamt=55, key=75, f=(1,200,8,110), a=(1,260,25,90), vel=70),
 pl('JT 13 Unison Mono Lead', (2,1,50), (2,1,50), tune=6, mode=2, detune=22, porta=0.8, legato=1, cut=3600, reso=20, envamt=38, f=(3,450,60,220), a=(3,300,90,220), lfo=(0,5.2,350,0.1,0,0,0), ch=CH),
 pl('JT 14 Dual Layer Pad', (2,1,50), (2,2,45), tune=10, mode=1, detune=16, cut=1600, reso=10, envamt=25, key=65, f=(500,1000,65,900), a=(420,400,88,1100), ch=CH, spread=95),
 pl('JT 15 Funk Brass Stab', (2,1,50), (2,1,50), tune=9, cut=1000, reso=14, envamt=65, f=(6,260,25,150), a=(4,250,70,140), vel=65, ch=CH),
 pl('JT 16 Sweep Phase Pad', (2,1,50), (2,1,50), tune=-7, cut=1100, reso=26, envamt=45, f=(900,1600,60,1100), a=(600,400,85,1200), ph=(0.25,70,900,45,3,45), ch=CH),
 # ---- modern
 pl('JT 17 Supersaw Chords', (2,1,50), (2,1,50), tune=18, mode=1, detune=30, spread=100, cut=4800, reso=8, envamt=30, key=70, f=(3,500,70,300), a=(4,300,88,420), ch=(0.45,50,100,35,45)),
 pl('JT 18 Future Pad', (2,1,50), (2,1,50), tune=14, mode=1, detune=28, spread=100, hpf=120, cut=2200, reso=14, envamt=35, key=60, f=(900,1800,60,1400), a=(800,500,88,1800), ch=(0.35,60,100,45,60), ph=(0.12,60,1200,35,2,25)),
 pl('JT 19 Pluck Arp Stab', (2,2,30), (2,1,50), tune=7, cut=1300, reso=30, envamt=72, key=80, f=(1,180,0,120), a=(1,260,0,140), vel=60, ch=(0.5,40,90,30,40)),
 pl('JT 20 Wide Unison Lead', (2,1,50), (2,1,50), tune=12, mode=2, detune=34, spread=100, porta=0.5, cut=4400, reso=14, envamt=32, key=65, f=(3,420,65,200), a=(3,300,90,260), lfo=(0,5,400,0.08,0,0,0), ch=(0.4,45,95,35,40)),
 pl('JT 21 Deep Sub Bass', (0,0,50), (1,3,50), lv=(100,55), mode=3, cut=330, reso=8, envamt=22, key=20, f=(2,320,50,150), a=(3,300,95,130)),
 pl('JT 22 Reese Growl Bass', (1,1,50), (1,1,50), tune=34, mode=3, cut=640, reso=22, envamt=15, key=25, f=(8,500,60,300), a=(4,300,92,150), lfo=(0,0.35,0,0,0,26,0)),
 pl('JT 23 Wobble Bass Eighth', (1,1,50), (1,2,50), tune=6, mode=3, cut=520, reso=40, envamt=8, key=28, f=(5,300,60,200), a=(3,300,92,140), lfo=(0,4.2,0,0,0,74,0)),
 pl('JT 24 Noise Riser', (2,1,50), (2,1,50), tune=20, noise=60, hpf=250, cut=900, reso=40, envamt=95, f=(3500,2000,100,900), a=(2800,400,90,900), lfo=(3,2,0,0,0,10,0), spread=100, ch=CH),
 pl('JT 25 Metallic Pluck', (2,0,50), (3,1,50), sync=1, xmod=30, lv=(60,100), ep=(5,1), cut=4800, reso=28, envamt=45, key=70, f=(1,220,0,160), a=(1,420,0,260), vel=60, ch=(0.5,40,85,30,40)),
 pl('JT 26 Vapor Pad', (3,1,50), (2,3,50), tune=11, mode=1, detune=24, spread=100, cut=1900, reso=10, envamt=20, f=(700,1400,70,1200), a=(650,500,86,1700), lfo=(0,0.3,0,0.06,0,0,0), ph=(0.18,65,1000,40,3,35), ch=(0.35,60,100,45,55)),
 pl('JT 27 Pulse Arp Bass', (1,2,40), (1,2,60), tune=5, mode=3, cut=680, reso=26, envamt=62, key=40, f=(1,190,5,100), a=(1,230,20,90), vel=60, lfo=(0,3,0,0,50,0,0)),
 pl('JT 28 Hybrid Keys', (2,0,50), (2,3,50), tune=3, lv=(100,50), cut=2500, reso=12, envamt=45, key=70, f=(1,420,15,260), a=(1,600,25,420), vel=65, ch=(0.5,40,90,30,40)),
 pl('JT 29 Airy Choir Pad', (3,0,50), (3,2,30), tune=8, mode=1, detune=14, noise=6, hpf=300, cut=3000, reso=14, envamt=18, f=(700,1200,75,1000), a=(650,400,90,1500), lfo=(0,4.8,900,0.05,0,0,0), ch=(0.4,55,100,45,60)),
 pl('JT 30 Acid Lead', (2,1,50), (2,1,50), tune=4, mode=3, porta=0.8, lv=(100,0), cut=560, reso=72, envamt=85, key=45, f=(1,220,6,100), a=(1,260,70,90), vel=60),
 pl('JT 31 Cinematic Drone', (0,1,50), (1,1,50), tune=22, mode=2, detune=18, spread=100, cut=700, reso=26, envamt=30, key=30, f=(2600,2500,80,2400), a=(2200,500,95,2800), lfo=(0,0.18,0,0,0,18,0), ch=(0.3,60,100,45,60)),
 pl('JT 32 Glitter Pluck', (4,1,50), (4,2,35), tune=9, cut=5200, reso=22, envamt=55, key=100, f=(1,150,0,100), a=(1,240,0,160), vel=55, ch=(0.55,40,95,30,40)),
]

from prism_patches import PR

def emit(lst, path, vols, tag):
    out = ['// generated by variants/gen_patches.py; do not edit by hand']
    for name, p, kind in lst:
        v = vols.get(tag + name, -12.0)
        items = [('kVolume', v)] + p
        out.append('        program("%s", {%s});' % (name, ', '.join('{%s, %s}' % (k, fmt(x)) for k, x in items)))
    open(path, 'w').write('\n'.join(out) + '\n')

if __name__ == '__main__':
    vols = json.load(open(VOLS)) if os.path.exists(VOLS) else {}
    emit(SP, os.path.join(SRC, 'sprocket', 'presets_extra.inc'), vols, 'S:')
    emit(PL, os.path.join(SRC, 'pluto', 'presets_extra.inc'), vols, 'P:')
    emit(PR, os.path.join(SRC, 'prism', 'presets.inc'), vols, 'R:')
    json.dump({'sprocket': [(n, k) for n, _, k in SP], 'pluto': [(n, k) for n, _, k in PL], 'prism': [(n, k) for n, _, k in PR]}, open('/tmp/patchkinds.json', 'w'))
    print(len(SP), len(PL), len(PR))
