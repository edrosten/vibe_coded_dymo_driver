# Rhino language monitors: rhino6000mon.dll / rhino6500mon.dll

Internal working document. Static analysis only; nothing here is hardware-confirmed.

Labels: **FACT** = decompiled fact (the code literally does this), **INF** = inference, **UNK** = unknown.

Sources: Ghidra C/asm (`third_party/decomp/ghidra/{i386,amd64}/rhino6000mon.dll.{c,asm}`),
objdump (`third_party/decomp/objdump/rhino6000mon.i386.asm`), raw DLLs read with pefile
(script: `/tmp/claude-1000/s/455369131167/scratchpad/re/rhino_monitor/dump.py`).
Addresses are i386 unless marked (amd64). Image base 0x70000000 in both builds.

## 0. Headline results

- The monitor is a thin pass-through wrapper around the underlying port monitor (USB). FileVersion 2.0.1.0, "DYMO Tape Driver", built 2007-08-29 (PE timestamps 0x46d5d7e6 i386, 0x46d5d7d1 amd64).
- It **removes the first byte of the job** (stored, never used), **writes 16 zero bytes**, and then forwards every other byte unchanged.
- It sends **`1B 41`** and reads up to 8 bytes (uses only byte 0) at the start of a `WritePort` call whenever the previous call ended on a command boundary.
- It tests exactly three bits of the status byte: `0x40`, `0x04`, `0x10`. It does **not** test a busy bit and does **not** compare tape width. The resource strings for "tape size mismatch" (id 2) and "stand-alone" (id 6) exist but no code references them.
- `EOJTimeout` exists as a string in `.data` but nothing references it. Nothing is sent or read at end of job.
- The 6000 and 6500 monitors are the same code; the files differ in 4 bytes (name string, timestamps, checksum).

## 1. Monitor function table

`InitializePrintMonitor` (i386 0x70001933, amd64 0x70001c70) returns a pointer to a static `MONITOREX`
(i386 0x70003000, amd64 0x70004100) if the registry-root argument is a non-empty string, else sets
ERROR_INVALID_PARAMETER (0x57) and returns NULL. FACT. `dwMonitorSize` = 0x44 (i386) / 0x88 (amd64) = 17 pointers.

| Slot | i386 | amd64 | Behaviour (FACT) |
|---|---|---|---|
| EnumPorts | 0 | 0 | absent |
| OpenPort | 0 | 0 | absent |
| OpenPortEx | 0x7000139f | 0x700015d0 | see below |
| StartDocPort | 0x70001443 | 0x700016d0 | section 4 |
| WritePort | 0x70001ab7 | 0x70002450 | section 2 |
| ReadPort | 0x700015c6 | 0x70001930 | validates handle signature then tail-calls the underlying monitor's ReadPort with the same buffer/size/out pointer. No filtering |
| EndDocPort | 0x70001896 | 0x70001b80 | section 4 |
| ClosePort | 0x700018ef | 0x70001c10 | clears in-doc flag, calls underlying ClosePort if non-null, unlinks and frees the port record (and any job records, closing their printer handles) |
| AddPort, AddPortEx, ConfigurePort, DeletePort, GetPrinterDataFromPort, SetPortTimeOuts, XcvOpenPort, XcvDataPort, XcvClosePort | 0 | 0 | all absent. There is **no GetPrinterDataFromPort**, so no bidi/status query path through the monitor |

OpenPortEx(pPortName, pPrinterName, pHandle, pMonitor): requires the passed-in (underlying) MONITOR to have
OpenPort, StartDocPort, WritePort, ReadPort and ClosePort non-null (else error 0xbbf); fails with ERROR_BUSY (0xaa)
if a record for that port name already exists; allocates a 100-byte port record; calls the underlying
OpenPort(pPortName, &rec->hPort); copies the 17-pointer underlying MONITOR into the record. FACT.

Port record (i386 offsets; FACT from field use):

| Off | Field |
|---|---|
| +0x00 | signature 0x4f4a ("JO") |
| +0x04 | next port record (global list head 0x70003084, guarded by critical section 0x7000306c) |
| +0x08 | copy of port name |
| +0x10 | flags: bit 0 = inside StartDoc/EndDoc; bit 0x40 tested but never set in this DLL |
| +0x14 | head of job-record list |
| +0x18 | underlying port handle |
| +0x1c | event handle (section 4) |
| +0x20.. | copy of underlying MONITOR: +0x2c StartDocPort, +0x30 WritePort, +0x34 ReadPort, +0x38 EndDocPort, +0x3c ClosePort |

Job record (allocated in StartDocPort, size 2*len(printer name)+0x2a, zero-filled):

| Off | Field |
|---|---|
| +0x04 | next |
| +0x08 | pointer to printer name (stored at +0x28) |
| +0x0c | printer handle from OpenPrinterW(printer name) |
| +0x10 | JobId |
| +0x14 | flags, set to 0x201 at StartDoc. Bit 0x200 = "first WritePort not yet seen" |
| +0x1c | first byte of the spool stream ("width code"). Written at 0x70001b3e; **never read** (all `+0x1c` accesses in the i386 listing checked) |
| +0x20 | `pending` (signed): bytes of an unfinished command/raster line still expected at the start of the next WritePort |
| +0x24 | `bpl`: current bytes-per-line (parameter of the last ESC D); -1 = "ESC D seen, its parameter is the first byte of the next buffer"; initial 0 |

## 2. WritePort (i386 0x70001ab7; helper parser 0x700017d1; amd64 0x70002450 / 0x70001a20)

Signature WritePort(hPort, pBuffer, cbBuf, pcbWritten). `U.Write` / `U.Read` below are the underlying port monitor's WritePort / ReadPort. All FACT unless marked.

```
WritePort(port, buf, len, *written):
    *written = 0
    if bad handle: SetLastError(0x57); return 0
    job = port->jobs
    if job == NULL or buf == NULL: ok = 0; goto fail
    ok = 1; polled = 0

    # (a) first call of the job only
    if job->flags & 0x200:
        job->width = buf[0]          # stored, never used
        job->flags &= ~0x200
        buf += 1; *written += 1; len -= 1      # byte is reported as written but NOT forwarded
        U.Write(hPort, sixteen 0x00 bytes, 16, &n)   # return value ignored; not gated by job state

    # (b) ESC D parameter that was split across two buffers
    if job->bpl == -1 and len != 0:
        job->bpl = buf[0]            # byte is still forwarded below

    # (c) finish the command / raster line left over from the previous call
    if job->pending > 0:
        n = 0
        if job_restarting():  n = job->pending; ok = 1        # pretend-write, nothing sent
        else:                 ok = U.Write(hPort, buf, job->pending, &n)   # count is NOT clamped to len
        *written += n; buf += n; len -= n; job->pending -= n
        if !ok: goto error3

    # (d) status poll, only on a command boundary
    if job->pending == 0:
        ok = check_status(port)      # section 3
        polled = 1

    # (e) forward everything else in ONE underlying write, then scan what was accepted
    if ok:
        n = 0
        if job_restarting():  n = len; ok = 1
        else:                 ok = U.Write(hPort, buf, len, &n)
        *written += n
        scan(buf, n, job)
        if ok: return ok
    fail:
    if polled: return ok             # status path already reported
    error3:
    treat as status byte 0x04: post string 3, wait (section 3), return ok (0)
```

`job_restarting()` (0x700016f9): GetJob level 1; true if `Status & JOB_STATUS_RESTART (0x800)`; also true if GetJob fails.

### The scanner (0x700017d1)

It is not a strict ESC state machine: it dispatches on each byte value, whether or not an ESC preceded it. FACT.

| Byte at index i | Action |
|---|---|
| `16` | raster line. If `i + bpl < n`: pending = 0, else pending = `bpl - n + 1 + i` (data bytes of this line that lie beyond the buffer). Then skip `bpl` data bytes (`i += bpl`) |
| `1B` | `pending -= 1` (so an ESC that is the last byte of a buffer leaves pending = -1: no poll and no leftover handling on the next call) |
| `41` 'A', `45` 'E', `50` 'P' | no parameter. pending = 0 |
| `42` 'B', `43` 'C' | one parameter byte: `i += 1`; pending = 1 if that parameter lies beyond the buffer, else 0 |
| `44` 'D' | one parameter byte: `i += 1`; if beyond the buffer: pending = 1, bpl = -1; else pending = 0, bpl = that byte |
| anything else | ignored, pending unchanged |

Consequences:
- Recognised lead bytes: `16`, `1B`. Recognised letters: A, B, C, D, E, P. ESC P takes no parameter bytes as far as the monitor is concerned; its purpose is UNK from this DLL (it is only a `case` label shared with A and E).
- **Nothing is rewritten or dropped except the first byte of the job.** The monitor never generates ESC B/C/D/E itself.
- Injected bytes: 16 x `00` once per job, and `1B 41` per poll.
- Chunking: the monitor does no chunking of its own. Each WritePort call produces at most: [16 zeros] + [leftover write] + [`1B 41` + reads] + [one write of the rest]. Chunk sizes on the wire are whatever the spooler passes in (set by how the render plug-in calls DrvWriteSpoolBuf; outside this DLL). INF: a poll therefore happens once per spooler write that starts on a command boundary.
- If a job is flagged RESTART, data is swallowed (reported as written) but the 16-zero preamble and status polls are still sent.

## 3. Status (0x700015f7 request/read; 0x700019e8 check; 0x700019ae error test; 0x70001955 wait)

### Request and read (FACT)

1. `U.Write(hPort, {1B 41}, 2, &n)`. If it returns 0: no read; the status step is treated as having no answer.
2. `t0 = GetTickCount()`; loop while `GetTickCount() - t0 < 2000`:
   - `buf[0] = 0`; `U.Read(hPort, buf, 8, &n)`: asks for up to **8 bytes**; any n != 0 is accepted.
   - if Read returns 0: stop, no answer. If n != 0: answer obtained, stop. Else `Sleep(100)` and retry.
3. Only `buf[0]` is ever examined. Bytes 1..7, if the printer sends them, are ignored.

**No answer (write failed, read failed, or 2 s elapsed) is not an error**: `check_status` returns TRUE and the data is sent anyway (0x70001a1b jumps to the exit with the "not deleted" value 1).

### check_status loop (FACT)

```
waited = 0
loop:
    if job is DELETING(0x4) or DELETED(0x100) (or GetJob fails): return 0      # WritePort returns 0, no message
    st = status(); if no answer: return 1
    if !(st & 0x40):
        post(string 5, job status PAPEROUT 0x40)      # "Please insert a tape cassette in the printer."
        Sleep(100); waited = 1; continue              # no limit: repeats until bit set, job deleted, or no answer
    if waited: Sleep(5000)
    clear_message(); SetJob(JOB_CONTROL_RESUME = 2)
    if st & 0x04:
        post(string 3, job status ERROR 0x2)          # "There was an error when printing. ..."
        wait_for_user(); return 0
    clear_message(); SetJob(RESUME)
    if st & 0x10:
        post(string 4, job status ERROR 0x2)          # "There is a label blocking the tape exit slot. ..."
        wait_for_user(); return 0
    clear_message(); SetJob(RESUME)
    return 1
```

| Test on byte 0 | Result | String id | Meaning |
|---|---|---|---|
| bit 6 (`0x40`) clear | wait and re-poll every ~100 ms | 5 | INF: 0x40 = cassette present |
| bit 2 (`0x04`) set | abort this write | 3 | INF: general error |
| bit 4 (`0x10`) set | abort this write | 4 | INF: tape exit slot blocked / cutter jam |
| bits 0,1,3,5,7 | never tested | - | UNK from this DLL. (Prior art names 0x20 BUSY, 0x08 overheat, 0x01/0x02 size; this monitor ignores them) |

So `0x40` passes; any value with 0x40 set and 0x04 and 0x10 clear passes.

`post(id, mask)` (0x7000130d -> 0x700011a1, 0x70001283): loads string `id` (from `lmmonres.<lang>-<country>.dll`, then `lmmonres.<lang>.dll`, else the monitor's own resources); GetJob level 1; if `(Status & mask) == 0`: Position = 0, Status = mask | JOB_STATUS_USER_INTERVENTION (0x400), pStatus = the string, SetJob level 1; then calls `DymoSendAsyncUINotification(printerName, string)` from `DYMOAsyncUI.dll` if loadable.

`clear_message()` (0x70001759): SetJob level 1 with Status = JOB_STATUS_PRINTING (0x10), pStatus = NULL, Position = 0.

`wait_for_user()` (0x70001955): up to 60000 ms, polling every 1000 ms: returns silently if the job gets JOB_STATUS_RESTART; if the job is deleting/deleted, or on timeout: clear_message() then `SetJob(JOB_CONTROL_DELETE = 5)`.

### String table (identical in all four DLLs, language 0x409)

| Id | Text | Referenced by code |
|---|---|---|
| 1 | Printer Error | no |
| 2 | The label being printed does not match the tape size currently in the printer. Please change the tape and try again, or select a different tape size in your application. | **no** |
| 3 | There was an error when printing. Please correct the error and then re-print your label. | yes: status bit 0x04, and any failed underlying write |
| 4 | There is a label blocking the tape exit slot. Please remove it. | yes: status bit 0x10 |
| 5 | Please insert a tape cassette in the printer. | yes: status bit 0x40 clear |
| 6 | The printer is currently being used as a stand-alone printer. Please wait until it becomes available... | **no** |

The only call sites of the string loader pass ids 3, 4, 5 (i386 0x700019b3, 0x70001a7b, 0x70001a27; same constants in amd64 FUN_70002010 / FUN_70001f00).

### Expected tape width

- Conveyed as the **first byte of the spool stream** written by the render plug-in; the monitor removes it and stores it as a 32-bit zero-extended value in the job record (+0x1c). FACT.
- It is **never compared with anything**. There is no tape-size check and no read of size bits from the printer in this build. FACT (i386 listing; the amd64 decompilation shows the same three tests and no other).
- The encoding of that byte is defined by the render plug-in (rhino6000.dll), not by the monitor. UNK here.

## 4. StartDocPort / EndDocPort

StartDocPort(hPort, pPrinterName, JobId, Level, pDocInfo) (0x70001443), FACT:
1. Bad handle, NULL DocInfo or empty printer name: error 0x57. Level != 1: error 0x7c. Already in a document: error 0xaa.
2. Creates/opens a named **auto-reset event, initially signalled**: `CreateEventW(NULL, FALSE, TRUE, L"DYMO.SpoolerDeviceSync." + pPrinterName)` (prefix pointer at 0x70003060 / amd64 0x700041a8) and waits on it up to **60000 ms**. Timeout: error 0xaa (ERROR_BUSY), StartDoc fails. INF: this is a cross-process lock so DYMO's application can hold the device (direct communication) and keep spooler jobs off it, and vice versa.
3. Allocates the job record, OpenPrinterW(printer name), sets in-doc flag, calls the underlying StartDocPort. On success job flags = 0x201, pending = 0, bpl = 0.
4. On failure it calls `ReleaseMutex` on the event handle (has no effect on an event; the event stays unsignalled). Curiosity only.

**Nothing is written to or read from the printer in StartDocPort.** The preamble and first poll happen in the first WritePort.

EndDocPort(hPort) (0x70001896), FACT:
1. Calls the underlying EndDocPort immediately.
2. For the job: `SetJob(hPrinter, JobId, 0, NULL, JOB_CONTROL_LAST_PAGE_EJECTED = 7)`, ClosePrinter, free.
3. Clears the in-doc flag; `SetEvent` + `CloseHandle` on the sync event.

**No status request, no wait for the printer to finish, no trailing bytes.** The string `EOJTimeout` (UTF-16, i386 0x70003048, amd64 0x70004190) has no code reference in either architecture; it is dead data. FACT.

## 5. Timing constants

| Value | Where | Loop ends when |
|---|---|---|
| 2000 ms total, 100 ms sleep | status read (0x700015f7) | a read returns >= 1 byte; or read fails; or 2 s elapsed (then status is skipped and printing continues) |
| 100 ms | no-cassette re-poll (0x70001a31) | bit 0x40 set; or job deleted; or no answer. No upper bound |
| 5000 ms | once, after a cassette was inserted (0x70001a45) | fixed delay before continuing |
| 60000 ms total, 1000 ms sleep | wait_for_user (0x70001955) | job restart flag (return); job deleted or timeout (job is deleted) |
| 60000 ms | WaitForSingleObject on the sync event in StartDocPort | event signalled, else ERROR_BUSY |

No retry counters exist; all loops are time or state bounded as above.

## 6. Differences between rhino6000mon.dll and rhino6500mon.dll

FACT: `cmp` shows 4 differing bytes per architecture: one byte of the PE TimeDateStamp, one of the PE checksum, one of the export-directory timestamp, and the character `0` vs `5` in the export name string ("rhino6000mon.dll" / "rhino6500mon.dll"). Ghidra output for the two is identical. **There is no behavioural difference**; in particular the monitor knows nothing about the 6500's auto-cutter (ESC E is just forwarded in both).

## 7. Wire dialogue for a normal one-page job

Assumptions: printer answers every `1B 41` with the single byte `40`; job not deleted/restarted; plug-in stream is `W` (width code) followed by command bytes `S`. The number of spooler WritePort calls and their boundaries are not determined by this DLL.

Case A: the spooler delivers the whole job in one WritePort call:
1. (StartDocPort: no USB traffic.)
2. USB write: 16 x `00`.
3. USB write: `1B 41`.
4. USB read (request size 8): returns 1 byte `40`. (If 0 bytes: sleep 100 ms, read again, for up to 2 s.)
5. USB write: `S` in full (everything after `W`), unchanged, as one write call to the USB port monitor.
6. (EndDocPort: no USB traffic.)

Case B: the spooler delivers k buffers b1..bk (W is the first byte of b1):
1. USB write 16 x `00`; USB write `1B 41`; read `40`; USB write b1 minus its first byte.
2. For each later buffer bj:
   - if the previous buffer ended inside a raster line or before a B/C/D parameter (pending = p > 0): USB write of the first p bytes of bj; then pending is 0, so USB write `1B 41`, read `40`; then USB write of the rest of bj (a write call is made even if 0 bytes remain);
   - if it ended exactly on a command boundary: USB write `1B 41`, read `40`; USB write bj;
   - if it ended with a lone `1B`: no poll; USB write bj.
3. EndDocPort: nothing.

Comparison with the third-party capture in the prior-art file (16 zeros, poll, body, poll, trailer): consistent with case B with two spooler writes (body, then trailer). INF; the split point comes from the render plug-in / spooler.

## 8. Prior art: confirmed / contradicted

| Prior-art claim | Verdict |
|---|---|
| 16 zero bytes preamble | Confirmed (FACT), sent in the first WritePort, after the width byte is removed |
| ESC A poll, 1-byte reply | Request confirmed. The monitor asks for up to 8 bytes and accepts any non-zero count; uses byte 0 only |
| Strips a private width-code byte | Confirmed: first byte of the job. Additionally: the value is never used |
| Scanner recognises ESC P | Confirmed: 'P' (0x50) handled like 'A' and 'E' (no parameter) |
| Busy (0x20) wait / tape-size check (as in DYMO's CUPS monitor) | **Not present** in this monitor |

## 9. Implications for a Linux driver (INF)

- The on-wire job is: 16 x `00`, then the plug-in's stream without its first byte. Status polling is optional from the monitor's point of view (a silent printer is tolerated).
- A minimal pre-flight check matching DYMO's: send `1B 41`, read up to 8 bytes with a 2 s budget; require `(b & 0x40)`, `!(b & 0x04)`, `!(b & 0x10)`.
- Polls may only be inserted between complete commands (never inside a raster line or before a parameter byte).
- Loaded tape width cannot be learned from this monitor's logic.

## 10. Open questions

- Meaning of status bits 0, 1, 3, 5, 7 on Rhino hardware, and whether replies are ever longer than 1 byte.
- Encoding of the width-code byte (render plug-in report).
- What ESC P does (not emitted or interpreted here).
- Where the spooler/plug-in splits writes (decides when mid-job polls occur).
- Who else opens `DYMO.SpoolerDeviceSync.<printer name>` (expected: RhinoComLibrary or DYMO ID).

## Independent verification

Done 2027-01-01 by a second reader, static analysis only, nothing hardware-confirmed. Method: re-read the i386 Ghidra C, then checked each point against the amd64 Ghidra C (helpers inlined there, so it is a genuinely separate view) and the i386 objdump listing; tables and strings re-read from the raw DLLs with pefile. Scripts: `/tmp/claude-1000/s/455369131167/scratchpad/re/rhino_monitor_verify/v.py` (tables, strings, EOJ references) and `/tmp/claude-1000/s/455369131167/scratchpad/re/rhino_monitor_verify/sim.py` (my own model of WritePort + scanner, used for the worked example).

**Result: no claim refuted. No byte, length, bit mask, order or timeout in the report is wrong.** A few gaps and one open question closed, listed below.

### Verdicts

| # | Claim | Verdict | Evidence |
|---|---|---|---|
| 1 | MONITOREX: size 0x44 / 0x88, only OpenPortEx, StartDocPort, WritePort, ReadPort, EndDocPort, ClosePort non-null | confirmed | pefile read of i386 0x70003000: `44, 0, 0, 7000139f, 70001443, 70001ab7, 700015c6, 70001896, 700018ef, 0 x9`; amd64 0x70004100: `88, 0, 0, 700015d0, 700016d0, 70002450, 70001930, 70001b80, 70001c10, 0 x9` |
| 2 | First WritePort: first byte stored at job+0x1c, flag 0x200 cleared, buf+1, written+1, len-1, then underlying write of 16 zero bytes, result ignored | confirmed | i386 0x70001ab7 C (16 byte locals zeroed, call `[port+0x30](hPort,&local_20,0x10,&local_c)`, return value unused); amd64 FUN_70002450 same, test is `flags>>9 & 1`, store at job+0x2c |
| 3 | Order in first call: strip byte, zeros, (leftover), poll, data | confirmed | both architectures, straight-line code |
| 4 | Width byte never read | confirmed, both architectures | i386 objdump: every `+0x1c` access is either the port record's event handle (esi = port), JOB_INFO_1.Status (GetJob buffer), or the single store 0x70001b3e. amd64 asm: the only `+0x2c` access in the whole file is the store at 0x70002512. This closes the report's open question 7 |
| 5 | Poll request `1B 41`, length 2 | confirmed | i386 0x70001616/0x7000161a `mov byte [ebp-4],0x1b` / `[ebp-3],0x41`, `push 2`; amd64 FUN_70002010 local_34=0x1b, local_33=0x41, length 2 |
| 6 | Read size 8, buf[0] zeroed before each read, any n != 0 accepted, 2000 ms budget (unsigned compare, `jb`), Sleep(100) | confirmed | i386 0x70001634 `mov ebx,0x7d0`, 0x70001646 `push 8`, 0x7000165c `push 0x64`; amd64 `1999 < uVar7` and `,8)` |
| 7 | Poll write failure, read failure or timeout = proceed and send data | confirmed | i386 FUN_700019e8: `if (FUN_700015f7()==0) break; return bVar2` with bVar2 == true at that point; amd64 `return bVar1` (true) on all three paths |
| 8 | 0x40 clear: string 5 with mask 0x40, Sleep(100), re-poll unbounded, Sleep(5000) once after recovery | confirmed | i386 pushes 5, 0x40 at 0x70001a27/29; amd64 `FUN_700013e0(param_1,0x40,5)`, `Sleep(5000)` guarded by the waited flag |
| 9 | 0x04 set: string 3 (mask 2), wait, return 0; tested before 0x10 | confirmed | i386 FUN_700019ae; amd64 `UVar9 = 3` branch precedes the 0x10 test |
| 10 | 0x10 set: string 4 (mask 2), wait, return 0 | confirmed | i386 pushes 4, 2 at 0x70001a7b; amd64 `UVar9 = 4` |
| 11 | No other status bit tested; only three string-loader call sites (ids 3, 4, 5) | confirmed | `grep 'call 0x7000130d'` in objdump: exactly three, with pushes (3,2), (5,0x40), (4,2). amd64 FUN_70002010/FUN_70001f00 contain no other test of the reply byte |
| 12 | Strings 1..6 text; ids 1, 2, 6 unreferenced | confirmed | pefile RT_STRING dump of both architectures; follows from 11 |
| 13 | `EOJTimeout` unreferenced | confirmed | string present at i386 0x70003048 / amd64 0x70004190; zero absolute-pointer occurrences in either file and zero RIP-relative displacements in amd64 .text resolving to it |
| 14 | Scanner table (16, 1B, A/E/P, B/C, D) including `pending = bpl - n + 1 + i` and `i += bpl` | confirmed | i386 objdump 0x700017d1..0x70001893 read instruction by instruction (`lea ebx,[ebx+ecx+1]` after `sub ebx,edi`; unsigned `jae` on `bpl+i` vs `n`); amd64 FUN_70001a20 is a clean `switch` with the same seven cases |
| 15 | Scanner dispatches on byte value without requiring a preceding ESC | confirmed | same code; there is no ESC-seen state, only `pending -= 1` |
| 16 | ESC D parameter split: bpl = -1, pending = 1; next call takes buf[0] as bpl and still forwards it | confirmed | i386 0x70001869-0x70001873; WritePort `if (bpl == -1 && len != 0) bpl = *buf` with no pointer advance |
| 17 | Leftover write uses `pending` as the count, unclamped | confirmed | both architectures pass job->pending directly as the length |
| 18 | Poll only when pending == 0 after the leftover step; lone trailing 1B gives pending = -1 and no poll | confirmed | `if (pending == 0)` exact-equality test in both; my simulation case D |
| 19 | Data forwarded in one underlying write per call, unchanged; scan covers only the bytes reported accepted | confirmed | one call `[port+0x30](hPort,buf,len,&n)` then `scan(buf,n)` |
| 20 | RESTART (0x800): data swallowed and reported written; preamble and polls still sent | confirmed | FUN_700016f9 returns `Status & 0x800` (1 if GetJob fails); it gates only the two data writes |
| 21 | DELETING (4) / DELETED (0x100), or GetJob failure: check returns 0, WritePort returns 0 with no message | confirmed | FUN_70001680; in WritePort `polled` is set so the error-3 path is skipped |
| 22 | Failed data write with no poll in this call is reported as string 3 by faking status byte 0x04 | confirmed | i386 0x70001c33 `lea eax,[ebp+0xf]; mov byte [ebp+0xf],4; call 0x700019ae`; amd64 `local_54[0] = 4; FUN_70001f00` |
| 23 | StartDocPort: `CreateEventW(NULL, FALSE, TRUE, "DYMO.SpoolerDeviceSync." + printer)`, wait 60000 ms, else 0xaa; no USB traffic; job flags `|= 0x201`, pending = bpl = 0 from zero-filled allocation | confirmed | i386 FUN_70001443. Nuance: if CreateEventW fails (NULL handle) the wait is skipped and the job proceeds unlocked |
| 24 | EndDocPort: underlying EndDocPort, SetJob command 7, ClosePrinter, SetEvent, CloseHandle; no write, no read | confirmed | i386 FUN_70001896 / FUN_70001d98 / FUN_70001d03 |
| 25 | ReadPort is a plain forward | confirmed by the table slot and the port-record offsets (+0x34); I did not re-read the 0x700015c6 body line by line | 
| 26 | wait_for_user: 60000 ms, Sleep(1000), RESTART returns, else clear + SetJob 5 | confirmed | i386 FUN_70001955 |
| 27 | post(): status = mask \| 0x400, pStatus = string, only if `(Status & mask) == 0`; DYMOAsyncUI notification | confirmed, with one nuance | FUN_70001283. The DymoSendAsyncUINotification call is inside the same `if`, so it is also skipped when the status bit is already set (the report reads as if it were unconditional). No wire relevance |
| 28 | 6000 vs 6500 monitor: 4 differing bytes | confirmed | `cmp -l`: i386 offsets 225, 305, 6277, 6329 (1-based); amd64 233, 313, 11653, 11705; last one is `0`/`5` (octal 60/65). Ghidra C identical after s/6500/6000/ |
| 29 | Port flag bit 0x40 "tested but never set" | unverifiable as stated (I confirmed the test in StartDocPort, did not search exhaustively for a store). No wire relevance |
| 30 | Meaning of the three bits (cassette present / general error / exit blocked) | inference, correctly labelled as such in the report; supported only by which string each triggers |
| 31 | "Consistent with prior-art capture = two spooler writes" | unverifiable from this DLL (correctly labelled INF) |

### Corrections

None that change a byte on the wire. Two wording points:

- The summary's "first byte ... before the first status poll" and "polls between spooler writes" are right, but note precisely: a poll is issued in every WritePort call in which `pending == 0` after the leftover step, including calls with zero remaining bytes, and is **followed by a write call even when zero bytes remain**.
- Row 27 above (UI notification is conditional).

### Behaviour the report did not spell out

1. **Unknown ESC letters suppress polling.** `1B` does `pending -= 1` and only A/B/C/D/E/P (or a `16`) put it back to >= 0. A stream containing `1B xx` with any other letter leaves pending negative (and each further such ESC makes it more negative) until the next recognised byte. INF: the render plug-in presumably never emits anything else; worth checking against the plug-in report, because if it does, the scanner's idea of the stream (and hence where polls land) is off.
2. **A `16` always resets pending to >= 0**, so a `16` arriving while pending is -1 (for example `1B 16`) hides the anomaly. Not expected in real streams.
3. **No input flush before a poll.** The monitor never drains the IN endpoint; whatever byte is first returned after `1B 41` is taken as the status. A Linux driver copying this should either drain first or accept the same risk. INF.
4. **The reply is a single read of up to 8 bytes**, not a loop collecting 8; the first non-empty read ends it.
5. **The 16 zeros are sent before any status is known** and regardless of job state (even for a job already flagged deleting/restarting).
6. **ESC A inside the plug-in stream** (if the plug-in emits one) is forwarded, and the monitor does **not** read the reply to it; only its own injected polls are followed by reads. Any such reply stays queued in the printer's IN pipe and would be consumed by the monitor's next poll (see 3). Whether the plug-in emits ESC A must come from the plug-in report.
7. OpenPortEx does not require the underlying EndDocPort to be non-null but EndDocPort calls it unconditionally. No wire relevance.

### Worked example (derived independently, then compared)

The monitor's input is the plug-in stream, which this DLL does not define. To exercise every scanner path I used an **illustrative** stream (not a real plug-in capture): width code `AA` (placeholder value), then
`1B 43 00 | 1B 44 00 | 16 16 | 1B 44 02 | 16 01 80 | 16 FF FF | 1B 44 00 | 16 16 | 1B 45`. Printer answers every poll with `40`.

Case A, one spooler write of all 25 bytes:

```
W 16: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
W  2: 1B 41
R  1: 40                      (read request size 8)
W 24: 1B 43 00 1B 44 00 16 16 1B 44 02 16 01 80 16 FF FF 1B 44 00 16 16 1B 45
```

Case B, split inside a raster line (first write ends `... 16 01`):

```
W 16: 00 x16
W  2: 1B 41      R 1: 40
W 13: 1B 43 00 1B 44 00 16 16 1B 44 02 16 01
W  1: 80                      (leftover, pending = 1)
W  2: 1B 41      R 1: 40
W 10: 16 FF FF 1B 44 00 16 16 1B 45
```

Case C, split between `1B 44` and its parameter:

```
W 16: 00 x16
W  2: 1B 41      R 1: 40
W 10: 1B 43 00 1B 44 00 16 16 1B 44
W  1: 02                      (leftover; also becomes bpl)
W  2: 1B 41      R 1: 40
W 13: 16 01 80 16 FF FF 1B 44 00 16 16 1B 45
```

Case D, first write ends with a lone `1B`:

```
W 16: 00 x16
W  2: 1B 41      R 1: 40
W  9: 1B 43 00 1B 44 00 16 16 1B
W 15: 44 02 16 01 80 16 FF FF 1B 44 00 16 16 1B 45      (no poll)
```

All four agree with the report's section 7 (cases A and B and its three sub-cases). The concatenated host-to-printer data is in every case `00 x16` + stream-without-first-byte, with `1B 41` inserted only at command boundaries.

### Overall

Safe to implement from for the monitor layer: wire stream = 16 zero bytes, then the render plug-in's output minus its first byte; optional `1B 41` polls at command boundaries, reply byte 0 must have 0x40 set and 0x04, 0x10 clear. What this report cannot supply, and the driver still needs from the plug-in report: the actual command stream, bytes per line, bit order, leaders/trailers, and the meaning of the stripped width byte (irrelevant on the wire).
