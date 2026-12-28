# Clip Studio Paint 2.0.6 on this CachyOS desktop

Use **CSP Bridge** in KDE. It adopts the separate Linux Wine installation at `~/.local/share/csp-2.0/prefix`. Windows was left untouched. The earlier **CLIP STUDIO PAINT 2.0** and **CLIP STUDIO 2.0** menu entries remain available as direct shortcuts.

- **Launch Paint** opens Paint. Choose **PRO** under **Try Clip Studio Paint** for an unactivated test. Review any device-switch prompt before accepting it.
- **Clip Studio Assets** opens the official catalog. See the [launcher guide](README.md#download-a-brush-or-model) for the sign-in and download flow.
- **Drawing tablet** tests Linux input and lets you choose which display receives the pen. Plug in both the Kamvas USB data cable and display cable. Verify the screen label each time the cabling changes. Paint uses **File → Preferences → Tablet → Wintab**.
- **Installation** offers library backup, restore and compatibility repair. Close both CELSYS applications before using these controls.

The dedicated 2.0 prefix uses the bundled Visual C++ libraries and Windows 8.1 compatibility for the two apps. Paint crashed in Windows 10 mode during initial testing. Run `~/.local/share/csp-bridge/csp-bridge shortcuts` to restore the direct shortcuts of this machine. For a new computer or to update Bridge, follow the [portable installation instructions](README.md#use-on-another-computer).

## Kamvas configuration on this computer

The Samsung on HDMI-A-1 is the primary display at 1920×1080, 143.98 Hz and 100%. The Kamvas GS1562 on DP-2 mirrors it at 1920×1080, 60 Hz and 100%. KDE exposes the shared desktop as HDMI-A-1, so that is the pen's target. Keep this assignment for mirroring. For an extended desktop, select DP-2 instead. Restart Paint after a layout change.

The previous KDE settings were backed up under `~/.local/share/csp-bridge/display-backups/20261226-150010/`. To undo the mapping in **Drawing tablet**, select **Automatic** and apply. The old layout had mirroring off, both displays at 0,0 and DP-2 scaled to 135%. This produced the original coordinate mismatch.

Launch Paint from **CSP Bridge** or **CLIP STUDIO PAINT 2.0** for the private Wine 11.23 driver. The system driver remains unchanged. If Home no longer shows **Pen fix active** after an update, see the [pen fix guide](README.md#optional-wine-1123-pen-fix). The pressure test pad in Bridge uses native Linux input. With revision 3, the first eight test strokes in Paint produced 1,993 nonzero pressure reports in both Linux and Wine. Revision 4 corrected the pen tip button number. After the initial test, 18 taps reached Wintab while zero ordinary clicks reached the driver. Revision 5 uses the pen input to supply missing clicks in Paint. Revision 6 fixes a missed release after pen movement outside the focused Paint window. This case was reproduced in a simulated input test. Revision 7 fixes clicks that disappeared when switching between the pen and the mouse. The earlier freeze has no confirmed cause. A lost pen release during a window move made Wine wait forever in a simulated test, which could look like a freeze. Revision 7 ends that wait. Revision 8 fixes rarer cases of the same kind. Revision 9 fixes going back to the mouse after using the pen. Diagnostics remain enabled for this local 2.0 profile. Use **Installation → Stop diagnostics** to turn them off.
