J-T Editor  (J-10T, J-11T and J-12T)
====================================
Double-click "Start J-T Editor.command". The first run installs what it needs (internet once). Your browser opens the
editor. Leave the Terminal window open while you work; close it to quit.

The three buttons at the top switch between J-10T (orange), J-11T (green) and J-12T (blue). Each plugin has its own saved
patches and its own banks. The sound you are editing stays loaded when you switch, so you can Save as new into another plugin.

- Pick an engine and a stock patch on the left, then edit any parameter. You hear the real plugin engines.
- Play from the on-screen keys, your computer keyboard (A W S E D F T G Y H U J K), or a MIDI keyboard.
- Type a name and press Save. Edited stock patches are saved as your own copy. Use the pen button (or double-click) to rename.
- BANKS tab: up to 16 banks of 128 patches. Bank A is bank select 0, B is 1, and so on. Drag a row to change its program
  number; drop a row on another bank's tab to move it. "Add to bank" puts the current patch at the end of the selected bank.
- MIDI: bank select (CC0 or CC32, the higher of the two) and program change work in the editor and in the plugins on the MPC.
- Every change to a plugin's banks rebuilds that plugin in the background (status chips at the top). "Send to MPC..."
  installs the built plugins and restarts the MPC app. Nothing is installed until you press Send and confirm.

Your library is in ~/J-T-Editor-Library (one file per plugin, daily backups). Patches from the first J-10T Editor are
copied into J-10T on first start; the old folder is left alone.
License: MIT (MicroKLONE, Sprocket, Pluto and Prism engines).
