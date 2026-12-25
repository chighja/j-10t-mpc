# Prism patch definitions (imported by gen_patches.py)
TB = dict(Analog=0, Shapes=1, PWM=2, Vowel=3, Organ=4, Bell=5, Tilt=6, Hollow=7, FM=8, Choir=9, Glitch=10, Sub=11, Comb=12, Pluck=13, Tine=14, Sync=15)
MU = dict(Off=0, FM=1, Sync=2, Ring=3, Warp=4, Fold=5)
SRC = dict(LFO1=1, LFO2=2, LFO3=3, Env=4, Vel=5, Key=6, Wheel=7, Rand=8)
DST = dict(O1Pos=1, O2Pos=2, O3Pos=3, O1Pit=4, O2Pit=5, O3Pit=6, Pit=7, M1=8, M2=9, F1=10, F2=11, Res=12, O1Lv=13, O2Lv=14, O3Lv=15, Amp=16, Noise=17)
FT = dict(LP12=0, LP24=1, HP=2, BP=3, Notch=4)
def pr(name, o1=('Analog', 0, 0, 0, 100), uni=(1, 14), o2=None, o3=None, noise=0, m1=('Off', 0), m2=('Off', 0),
       f1=('LP24', 4000, 15, 0, 40, 30), f2=None, route=0, vel=40, a=(3, 300, 80, 200), f=(5, 400, 30, 300), m=(5, 400, 30, 300),
       l1=('sin', 5, 0, 0, 0), l2=('tri', 1), l3=('s&h', 4), wheel=(0, 0), mx=(), mono=False, glide=0, legato=1, bend=2, ch=None, ph=None):
    shp = {'sin': 0, 'tri': 1, 'saw': 2, 'sqr': 3, 's&h': 4}
    p = [('kMode', 1 if mono else 0), ('kGlide', glide), ('kLegato', legato), ('kBendRange', bend)]
    def osc(n, o):
        if o is None: return [('kO%dLevel' % n, 0)]
        t, pos, semi, fine, lv = o
        return [('kO%dTable' % n, TB[t]), ('kO%dPos' % n, pos), ('kO%dSemi' % n, semi), ('kO%dFine' % n, fine), ('kO%dLevel' % n, lv)]
    p += osc(1, o1) + osc(2, o2) + osc(3, o3)
    p += [('kO1Uni', uni[0]), ('kO1UniDet', uni[1]), ('kNoise', noise), ('kM1Mode', MU[m1[0]]), ('kM1Amt', m1[1]), ('kM2Mode', MU[m2[0]]), ('kM2Amt', m2[1])]
    p += [('kF1Type', FT[f1[0]]), ('kF1Cut', f1[1]), ('kF1Res', f1[2]), ('kF1Drive', f1[3]), ('kF1Key', f1[4]), ('kF1Env', f1[5])]
    if f2: p += [('kF2Type', {'LP12': 0, 'HP': 1, 'BP': 2}[f2[0]]), ('kF2Cut', f2[1]), ('kF2Res', f2[2]), ('kF2Key', f2[3]), ('kF2Env', f2[4])]
    p += [('kRoute', route), ('kVelSens', vel)]
    for base, e in (('kA', a), ('kF', f), ('kM', m)):
        p += [(base + 'Attack', e[0]), (base + 'Decay', e[1]), (base + 'Sustain', e[2]), (base + 'Release', e[3])]
    p += [('kL1Shape', shp[l1[0]]), ('kL1Rate', l1[1]), ('kL1Pitch', l1[2]), ('kL1Filter', l1[3]), ('kL1Pos', l1[4]),
          ('kL2Shape', shp[l2[0]]), ('kL2Rate', l2[1]), ('kL3Shape', shp[l3[0]]), ('kL3Rate', l3[1]), ('kWheelPitch', wheel[0]), ('kWheelFilter', wheel[1])]
    for i, (sr, ds, am) in enumerate(mx[:8]):
        p += [('kMx%dSrc' % i, SRC[sr]), ('kMx%dDst' % i, DST[ds]), ('kMx%dAmt' % i, am)]
    if ph: p += [('kPhOn', 1), ('kPhRate', ph[0]), ('kPhDepth', ph[1]), ('kPhCenter', ph[2]), ('kPhFeedback', ph[3]), ('kPhStages', ph[4]), ('kPhMix', ph[5])]
    if ch: p += [('kChOn', 1), ('kChSpeed', ch[0]), ('kChDepth', ch[1]), ('kChSpread', ch[2]), ('kChIntensity', ch[3]), ('kChMix', ch[4])]
    return name, p, ('poly' if not mono else 'mono')

CHP = (0.5, 50, 90, 40, 50)
PR = [
 # ---- Bass
 pr('PR 01 Sub Pressure', ('Sub', 40, 0, 0, 100), o2=('Shapes', 0, -12, 0, 80), f1=('LP24', 500, 10, 0, 30, 25), a=(2, 300, 90, 120), f=(2, 300, 40, 150), mono=True),
 pr('PR 02 Growl Bass', ('Sub', 75, 0, 0, 100), o2=('Analog', 50, -12, 0, 70), m1=('FM', 30), f1=('LP24', 700, 35, 10, 30, 45), l1=('tri', 3, 0, 0, 25), mono=True),
 pr('PR 03 Reese Fat', ('Analog', 0, 0, 0, 100), uni=(3, 25), o2=('Analog', 0, -12, 9, 80), f1=('LP24', 900, 20, 0, 25, 10), l1=('tri', 0.3, 0, 25, 0), mono=True),
 pr('PR 04 FM Bass Hit', ('FM', 25, 0, 0, 100), o2=('Shapes', 0, -12, 0, 60), f1=('LP12', 3000, 10, 0, 20, 10), a=(1, 400, 30, 100), mx=(('Env', 'O1Pos', 60),), m=(1, 200, 0, 100), mono=True),
 pr('PR 05 Acid Line', ('Analog', 0, 0, 0, 100), f1=('LP24', 480, 75, 20, 45, 70), a=(1, 250, 70, 90), f=(1, 220, 5, 90), glide=0.6, mono=True, vel=55),
 pr('PR 06 Wobble Bass', ('Analog', 0, 0, 0, 100), o2=('Analog', 0, -12, 8, 70), f1=('LP24', 450, 40, 10, 25, 5), l1=('tri', 2.8, 0, 70, 0), mono=True),
 pr('PR 07 Sync Bass', ('Analog', 0, 0, 0, 100), o2=('Analog', 0, -5, 0, 0), m1=('Sync', 20), f1=('LP24', 1100, 25, 0, 30, 20), mx=(('Env', 'M1', 70),), m=(1, 350, 10, 100), mono=True),
 pr('PR 08 Pulse Bass', ('PWM', 40, 0, 0, 100), o2=('PWM', 60, -12, 0, 60), f1=('LP24', 700, 20, 0, 35, 35), l1=('tri', 0.8, 0, 0, 60), a=(2, 300, 85, 120), mono=True),
 pr('PR 09 Rubber Bass', ('Pluck', 50, 0, 0, 100), o2=('Shapes', 0, -12, 0, 80), f1=('LP12', 300, 55, 0, 30, 70), f=(1, 200, 5, 100), a=(1, 400, 40, 120), mono=True),
 pr('PR 10 Dirty Fold Bass', ('Analog', 0, 0, 0, 100), o2=('Shapes', 0, -12, 0, 70), m1=('Fold', 55), f1=('LP24', 900, 18, 15, 30, 35), mono=True),
 # ---- Lead
 pr('PR 11 Sync Lead', ('Analog', 0, 0, 0, 100), o2=('Analog', 0, 7, 0, 0), m1=('Sync', 30), f1=('LP24', 6000, 12, 0, 50, 20), mx=(('Env', 'M1', 55),), m=(5, 900, 30, 200), glide=0.4, mono=True, l1=('sin', 5.3, 0.1, 0, 0), wheel=(1.5, 0)),
 pr('PR 12 Supersaw Lead', ('Analog', 0, 0, 0, 100), uni=(3, 28), o2=('Analog', 0, 0, 12, 70), f1=('LP12', 7000, 10, 0, 60, 15), a=(3, 300, 90, 220), mono=True, glide=0.3, ch=CHP, l1=('sin', 5.5, 0.12, 0, 0)),
 pr('PR 13 Vowel Lead', ('Vowel', 0, 0, 0, 100), o2=('Analog', 20, 0, 7, 40), f1=('LP12', 8000, 8, 0, 60, 10), mx=(('LFO2', 'O1Pos', 40),), l2=('tri', 0.4), mono=True, glide=0.3, l1=('sin', 5.5, 0.12, 0, 0)),
 pr('PR 14 Hollow Whistle', ('Hollow', 20, 0, 0, 100), o2=('Shapes', 0, 12, 0, 30), f1=('LP12', 5000, 10, 0, 60, 20), a=(40, 300, 90, 200), l1=('sin', 5, 0.2, 0, 0), wheel=(2, 0), mono=True, glide=0.2),
 pr('PR 15 FM Glass Lead', ('FM', 40, 0, 0, 100), o2=('Bell', 60, 12, 0, 35), f1=('LP12', 9000, 5, 0, 70, 10), a=(2, 400, 80, 300), mx=(('LFO1', 'O1Pos', 25),), l1=('sin', 5.2, 0.1, 0, 0), mono=True, ch=CHP),
 pr('PR 16 PWM Lead', ('PWM', 0, 0, 0, 100), o2=('PWM', 40, 0, 7, 80), f1=('LP12', 5500, 12, 0, 60, 25), l1=('tri', 0.8, 0, 0, 70), mono=True, glide=0.3),
 pr('PR 17 Square Mono Lead', ('Shapes', 75, 0, 0, 100), o2=('Shapes', 75, -12, 0, 60), f1=('LP24', 3000, 14, 0, 55, 35), l1=('sin', 5.5, 0.22, 0, 0), wheel=(1.5, 0), mono=True, glide=0.5),
 pr('PR 18 Ring Bell Lead', ('Shapes', 0, 0, 0, 100), o2=('Shapes', 0, 12, 0, 0), m1=('Ring', 55), f1=('LP12', 8000, 5, 0, 60, 10), mono=True, a=(2, 400, 70, 300)),
 pr('PR 19 Glitch Lead', ('Glitch', 30, 0, 0, 100), o2=('Analog', 0, -12, 0, 40), f1=('LP24', 4500, 20, 10, 55, 25), mx=(('LFO3', 'O1Pos', 50),), l3=('s&h', 9), mono=True, glide=0.2),
 pr('PR 20 Fold Screamer', ('Analog', 0, 0, 0, 100), o2=('Analog', 0, 0, 10, 70), m1=('Fold', 70), f1=('LP12', 5000, 25, 30, 55, 30), mono=True, glide=0.4, wheel=(1.5, 0)),
 # ---- Pad
 pr('PR 21 Warm Analog Pad', ('Analog', 20, 0, 0, 100), uni=(3, 18), o2=('Analog', 20, 0, 9, 80), f1=('LP24', 1800, 10, 0, 50, 25), a=(500, 500, 85, 1200), f=(600, 1200, 60, 1000), ch=CHP),
 pr('PR 22 Glass Pad', ('FM', 30, 0, 0, 100), o2=('Bell', 60, 12, 5, 40), f1=('LP12', 7000, 8, 0, 60, 15), a=(600, 500, 85, 1500), mx=(('LFO2', 'O1Pos', 40),), l2=('tri', 0.25), ch=(0.35, 55, 100, 45, 55)),
 pr('PR 23 Vowel Choir Pad', ('Choir', 20, 0, 0, 100), o2=('Choir', 60, 12, 7, 55), f1=('LP12', 5500, 8, 0, 55, 15), a=(700, 500, 90, 1500), mx=(('LFO2', 'O1Pos', 50),), l2=('tri', 0.2), ch=CHP),
 pr('PR 24 Evolving Pad', ('Glitch', 0, 0, 0, 100), o2=('Tilt', 30, 0, 8, 70), f1=('LP24', 2400, 15, 0, 50, 20), a=(1500, 600, 85, 2000), m=(4000, 2000, 100, 2000), mx=(('Env', 'O1Pos', 70), ('LFO2', 'O2Pos', 40)), l2=('tri', 0.15), ch=(0.3, 60, 100, 45, 60)),
 pr('PR 25 Dark Hollow Pad', ('Hollow', 30, -12, 0, 100), o2=('Tilt', 40, 0, 9, 70), f1=('LP24', 900, 15, 0, 50, 20), a=(900, 500, 88, 1800), f=(1200, 1500, 70, 1500), ch=CHP),
 pr('PR 26 Organ Pad', ('Organ', 100, 0, 0, 100), o2=('Organ', 60, 12, 6, 40), f1=('LP12', 6000, 5, 0, 50, 10), a=(400, 300, 95, 900), ch=(0.6, 50, 90, 40, 55)),
 pr('PR 27 Space Sweep Pad', ('Tilt', 0, 0, 0, 100), o2=('Analog', 0, 0, 14, 60), f1=('LP12', 5000, 15, 0, 50, 10), a=(1000, 500, 85, 2000), mx=(('LFO2', 'O1Pos', 80),), l2=('tri', 0.12), ph=(0.2, 70, 900, 45, 3, 40), ch=CHP),
 pr('PR 28 Airy Pluck Pad', ('Pluck', 30, 0, 0, 100), uni=(3, 20), o2=('Choir', 30, 12, 0, 40), f1=('LP12', 3500, 12, 0, 50, 35), a=(300, 600, 70, 1300), ch=CHP),
 # ---- Keys / bells
 pr('PR 29 Tine Keys', ('Tine', 40, 0, 0, 100), o2=('Shapes', 0, 12, 0, 20), f1=('LP12', 5000, 5, 0, 60, 20), a=(1, 1200, 20, 350), mx=(('Env', 'O1Pos', 35),), m=(1, 500, 0, 200), vel=65, ch=(0.5, 40, 90, 30, 40)),
 pr('PR 30 FM E-Piano', ('FM', 25, 0, 0, 100), o2=('Tine', 30, 12, 0, 25), f1=('LP12', 7000, 5, 0, 60, 10), a=(1, 1500, 15, 300), mx=(('Env', 'O1Pos', 40),), m=(1, 700, 0, 200), vel=70, ch=(0.45, 40, 90, 30, 40)),
 pr('PR 31 Bell Keys', ('Bell', 80, 0, 0, 100), o2=('Bell', 40, 12, 0, 30), f1=('LP12', 9000, 5, 0, 60, 10), a=(1, 2500, 0, 800), vel=60, ch=CHP),
 pr('PR 32 Drawbar Organ', ('Organ', 70, 0, 0, 100), o2=('Organ', 40, 12, 0, 40), f1=('LP12', 9000, 5, 0, 30, 0), a=(3, 100, 100, 60), l1=('sin', 6.5, 0, 0, 0), ch=(0.8, 40, 90, 30, 40)),
 pr('PR 33 Clav', ('Pluck', 60, 0, 0, 100), o2=('PWM', 70, 12, 0, 40), f1=('LP12', 1800, 22, 0, 65, 55), f2=('HP', 150, 0, 0, 0), f=(1, 200, 8, 110), a=(1, 280, 25, 90), vel=75),
 pr('PR 34 Soft Keys', ('Shapes', 30, 0, 0, 100), o2=('Tine', 20, 0, 0, 40), f1=('LP12', 3500, 5, 0, 55, 30), a=(3, 800, 30, 400), f=(3, 600, 20, 300), vel=60, ch=CHP),
 # ---- Pluck / perc
 pr('PR 35 Pluck Stab', ('Analog', 0, 0, 0, 100), o2=('Analog', 0, 0, 9, 80), f1=('LP12', 1200, 25, 0, 60, 70), a=(1, 260, 0, 140), f=(1, 200, 0, 120), vel=60, ch=CHP),
 pr('PR 36 Mallet Tone', ('Bell', 35, 0, 0, 100), o2=('Shapes', 0, 12, 0, 40), f1=('LP12', 6000, 5, 0, 60, 10), a=(1, 700, 0, 300), vel=65),
 pr('PR 37 Kalimba', ('Tine', 70, 12, 0, 100), o2=('Bell', 20, 24, 0, 25), f1=('LP12', 8000, 5, 0, 60, 10), a=(1, 900, 0, 500), vel=55, ch=(0.5, 40, 90, 30, 40)),
 pr('PR 38 Harp Pluck', ('Pluck', 20, 0, 0, 100), o2=('Pluck', 40, 12, 0, 40), f1=('LP12', 5000, 8, 0, 60, 40), a=(1, 1300, 0, 700), f=(1, 600, 0, 400), vel=60, ch=CHP),
 pr('PR 39 Perc Tom', ('Shapes', 0, 0, 0, 100), noise=10, f1=('LP12', 3000, 5, 0, 20, 0), a=(1, 300, 0, 120), mx=(('Env', 'Pit', 40),), m=(1, 120, 0, 60), mono=True),
 pr('PR 40 Noise Hat', ('Shapes', 0, 0, 0, 0), noise=100, f1=('HP', 7500, 10, 0, 0, 0), a=(1, 70, 0, 40), mono=True),
 # ---- Strings / brass / voice
 pr('PR 41 Analog Strings', ('Analog', 0, 0, 0, 100), uni=(3, 14), o2=('Analog', 0, 0, 8, 80), f1=('LP12', 3200, 8, 0, 55, 20), a=(320, 400, 88, 700), f=(400, 800, 70, 600), ch=(0.45, 60, 100, 50, 65)),
 pr('PR 42 Brass Section', ('Analog', 0, 0, 0, 100), o2=('Analog', 0, 0, 7, 85), f1=('LP24', 1200, 10, 0, 50, 55), a=(40, 300, 90, 180), f=(80, 400, 55, 200), vel=55, ch=CHP),
 pr('PR 43 Soft Horn', ('Shapes', 50, 0, 0, 100), o2=('Analog', 0, 0, 5, 50), f1=('LP12', 1800, 8, 0, 50, 35), a=(80, 300, 90, 250), f=(110, 400, 60, 250), l1=('sin', 5, 0.1, 0, 0)),
 pr('PR 44 Choir Aah', ('Choir', 0, 0, 0, 100), uni=(2, 12), f1=('LP12', 6000, 6, 0, 50, 10), a=(250, 400, 90, 600), mx=(('LFO2', 'O1Pos', 25),), l2=('tri', 0.3), ch=CHP),
 pr('PR 45 Vox Lead Oo', ('Vowel', 100, 0, 0, 100), o2=('Choir', 80, 0, 6, 50), f1=('LP12', 5000, 6, 0, 55, 10), a=(20, 300, 90, 250), l1=('sin', 5.4, 0.15, 0, 0), mono=True, glide=0.4),
 pr('PR 46 Cello Bow', ('Analog', 0, 0, 0, 100), o2=('Shapes', 50, 0, 6, 50), f1=('LP12', 1400, 10, 0, 50, 35), a=(90, 300, 90, 300), f=(120, 500, 60, 300), l1=('sin', 5.2, 0.15, 0, 0), wheel=(1, 0), mono=True, glide=0.3),
 # ---- FX / motion
 pr('PR 47 Rise FX', ('Tilt', 0, 0, 0, 80), noise=50, f1=('LP12', 500, 40, 0, 0, 80), a=(3500, 500, 100, 800), f=(3500, 500, 100, 800), mx=(('Env', 'Pit', 30),), m=(3500, 500, 100, 500), ch=CHP),
 pr('PR 48 Alien Sweep', ('Sync', 0, 0, 0, 100), o2=('Shapes', 0, 7, 0, 60), m1=('FM', 25), f1=('LP12', 6000, 25, 0, 40, 10), a=(60, 600, 70, 900), mx=(('LFO2', 'O1Pos', 90),), l2=('tri', 0.5), ch=CHP),
 pr('PR 49 Digital Rain', ('Glitch', 30, 0, 0, 100), f1=('LP12', 5000, 20, 0, 60, 30), a=(1, 400, 0, 250), mx=(('LFO3', 'O1Pos', 80),), l3=('s&h', 8), ch=(0.5, 45, 90, 35, 45)),
 pr('PR 50 Wind', ('Shapes', 0, 0, 0, 0), noise=90, f1=('BP', 900, 60, 0, 0, 0), a=(1200, 500, 100, 1800), mx=(('LFO2', 'F1', 40), ('LFO3', 'F1', 15)), l2=('tri', 0.2), l3=('s&h', 0.6), ch=CHP),
 pr('PR 51 Laser Zap', ('Analog', 0, 0, 0, 100), o2=('Shapes', 75, 0, 0, 40), f1=('LP12', 8000, 25, 0, 20, 0), a=(1, 300, 0, 120), mx=(('Env', 'Pit', -100),), m=(1, 140, 0, 80), mono=True),
 pr('PR 52 Drone Machine', ('Hollow', 40, -12, 0, 100), uni=(3, 20), o2=('Comb', 50, 0, 7, 80), f1=('LP24', 1100, 25, 0, 30, 10), a=(1500, 500, 100, 2500), mx=(('LFO2', 'F1', 25), ('LFO2', 'O2Pos', 60)), l2=('tri', 0.1), ch=(0.3, 60, 100, 45, 60)),
 # ---- fresh / modern
 pr('PR 53 Future Bass Chord', ('Analog', 0, 0, 0, 100), uni=(3, 30), o2=('Analog', 0, 12, 7, 60), o3=('Shapes', 75, -12, 0, 30), f1=('LP24', 2500, 10, 0, 45, 40), a=(4, 400, 70, 280), f=(4, 500, 30, 300), vel=50, ch=(0.5, 55, 100, 45, 55)),
 pr('PR 54 Neuro Bass', ('Sub', 70, 0, 0, 100), o2=('Glitch', 40, -12, 0, 60), m1=('FM', 55), f1=('LP24', 900, 35, 25, 25, 20), mx=(('LFO1', 'O1Pos', 40), ('LFO2', 'F1', 35), ('LFO3', 'M1', 25)), l1=('tri', 3.5, 0, 0, 0), l2=('saw', 1.4), l3=('s&h', 6), mono=True),
 pr('PR 55 Hyperpop Lead', ('Analog', 40, 0, 0, 100), uni=(3, 40), o2=('Shapes', 75, 12, 0, 45), m1=('Fold', 25), f1=('LP12', 9000, 12, 20, 60, 15), a=(2, 300, 90, 250), l1=('sin', 5.8, 0.15, 0, 0), mono=True, glide=0.3, ch=(0.5, 55, 100, 45, 55)),
 pr('PR 56 Lofi Keys', ('Tine', 30, 0, 0, 100), o2=('Shapes', 50, -12, 0, 50), f1=('LP12', 2300, 8, 0, 50, 25), a=(2, 1100, 25, 400), l1=('sin', 0.5, 0.18, 0, 0), vel=60, ch=(0.35, 70, 100, 50, 60)),
 pr('PR 57 Cinematic Swell', ('Hollow', 20, 0, 0, 100), uni=(3, 25), o2=('Choir', 50, 12, 0, 60), f1=('LP24', 700, 18, 0, 50, 70), a=(2500, 1000, 90, 3000), f=(3000, 1500, 100, 2500), ch=(0.3, 60, 100, 45, 60)),
 pr('PR 58 Vapor Pluck', ('FM', 30, 0, 0, 100), o2=('Bell', 30, 12, 6, 40), f1=('LP12', 4500, 12, 0, 60, 45), a=(1, 600, 0, 400), mx=(('Env', 'O1Pos', 45),), m=(1, 400, 0, 200), ph=(0.2, 60, 1100, 35, 2, 30), ch=CHP),
 pr('PR 59 Dream Pad Hybrid', ('Choir', 30, 0, 0, 100), uni=(2, 16), o2=('Bell', 70, 12, 0, 40), f1=('LP12', 5500, 8, 0, 55, 15), a=(900, 700, 85, 2200), mx=(('LFO2', 'O2Pos', 50), ('LFO2', 'O1Pos', 30)), l2=('tri', 0.18), ch=(0.35, 60, 100, 50, 65)),
 pr('PR 60 Trap Sub 808', ('Shapes', 0, 0, 0, 100), o2=('Sub', 20, 0, 0, 30), f1=('LP12', 400, 8, 40, 20, 0), a=(1, 1800, 0, 500), mx=(('Env', 'Pit', 18),), m=(1, 80, 0, 60), mono=True, glide=0.2, legato=0),
 pr('PR 61 Hybrid Arp Pluck', ('Analog', 0, 0, 0, 100), o2=('PWM', 40, 12, 7, 50), f1=('LP12', 1600, 22, 0, 65, 60), a=(1, 240, 0, 120), f=(1, 180, 0, 100), vel=60, ch=(0.5, 40, 90, 30, 40)),
 pr('PR 62 Dubstep Growl', ('Analog', 0, 0, 0, 100), o2=('Analog', 0, 12, 0, 60), m1=('FM', 40), f1=('LP24', 1100, 40, 20, 25, 10), mx=(('LFO1', 'M1', 55), ('LFO1', 'F1', 25)), l1=('saw', 4.2, 0, 0, 0), mono=True),
 pr('PR 63 Ambient Texture', ('Glitch', 20, 0, 0, 100), o2=('Tilt', 50, 0, 10, 70), f1=('LP12', 3500, 12, 0, 50, 15), a=(1800, 800, 90, 3000), mx=(('LFO2', 'O1Pos', 60), ('LFO3', 'F1', 25)), l2=('tri', 0.1), l3=('s&h', 0.5), ch=(0.3, 60, 100, 45, 65), ph=(0.1, 60, 1000, 40, 3, 25)),
 pr('PR 64 Glass Bell Pad', ('Bell', 60, 0, 0, 100), o2=('FM', 40, 12, 5, 50), f1=('LP12', 8000, 6, 0, 60, 10), a=(500, 1500, 70, 2500), mx=(('LFO2', 'O1Pos', 40),), l2=('tri', 0.2), ch=(0.35, 60, 100, 50, 65)),
 pr('PR 65 Rave Stab Chord', ('Analog', 0, 0, 0, 100), uni=(3, 35), o2=('Analog', 0, 0, 7, 70), m1=('Sync', 15), f1=('LP12', 2200, 25, 15, 55, 60), a=(1, 280, 20, 180), f=(1, 250, 5, 150), vel=60, ch=CHP),
 pr('PR 66 Wide Saw Bass', ('Analog', 0, 0, 0, 100), uni=(3, 22), o2=('Analog', 0, -12, 0, 80), f1=('LP24', 800, 15, 10, 30, 30), a=(2, 300, 90, 140), mono=True),
 pr('PR 67 Pitch Dive FX', ('Analog', 0, 0, 0, 100), o2=('Sync', 50, 0, 0, 50), f1=('LP12', 6000, 20, 0, 20, 0), a=(1, 1200, 0, 600), mx=(('Env', 'Pit', 100),), m=(1, 900, 0, 400), ch=CHP),
 pr('PR 68 Bit Lead', ('PWM', 90, 0, 0, 100), o2=('PWM', 85, 12, 0, 40), m1=('Fold', 20), f1=('LP12', 6000, 10, 10, 60, 20), a=(1, 200, 90, 120), mono=True, glide=0.2, vel=50),
]
