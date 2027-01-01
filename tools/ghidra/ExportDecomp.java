// Ghidra headless post-script: write the decompiled C and a plain disassembly
// listing of every function in the current program to <outdir>/<name>.c and
// <outdir>/<name>.asm.
//
//   analyzeHeadless <projdir> <projname> -import <binary> \
//       -scriptPath tools/ghidra -postScript ExportDecomp.java <outdir> -deleteProject
//
// The output is derived from DYMO's binaries: keep it under third_party/.
import java.io.File;
import java.io.FileWriter;
import java.io.PrintWriter;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;
import ghidra.program.model.listing.Listing;

public class ExportDecomp extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        String outDir = args.length > 0 ? args[0] : ".";
        new File(outDir).mkdirs();
        String name = currentProgram.getName();

        DecompInterface ifc = new DecompInterface();
        ifc.openProgram(currentProgram);
        try (PrintWriter w = new PrintWriter(new FileWriter(new File(outDir, name + ".c")))) {
            FunctionIterator it = currentProgram.getFunctionManager().getFunctions(true);
            while (it.hasNext()) {
                Function f = it.next();
                if (f.isExternal()) {
                    continue;
                }
                w.println("// ===== " + f.getName() + " @ " + f.getEntryPoint()
                        + " size=" + f.getBody().getNumAddresses()
                        + (f.isThunk() ? " (thunk)" : ""));
                DecompileResults r = ifc.decompileFunction(f, 180, monitor);
                if (r != null && r.decompileCompleted()) {
                    w.println(r.getDecompiledFunction().getC());
                } else {
                    w.println("// decompile failed: " + (r == null ? "null" : r.getErrorMessage()));
                }
            }
        }
        ifc.dispose();

        Listing listing = currentProgram.getListing();
        try (PrintWriter w = new PrintWriter(new FileWriter(new File(outDir, name + ".asm")))) {
            FunctionIterator it = currentProgram.getFunctionManager().getFunctions(true);
            while (it.hasNext()) {
                Function f = it.next();
                if (f.isExternal()) {
                    continue;
                }
                w.println("; ===== " + f.getName() + " @ " + f.getEntryPoint());
                InstructionIterator ii = listing.getInstructions(f.getBody(), true);
                while (ii.hasNext()) {
                    Instruction ins = ii.next();
                    w.println(ins.getAddress() + "  " + ins.toString());
                }
            }
        }
    }
}
