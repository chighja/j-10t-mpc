# J-T family for the Akai MPC (BIG1990)

Three recolored copies of one combined synth plugin, plus the Mac editor that builds and sends them:

| Plugin | Color |
|---|---|
| J-10T | amber |
| J-11T | green |
| J-12T | blue |

Seven engines in each, selected with the Engine parameter:

1. MicroKLONE
2. Sprocket
3. Pluto
4. Prism (wavetable)
5. Hexa (6-operator FM, DX7 `.syx` import)
6. CJ-90 (two-layer analog, with 20 "Vangelis" patches)
7. CJ-Organ (combo, reedy, tonewheel and FM-bar organs; 66 stock patches)

All 16 panel macros are shared; every engine's patches are built into the plugin as programs.

## Layout

- `J-10T/`, `J-11T/`, `J-12T/`: plugin projects. Drop each folder into `plugins/` of the MPC plugin SDK (1.2) and build with `python3 tools/build.py plugins/J-10T --target all`.
- `J-10T/editor/`: the J-T Editor (Python app with a browser UI). `J-10T/editor/app/Start J-T Editor.command` launches it; `core/` is the C++ engine core it loads; `make_bundle.py` regenerates `sdk-bundle.zip`.
- `J-10T/variants/`: scripts that generate the skins and the recolored variants.

The Linux build of the editor core and all build output are not included; rebuild them from source.

## Notes

- Names such as CJ-90 and CJ-Organ describe the style of instrument modelled; they are original designs and not affiliated with any manufacturer.
- Hexa is a behaviour clone of a 6-operator FM synth, not a bit-exact one.
- `LICENSE-SDK` is the MPC Plugin SDK license; `J-10T/LICENSE-ju08` covers code derived from the ju08 project.
