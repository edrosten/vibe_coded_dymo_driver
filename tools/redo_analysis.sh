#!/bin/bash
# Recreate everything the protocol analysis was done from: download DYMO ID
# 1.6.180 from DYMO, unpack it, and decompile the driver binaries.
#
#   tools/redo_analysis.sh [OUTDIR]        default OUTDIR: third_party
#
# Nothing from DYMO is ever run: the files are only unpacked and read.
# The output is DYMO's code in another form, so it must stay out of git
# (third_party/ is ignored).
#
# Needs on PATH: curl, sha256sum, python3, 7z, objdump, msiextract (package
# msitools). For the decompiling steps, set:
#   GHIDRA=<ghidra dir>      Ghidra 12.x; it needs JDK 25, named in
#                            <ghidra dir>/support/launch.properties as
#                            JAVA_HOME_OVERRIDE=<jdk dir> if it is not the
#                            system Java
#   ILSPYCMD=<ilspycmd>      default: ilspycmd on PATH. With .NET SDK 8 use
#                            version 9.1.0.7988
#   DOTNET_ROOT=<sdk dir>    needed if the SDK is not installed system-wide
# A step whose tool is missing is skipped with a message.
# AGENTS.md ("Dev machine notes") says how to get all of these without root.
set -euo pipefail

here=$(cd "$(dirname "$0")/.." && pwd)
out=$(mkdir -p "${1:-$here/third_party}" && cd "${1:-$here/third_party}" && pwd)
pkg=$out/dymo_id_1.6.180
x=$pkg/x
decomp=$out/decomp
exe=$pkg/DYMOIDSetup.1.6.180.exe
url=https://download.dymo.com/dymo/Software/DYMOID_1.6.180/DYMOIDSetup.1.6.180.exe
sha=6cb78fa778fb586fd20c30ef42e96863985a2a0f12be3e9b9e1006859e64bc8a
ilspy=${ILSPYCMD:-ilspycmd}
export DOTNET_CLI_TELEMETRY_OPTOUT=1
# ILSpy finds the .NET framework's own libraries through the `dotnet`
# command. Without it the output still appears but is much worse (every class
# "extends Object", compiler-generated code left in).
[ -n "${DOTNET_ROOT:-}" ] && PATH=$DOTNET_ROOT:$PATH

say() { echo "== $*" >&2; }

# 1. Download. www.dymo.com refuses scripts; download.dymo.com wants only a
# browser-like user agent.
mkdir -p "$pkg"
[ -f "$exe" ] || { say "downloading"; curl -fL -A Mozilla/5.0 -o "$exe" "$url"; }
echo "$sha  $exe" | sha256sum -c - >&2

# 2. Unpack. The installer is a WiX Burn bundle: a PE stub, a small cabinet
# with the installer's own UI, then the cabinet holding the MSIs. Each
# cabinet starts "MSCF\0\0\0\0"; the second one is wanted.
if [ ! -d "$x/attached/msi" ]; then
	say "unpacking the installer"
	mkdir -p "$x/attached"
	offset=$(python3 -I -c '
import re, sys
found = [m.start() for m in re.finditer(rb"MSCF\x00\x00\x00\x00", open(sys.argv[1], "rb").read())]
assert len(found) == 2, found
print(found[1])' "$exe")
	tail -c +$((offset + 1)) "$exe" > "$x/attached.cab"
	# a4 is "DYMO ID.x64.msi"; a5 is the 32-bit one, with the same drivers.
	7z x -y -o"$x/attached" "$x/attached.cab" a4 > /dev/null
	mv "$x/attached/a4" "$x/attached/DYMO_ID.x64.msi"
	msiextract -C "$x/attached/msi" "$x/attached/DYMO_ID.x64.msi" > "$x/attached/msi_files.txt"
fi
app="$x/attached/msi/PFiles64/DYMO/DYMO ID"
drivers="$app/Drivers"

# DYMOID.exe is a .NET single-file bundle with the application's libraries
# inside.
if [ ! -d "$x/dymoid_bundle" ]; then
	say "unpacking DYMOID.exe"
	python3 -I "$here/tools/extract_dotnet_bundle.py" "$app/DYMOID.exe" "$x/dymoid_bundle" > "$x/dymoid_bundle.list"
fi
bundle=$x/dymoid_bundle

# 3. Native driver DLLs: decompiled C and a listing for each, both
# architectures (they are the same source, so one checks the other).
ghidra_export() {   # OUTDIR DLL...
	local dest=$1
	shift
	mkdir -p "$dest"
	local proj
	proj=$(mktemp -d)
	"$GHIDRA/support/analyzeHeadless" "$proj" p -import "$@" \
		-scriptPath "$here/tools/ghidra" -postScript ExportDecomp.java "$dest" -deleteProject > "$dest.log" 2>&1
	rm -rf "$proj"
}

if [ -n "${GHIDRA:-}" ]; then
	for arch in amd64 i386; do
		[ -f "$decomp/ghidra/$arch/xtl500_mon.dll.c" ] && continue
		say "Ghidra: driver DLLs, $arch"
		ghidra_export "$decomp/ghidra/$arch" \
			"$drivers/Rhino/$arch/rhino6000.dll" "$drivers/Rhino/$arch/rhino6000mon.dll" \
			"$drivers/Rhino/$arch/rhino6500.dll" "$drivers/Rhino/$arch/rhino6500mon.dll" \
			"$drivers/XTL/$arch/xtl300.dll" "$drivers/XTL/$arch/xtl300_mon.dll" \
			"$drivers/XTL/$arch/xtl500.dll" "$drivers/XTL/$arch/xtl500_mon.dll" \
			"$drivers/Rhino/$arch/lmui.dll"
	done
	# The XTL library is C++/CLI: its real work is native code, which ILSpy
	# does not show. It exists for amd64 only.
	if [ ! -f "$decomp/ghidra/bundle/XTLCommunicationLibrary.dll.c" ]; then
		say "Ghidra: XTLCommunicationLibrary.dll"
		ghidra_export "$decomp/ghidra/bundle" "$bundle/XTLCommunicationLibrary.dll"
	fi
else
	say "GHIDRA not set: skipping the native decompile"
fi

# A second opinion on the 32-bit code. Ghidra misses some functions that are
# only reached through tables; a flat listing has everything.
mkdir -p "$decomp/objdump"
for dll in Rhino/i386/rhino6000.dll Rhino/i386/rhino6000mon.dll Rhino/i386/rhino6500.dll \
	XTL/i386/xtl300.dll XTL/i386/xtl300_mon.dll XTL/i386/xtl500.dll XTL/i386/xtl500_mon.dll; do
	name=$(basename "$dll" .dll)
	(cd "$drivers" && objdump -d -M intel --no-show-raw-insn "$dll") > "$decomp/objdump/$name.i386.asm"
done

# 4. The application's .NET libraries: one C# file per type.
if command -v "$ilspy" > /dev/null; then
	for assembly in RhinoComLibrary XTLCommunicationLibrary DYMO.DLS.Runtime \
		DYMO.Rhino.Common DYMO.Rhino.Services DYMO.Printing.Windows \
		DYMO.Printer.Windows.Base DYMO.Printer.Communication.Base DYMO.PrinterCommands \
		DYMO.Common DYMO.CrossPlatform.Common DYMO.CrossPlatform.Common.PlatformSpecific \
		DYMO.CrossPlatform.Services; do
		[ -d "$decomp/ilspy/$assembly" ] && continue
		say "ILSpy: $assembly"
		mkdir -p "$decomp/ilspy/$assembly"
		"$ilspy" -p -o "$decomp/ilspy/$assembly" -r "$bundle" "$bundle/$assembly.dll" > "$decomp/ilspy/$assembly.log" 2>&1
	done
else
	say "$ilspy not found: skipping the .NET decompile"
fi

say "done: $out"
