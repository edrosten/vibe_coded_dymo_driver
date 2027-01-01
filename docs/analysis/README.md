# Analysis reports

The detailed notes behind `../PROTOCOL.md`: one report per part of DYMO's
Windows software, written on 2027-01-01 from the decompiled binaries. Each was
written by one reader and most have an "Independent verification" section by a
second (`xtl_app.md` has none).

These are our own descriptions. DYMO's binaries and the decompiler output are
not in the repository; `AGENTS.md` says how to recreate them. Paths under
`/tmp/.../scratchpad` and `third_party/` in the reports refer to the machine
the analysis was done on.

| Report | Covers |
| --- | --- |
| `rhino_render.md` | `rhino6000.dll` / `rhino6500.dll`: the Rhino raster stream |
| `rhino_monitor.md` | `rhino6000mon.dll`: preamble, status polling |
| `rhino_app.md` | `RhinoComLibrary.dll` and DYMO ID: the 6000+, cut mode, extended status |
| `xtl_render.md` | `xtl300.dll` / `xtl500.dll`: the XTL command stream |
| `xtl_monitor.md` | `xtl300_mon.dll`: XTL framing and status check |
| `xtl_app.md` | `XTLCommunicationLibrary.dll` and DYMO ID: status fields, cartridge, geometry |

Where a report and its verification section disagree, the verification wins.
Where a report and `PROTOCOL.md` disagree, `PROTOCOL.md` is newer.
