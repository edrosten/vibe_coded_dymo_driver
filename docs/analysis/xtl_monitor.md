# XTL language monitors: xtl300_mon.dll / xtl500_mon.dll

Static analysis only (Ghidra C + objdump/Ghidra asm, both architectures, plus pefile dumps of
data and resources). Nothing here is hardware-confirmed. Labels: **FACT** = the code literally
does this; **INFERENCE** = interpretation; **UNKNOWN**.

Source files: `Drivers/XTL/{i386,amd64}/xtl300_mon.dll`, `xtl500_mon.dll` from DYMO ID 1.6.180.
Version resource 1.0.0.202, "DYMO Industrial XTL 300/500 Language Monitor", Sanford L.P., (c) 2013.
Image base 0x70000000 in all four. Addresses below are `i386 / amd64`.

## 0. Headline

- The monitor does **not parse** the plug-in's stream at all. There is no state machine, no
  opcode recognition, no stripping or rewriting. (FACT)
- It **wraps** every WritePort buffer in a 7-byte transport header:
  `C3 | total length, 4 bytes big-endian, = payload + 7 | 60 | type`. (FACT)
- Types used: `10` = status request, `11` = print data (the plug-in's bytes), `01` = job cancel. (FACT for the values; names are INFERENCE)
- Before the first data of each job it sends one status request `C3 00 00 00 09 60 10 01 80`
  and reads up to 17 bytes; it uses reply bytes 9..16 (8 status bytes), and tests only the
  first three of them. (FACT)
- xtl300_mon and xtl500_mon contain **identical code and data**; they differ only in
  timestamps, checksum and the "300"/"500" digit in version strings. (FACT)

## 1. Monitor table

`InitializePrintMonitor` (0x70001a53 / 0x70002110; the only export) checks its registry-root
argument is a non-empty string (else SetLastError(87), NULL) and returns a static MONITOREX at
0x70003000 / 0x70004100. `dwMonitorSize` = 0x44 / 0x88 (17 pointers). (FACT)

| Slot | i386 | amd64 | Behaviour |
| --- | --- | --- | --- |
| EnumPorts | NULL | NULL | |
| OpenPort | NULL | NULL | |
| OpenPortEx | 0x70001414 | 0x700015e0 | see below |
| StartDocPort | 0x700014b8 | 0x700016e0 | section 5 |
| WritePort | 0x70001c51 | 0x70002920 | section 2 |
| ReadPort | 0x7000169a | 0x700019d0 | pure pass-through to the port monitor's ReadPort (no de-framing) |
| EndDocPort | 0x70001968 | 0x70001f10 | section 5 |
| ClosePort | 0x70001a0f | 0x700020b0 | clears "in doc" flag, calls port monitor ClosePort, frees port + job list |
| AddPort .. XcvClosePort (9 slots) | NULL | NULL | no GetPrinterDataFromPort, no SetPortTimeOuts, no Xcv |

OpenPortEx (FACT): requires the port monitor's OpenPort, StartDocPort, WritePort, ReadPort and
ClosePort to be non-NULL (else error 3007); rejects a port name already open (error 170);
allocates a 100-byte (i386) port object with magic 0x4F4A at +0, port name copy at +8, calls
the port monitor's OpenPort and stores its handle at +0x18, and copies the port monitor's whole
MONITOR (17 pointers) to +0x20. So on i386: +0x2c StartDocPort, +0x30 WritePort, +0x34 ReadPort,
+0x38 EndDocPort, +0x3c ClosePort. Other port fields: +0x10 flags (bit0 = document open),
+0x14 current job object, +0x1c sync event handle.

Job object (i386 offsets; allocated zeroed in StartDocPort): +0x04 next, +0x08 printer name ptr,
+0x0c spooler printer handle (OpenPrinterW), +0x10 JobId, +0x14 flags, +0x20/+0x24 unused
leftovers (see 2.3), +0x28 printer name.

Helper map:

| Purpose | i386 | amd64 |
| --- | --- | --- |
| hex-dump to stack buffer (debug leftover, output discarded) | 0x7000115e | (inlined/absent) |
| DYMOAsyncUI notification | 0x700011d9 | in 0x700013f0 |
| LoadString with `lmmonres.<lang>-<country>.dll` / `lmmonres.<lang>.dll` fallback to own resources | 0x70001216 | 0x700012a0 |
| set job status text + flag | 0x700012f8, 0x70001382 | 0x700013f0 |
| write-all loop over port WritePort | 0x700016cb | inlined |
| **send frame** | 0x7000170b | 0x70001a10 |
| **status request + read** | 0x70001776 | 0x70001b60 |
| job deleting/deleted? | 0x70001817 | 0x70001cd0 |
| job restart flag? | 0x70001890 | 0x70001d90 |
| set job Status, clear pStatus | 0x700018f0 | 0x70001e40 |
| wait for user after error | 0x70001a75 | 0x70002150 |
| final error test / set printing | 0x70001ace | 0x700023a0 |
| **pre-job status check** | 0x70001b0c | 0x700024c0 |

## 2. WritePort

### 2.1 Frame format (FACT; 0x7000170b / 0x70001a10)

Arguments on i386: EAX = port, ESI = payload length, stack = (payload ptr, out written count, type byte).

```
offset 0   C3
offset 1   (len+7) >> 24
offset 2   (len+7) >> 16
offset 3   (len+7) >> 8
offset 4   (len+7) & 0xFF        -> 32-bit big-endian, counts the 7 header bytes
offset 5   60
offset 6   type                  (10, 11 or 01 in this DLL)
offset 7.. payload, len bytes
```

- If len == 0 nothing is sent and the function reports success.
- The header and the payload are passed to the port monitor's WritePort as **two separate
  calls** (7 bytes, then len bytes), each retried in a loop until all bytes are accepted or the
  call returns FALSE. (FACT) On USB this is likely two bulk OUT transfers; whether the printer
  cares about transfer boundaries is UNKNOWN.
- The reported "written" count is the payload byte count only.
- No checksum, no trailer, no sequence number. (FACT)
- Meaning of C3 (magic) and 60 (constant, maybe a channel/class id) is INFERENCE/UNKNOWN; the
  monitor never varies them.

### 2.2 Logic (0x70001c51 / 0x70002920) (FACT)

```
WritePort(port, buf, cb, *written):
  *written = 0
  if port invalid: SetLastError(87); return FALSE
  job = port.job ; if job == NULL or buf == NULL: result = FALSE -> tail
  if job.flags & 0x400: job.flags &= ~0x400
  checked = false ; ok = TRUE
  if job.flags & 0x200:            # set by StartDocPort: first write of the job
      job.flags &= ~0x200
      ok = pre_job_status_check(port)      # section 3
      checked = true
      if ok: job.flags |= 0x400
  ...dead code on job+0x20 / job+0x24 (2.3)...
  if ok:
      if job_status_has(JOB_STATUS_RESTART 0x800):  # or GetJob failed
          n = cb ; ok = TRUE                         # data silently discarded
      else:
          ok = send_frame(type 0x11, buf, cb) ; n = payload bytes written
      *written += n
      if ok: return TRUE
  tail: if !checked: error_tail()   # 2.4
  return ok
```

- Each WritePort call becomes exactly one type-0x11 frame whose payload is the caller's whole
  buffer, unmodified. Frame boundaries therefore follow the spooler's WritePort chunking of the
  plug-in output (set outside this DLL: UNKNOWN sizes). INFERENCE: the printer must reassemble
  the plug-in stream across type-0x11 frames, so a re-implementation may choose its own chunk
  size, and a plug-in command may presumably straddle frames. Not verified.
- No buffering, no read-back, no interleaved status during data. (FACT)
- After a failed pre-job check the 0x200 flag is already cleared, so if the spooler calls
  WritePort again for the same job the data goes out without another check. (FACT)

### 2.3 Dead fields (FACT)

`job+0x24` is compared with -1 (then set to the first data byte) and `job+0x20` is treated as a
"remaining byte count" sent as its own 0x11 frame when > 0. Nothing in the DLL ever stores -1
or a positive value there (the job object is zero-filled), so neither path executes. Looks like
a remnant of an older monitor that parsed a preamble.

### 2.4 Error tail quirk (FACT)

If the write fails and no status check ran in this call, the code stores a byte 0x04 on the
stack and calls the "final error test" with a pointer to it; that routine tests byte **+2**
relative to the pointer, which on i386 is the second byte of the `cb` argument, not a status
byte. Effect: either string 3 is shown and the 60 s wait runs (if `(cb>>8)&7 == 7`), or the job
is set to PRINTING and resumed. This is a bug, not protocol.

## 3. Status query

### 3.1 Request (FACT; 0x70001776 / 0x70001b60)

Frame type 0x10, payload 2 bytes `01 80`:

```
write 7 bytes: C3 00 00 00 09 60 10
write 2 bytes: 01 80
```

(amd64 has the 7 header bytes as literals; i386 builds them through the generic framer. Same bytes.)

### 3.2 Reply read (FACT)

```
t0 = GetTickCount()
while GetTickCount() - t0 < 2000:
    n = 0
    if !port.ReadPort(h, buf, 17, &n): fail
    if n != 0: status[0..7] = buf[9..16]; success
    Sleep(100)
fail (timeout)
```

- One ReadPort of **17 (0x11) bytes** per attempt. Any non-zero byte count is accepted; the
  count is not compared with 17, and `buf` is not initialised, so a short reply is used as is.
- Reply bytes 0..8 are **never examined**: no magic, length, type or echo check. (FACT)
- INFERENCE: the reply is framed like the request: 7-byte header (`C3`, BE32 length = 0x11,
  `60`, type) + 2 bytes (probably echoing `01 80` or a response code) + 8 status bytes. 7+2+8 = 17
  matches the read size exactly. The actual values of reply bytes 0..8 are UNKNOWN.
- i386 then calls a hex-dump helper on the 8 bytes into a local buffer that is discarded
  (stripped debug logging).

### 3.3 Status byte tests (FACT for tests; meanings are INFERENCE from the string shown)

`s[i]` = reply byte `9+i`. Only s[0], s[1], s[2] are read; s[3..7] are copied and ignored.
Routine 0x70001b0c / 0x700024c0, evaluated in this order:

| # | Test | Action | String | INFERENCE |
| --- | --- | --- | --- | --- |
| 0 | job is DELETING (0x4) or DELETED (0x100), or GetJob fails | return FALSE, nothing sent | | |
| 1 | status request/read fails or times out | **return TRUE (print anyway)** | | |
| 2 | `((s[0]>>4)&3) == 1` or `== 3` (i.e. bit 4 of s[0] set), or `(s[0] & 0x0C) == 0x04` | job status PAPEROUT(0x40)+USER_INTERVENTION, Sleep(100), poll again, indefinitely | 5 "Please insert a tape cassette in the printer." | s[0] bits 5:4 and 3:2 = cassette state fields; exact encodings UNKNOWN |
| 3 | (passed 2) | if test 2 had fired before: Sleep(2000). Set job PRINTING(0x10), SetJob RESUME | | settle time after cassette insertion |
| 4 | `(s[0] & 0x03) == 0x02` | error path | 10 "Battery level is too low to print..." | s[0] bits 1:0 = battery state, 2 = too low |
| 5 | `(s[1] & 0x38) == 0x30` | error path | 4 "There is a label blocking the tape exit slot. Please remove it." | s[1] bits 5:3 = cutter/exit state, 6 = blocked |
| 6 | `(s[2] & 0x07) == 2` or `== 3` | Sleep(500), go back to test 0 (re-query), no message, no timeout | | s[2] bits 2:0 = printer state; 2 and 3 = busy (printing / stand-alone use?) |
| 7 | `(s[2] & 0x07) == 7` | error path | 3 "There was an error when printing..." | state 7 = error |
| 8 | otherwise | set job PRINTING, SetJob RESUME, return TRUE | | ready |

Error path (0x70001382 then 0x70001a75 / 0x700013f0 then 0x70002150): if the job does not
already have JOB_STATUS_ERROR (0x2), set Status = 0x2|0x400, pStatus = the string, Position = 0,
SetJob level 1; call `DymoSendAsyncUINotification(printerName, text)` from `DYMOAsyncUI.dll`.
Then poll once a second for up to 60 s: if the job becomes DELETING/DELETED or 60 s pass, set
Status = PRINTING and `SetJob(JOB_CONTROL_DELETE = 5)`; if the job gets JOB_STATUS_RESTART
(0x800), return without deleting. Either way the check returns FALSE, so WritePort returns FALSE.

### 3.4 String table (both DLLs, language 0x409) (FACT)

| ID | Text | Used by code? |
| --- | --- | --- |
| 1 | Printer Error | no |
| 2 | The label being printed does not match the tape size currently in the printer. ... | **no** |
| 3 | There was an error when printing. Please correct the error and then re-print your label. | yes: s[2]&7 == 7 |
| 4 | There is a label blocking the tape exit slot. Please remove it. | yes: s[1]&0x38 == 0x30 |
| 5 | Please insert a tape cassette in the printer. | yes: s[0] tests |
| 6 | The printer is currently being used as a stand-alone printer. Please wait until it becomes available... | **no** |
| 10 | Battery level is too low to print. Charge the battery and reprint the label. | yes: s[0]&3 == 2 |

The only LoadString call sites pass IDs 3, 4, 5, 10. So the monitor has **no label-size or
label-type mismatch check** and shows nothing for "busy"; it never learns the loaded cartridge
size. (FACT) Cartridge identity must be obtained by another request (DYMO ID's
XTLCommunicationLibrary); not in this DLL.

Not tested anywhere in this DLL: cover, cutter presence, jam other than test 5, error codes,
s[3..7]. UNKNOWN meaning.

## 4. Reply framing, acknowledgements, handshake

- The monitor reads from the printer in exactly one place (3.2). It reads nothing after data
  frames, after the last frame, or after the cancel frame. No ACK handling, no checksum. (FACT)
- No lock/unlock or session open/close bytes are sent to the printer. (FACT) The only "lock" is
  host-side: the named event in section 5.
- Whether the printer emits unsolicited or acknowledgement data that simply goes unread is UNKNOWN.

## 5. StartDocPort / EndDocPort

StartDocPort (0x700014b8 / 0x700016e0) (FACT):
1. Validate (port magic, printer name non-empty, DocInfo non-NULL) else error 87; Level must be 1 else error 124; port already in a document -> error 170 (ERROR_BUSY).
2. Build name = `"DYMO.DeviceSync."` + printer name (string at 0x7000113c / 0x70001250, pointer at 0x70003060 / 0x700041a8; Ghidra renders the dots as underscores). `CreateEventW` with a NULL-DACL security descriptor (InitializeSecurityDescriptor + SetSecurityDescriptorDacl(present, NULL)), auto-reset, initially signalled. Handle in port+0x1c.
3. `WaitForSingleObject(event, 60000)`; on anything but success: CloseHandle, error 170. INFERENCE: this is a cross-process mutex shared with DYMO's direct-communication code so that status/file traffic and print jobs do not interleave. No user of the name was found in the ILSpy output by grep; the Rhino monitors also reference a "DeviceSync" string (Ghidra label only; exact text not compared here).
4. Allocate job object, `OpenPrinterW(printer name)`, set port flag bit0, call the port monitor's StartDocPort(hPort, printer, JobId, 1, DocInfo). On success job.flags |= 0x201, store JobId, link job. (`if port.flags & 0x40 then job.flags |= 0x20`: nothing sets 0x40; dead.) On failure free, SetEvent, CloseHandle.
5. **No bytes are sent to the printer.**

EndDocPort (0x70001968 / 0x70001f10) (FACT):
1. If the job is DELETING or DELETED (or GetJob fails): send frame type **0x01**, payload 7 bytes
   `01 61 04 j0 j1 j2 j3` where j0..j3 = the Windows spooler JobId, **little-endian** (bytes copied from job+0x10..+0x13 in memory order). On the wire:
   `C3 00 00 00 0E 60 01` then `01 61 04 j0 j1 j2 j3`. INFERENCE: "cancel job <id>" with `04` a parameter length. The id presumably has to match a job id the plug-in put in its job header (check against the plug-in report). No reply is read.
2. Call port monitor EndDocPort.
3. `SetJob(JOB_CONTROL_LAST_PAGE_EJECTED = 7)` on the job and free it (0x70001edc / 0x70002bf0).
4. Clear port flag bit0; SetEvent + CloseHandle on the sync event.

There is **no wait for job completion**, no end-of-job status poll, and no end-of-job bytes on a
normal job. The UTF-16 string `EOJTimeout` sits in .data (0x70003048 / 0x70004190) but has no
code reference: the setting is not implemented. (FACT)

## 6. Timing constants (FACT)

| Value | Where | Purpose |
| --- | --- | --- |
| 60000 ms | StartDocPort | wait for the DYMO.DeviceSync event |
| 2000 ms | status read | overall reply timeout |
| 100 ms | status read | sleep between empty reads |
| 100 ms | pre-job check | re-poll interval while "insert cassette" |
| 2000 ms | pre-job check | one-off delay after cassette becomes present |
| 500 ms | pre-job check | re-poll interval while s[2]&7 is 2 or 3 |
| 60000 ms / 1000 ms | error wait | time the user has to delete/restart; poll interval |

Loops with no timeout: "insert cassette" (test 2) and "busy" (test 6); both exit only on job
deletion, status change, or status I/O failure (which counts as OK).

## 7. 300 vs 500

Byte comparison of the raw files: 8 differing bytes per architecture: PE timestamp (2 places),
checksum (2 bytes), and the digit 3/5 in the debug path and three version-resource strings.
`.text` and `.data` are otherwise identical; the Ghidra C output diffs empty. There is **no
protocol difference in the monitor**. (FACT)

## 8. Wire dialogue for a normal one-page job

W = write to the USB port monitor, R = read. All FACT except reply contents.

```
StartDocPort:            (nothing on the wire)
first WritePort(buf1, n1):
  W  C3 00 00 00 09 60 10                      # 7 bytes
  W  01 80                                     # 2 bytes
  R  up to 17 bytes, retried every 100 ms for up to 2 s until a read returns >0 bytes
       expected (INFERENCE): 7-byte header + 2 bytes + 8 status bytes s[0..7]
       required for "go": bit4 of s[0] clear, (s[0]&0x0C)!=0x04, (s[0]&3)!=2,
                          (s[1]&0x38)!=0x30, (s[2]&7) not in {2,3,7}
       a timeout or read failure also means "go"
  W  C3 <BE32 n1+7> 60 11                      # 7 bytes
  W  buf1                                      # n1 bytes of plug-in output, unmodified
each later WritePort(bufk, nk):
  W  C3 <BE32 nk+7> 60 11
  W  bufk
EndDocPort:              (nothing on the wire; no read)
  only if the job was cancelled in the spooler:
  W  C3 00 00 00 0E 60 01
  W  01 61 04 <JobId LE32>
```

## 9. Open questions

- Contents of reply bytes 0..8, and whether a short read can split the 17-byte reply.
- Full meaning of the 8 status bytes beyond the five fields tested; s[3..7] entirely.
- Whether the printer needs header and payload in separate USB transfers, or tolerates one write; maximum frame size.
- Whether plug-in commands may straddle type-0x11 frames (assumed yes).
- Whether the cancel JobId must match an id inside the plug-in's job header.
- Whether the printer sends anything after data that this monitor leaves unread.
- How cartridge size/type is read (not in this DLL).

## Independent verification

Second pass by a different reader, 2027-01-01. Static analysis only; nothing is hardware-confirmed.
Method: each claim was re-derived from the i386 objdump listing (`objdump/xtl300_mon.i386.asm`),
cross-checked against the amd64 Ghidra C (`ghidra/amd64/xtl300_mon.dll.c`), and data was re-read
from the raw DLLs with pefile (scripts in `/tmp/claude-1000/s/455369131167/scratchpad/re/xtl_mon_verify/`).

### Verdicts

| # | Claim | Verdict | Evidence |
| --- | --- | --- | --- |
| 1 | Frame header `C3`, BE32(payload+7), `60`, type | confirmed | i386 0x70001726-0x70001757: `lea eax,[esi+7]`; bytes stored at ebp-8..ebp-2 = C3, >>24, >>16, >>8, al, 60, type; 7 bytes pushed. amd64 FUN_70001a10 identical. |
| 2 | Header and payload are two separate port WritePort calls, each looped until complete | confirmed | i386 two calls to 0x700016cb (0x7000175b with length 7, 0x7000176b with ESI); the only `call [edi+0x30]` in the DLL is at 0x700016f5. amd64 has the loops inlined (0x70001ad3, 0x70001b0e). |
| 3 | Zero-length payload sends nothing and returns TRUE | confirmed | i386 0x7000171d-0x70001724; amd64 `if (param_3 == 0) iVar1 = 1`. |
| 4 | Status request = type 0x10, payload `01 80` | confirmed | i386 0x70001781-0x70001799 (push 0x10; ESI=2; bytes 01, 80). amd64 FUN_70001b60 literal header `C3 00 00 00 09 60 10`, payload `01 80`. |
| 5 | Reply: ReadPort of 0x11 bytes, any count > 0 accepted, status = buf[9..16] | confirmed | i386: buffer at ebp-0x20, size 0x11; copies dwords at ebp-0x17 and ebp-0x13 (= buf+9, buf+13). amd64: buffer `local_40[9]` then 8-byte `local_37`. No compare on bytes 0..8 in either build. |
| 6 | 2000 ms overall, Sleep(100) after an empty read; read failure or timeout returns 0 | confirmed | i386 0x700017b4 (0x7d0), 0x700017dc (0x64); amd64 `1999 < elapsed`, Sleep(100). |
| 7 | Status helper returning 0 (write fail, read fail, timeout) means "print anyway" | confirmed | i386 0x70001b40-0x70001b42 jumps to the exit with EDI = 1; amd64 `return bVar1` with bVar1 true. |
| 8 | Cassette test: bit 4 of s[0] set, or (s[0]&0x0C)==4 -> string 5, flag 0x40, Sleep(100), re-query | confirmed | i386 0x70001b48-0x70001b69, 0x70001c05 (push 5, push 0x40, Sleep 0x64, waited=1, jmp 0x70001b1b). amd64 lines 830-835. |
| 9 | Sleep(2000) once after the cassette wait ends | confirmed | i386 0x70001b6f-0x70001b7a; flag cleared at `mov [esp+0x10],ebp`. |
| 10 | (s[0]&3)==2 -> string 10; (s[1]&0x38)==0x30 -> string 4; (s[2]&7) in {2,3} -> Sleep(500), re-query; (s[2]&7)==7 -> string 3 | confirmed | i386 `and bl,3; cmp bl,2`; `[esp+0x15] & 0x38 == 0x30`; `[esp+0x16] & 7` vs 2, 3 (Sleep 0x1f4); 0x70001ace `[eax+2]&7 == 7`. amd64 lines 844-913 identical. |
| 11 | s[3..7] never read | confirmed | Only [esp+0x14], [esp+0x15], [esp+0x16] are loaded. |
| 12 | Data frame: type 0x11, payload = caller's buffer and length unmodified, one frame per WritePort | confirmed | i386 0x70001d47-0x70001d55 (ESI = cb, push 0x11, push buf). amd64 line 1023. |
| 13 | Status check once per job, gated by job flag 0x200 set in StartDocPort and cleared before the check | confirmed | i386 0x70001c9e-0x70001cad; StartDocPort `|= 0x201` in both builds. |
| 14 | JOB_STATUS_RESTART (or GetJob failure) -> data discarded, reported as written | confirmed | i386 0x70001d2c-0x70001d45, helper 0x70001890. |
| 15 | Cancel frame `C3 00 00 00 0E 60 01` + `01 61 04` + JobId LE32, only when job is DELETING/DELETED or GetJob fails, sent before the port monitor's EndDocPort, no read | confirmed | i386 0x70001992-0x700019c4 (bytes at ebp-8: 01, 61, 04, job+0x10..+0x13; ESI=7; type 1). amd64 FUN_70001f10 literal header and 7-byte payload. job+0x10 / +0x20 is StartDocPort's JobId argument in both builds. |
| 16 | StartDocPort writes nothing to the printer | confirmed | No path from StartDocPort to the write helper; only `call [esi+0x2c]` (port StartDocPort). |
| 17 | Event `DYMO.DeviceSync.<printer>`: CreateEventW(sa with NULL DACL, manual=0, initial=1), wait 60000 ms, else error 170 | confirmed | Both builds; UTF-16 string at 0x7000113c / 0x70001250 read with pefile. If CreateEventW returns NULL the job proceeds without the lock. |
| 18 | EndDocPort sends nothing on a normal job and does not wait | confirmed | Only the conditional cancel frame; then port EndDocPort, SetJob(7), SetEvent, CloseHandle. |
| 19 | `EOJTimeout` unreferenced | confirmed | No absolute reference to 0x70003048 in the i386 image, none to 0x70004190 in the amd64 listing, and neither build imports any registry function. |
| 20 | ReadPort is a pure pass-through | confirmed | i386 0x7000169a-0x700016c8; amd64 FUN_700019d0 (tail jump). |
| 21 | MONITOREX table contents | confirmed | pefile: size 0x44 / 0x88; slots 3..8 = OpenPortEx, StartDocPort, WritePort, ReadPort, EndDocPort, ClosePort; all others NULL. |
| 22 | String table IDs 1-6, 10; only 3, 4, 5, 10 are loaded | confirmed | pefile resource dump; the only callers of 0x70001382 push (0x40,5), (2,10), (2,4), (2,3). |
| 23 | No cartridge size/type check in the monitor | confirmed | Follows from 11 and 22. |
| 24 | 300 and 500 monitors differ in 8 bytes per architecture (timestamp x2, checksum x2 bytes, digit 3/5 x4) | confirmed | Raw compare: i386 offsets 0xe8, 0x138, 0x139, 0x1a14, 0x1a45, 0x1fc4, 0x20de, 0x2156; amd64 0xe0, 0x130, 0x131, 0x32c4, 0x32f5, 0x3bc4, 0x3cde, 0x3d56. |
| 25 | Error tail quirk tests byte 1 of `cb` | confirmed | i386 `lea eax,[ebp+0xf]`, helper reads [eax+2] = [ebp+0x11]. Host-side bug, not protocol. |
| 26 | Reply layout "7-byte header + 2 bytes + 8 status bytes" | unverifiable | Nothing in the monitor looks at bytes 0..8. Correctly labelled as inference in the report. |
| 27 | Meanings of the status fields (cassette, battery, exit slot, busy, error) | unverifiable | Only the string shown is known. "Busy" for states 2 and 3 has no string at all. |
| 28 | "No user of the DeviceSync name was found" (section 5 and open question 9) | refuted | See corrections. |
| 29 | Hex-dump helper 0x7000115e output is discarded | unverifiable | Not traced; not protocol-relevant. |

### Corrections

1. **DeviceSync has a second user.** `XTLCommunicationLibrary.dll` (in the DYMO ID bundle) contains
   the UTF-16 string `DYMO.DeviceSync.` at file offset 0x3bfde, immediately followed by an
   `InitializeSecurity...` string. It sits in the native data of the mixed-mode DLL, which is why a
   grep of the ILSpy output misses it. So the inferred purpose (serialise spooler jobs against DYMO
   ID's direct communication) is supported by a second binary. It is still host-side only and has
   no wire effect. (`RhinoComLibrary.dll` has `DYMO.SpoolerDeviceSync.%s`, a different name.)
2. **UI notification happens once, not per poll.** In 0x700012f8 the SetJob and the
   DymoSendAsyncUINotification call are both inside the "flag not already set" branch
   (`test [esi+0x1c],ebx; jne` skips both). Host-side only.
3. No byte, length, order or bit-test error was found in the report. Every wire-level statement
   in sections 2, 3, 5 and 8 matches both architectures.

### Additions (behaviour the report did not state)

- The 8 status bytes are zeroed before every query (i386 0x70001b1b-0x70001b22). On a short
  read (1..16 bytes) the untouched tail of the 17-byte stack buffer is used, so a partial reply
  is evaluated on garbage. A Linux driver should read until it has 17 bytes.
- Every re-poll (cassette wait, busy wait) sends a fresh request without draining any late reply
  to the previous one. The monitor assumes one reply per request, arriving within 2 s.
- The two payloads share a shape: `01 80` and `01 61 04 <4 bytes>`. INFERENCE: payload = `01`,
  command byte, then optional length byte and data. If so the reply's bytes 7..8 may be a
  similar 2-byte prefix. Not verifiable here.
- `XTLCommunicationLibrary`'s native `PrinterStatus` type (ILSpy: `dymo.rcl/PrinterStatus.cs`)
  declares these enums in this order: power_status, cassette_door_status, cassette_presence,
  TPH_status, cutter_status, label_status, cassette_memory_status, print_status,
  external_power_status, battery_status, charging_status, operating_status. INFERENCE (weak,
  order only): the monitor's fields may map as s[0] bits 1:0 power, 3:2 cassette door, 5:4
  cassette presence; s[1] bits 5:3 label status; s[2] bits 2:0 print status. If that holds,
  "insert cassette" also fires on door state 1, and cassette_memory_status is where cartridge
  identity would start. The native code of that library was not decompiled in this pass.
- A WritePort with cb = 0 on the first call still runs the status check and consumes the
  once-per-job flag, then sends no frame.
- The cancel frame's result is ignored, and the cancel is sent before the port monitor's
  EndDocPort.
- Anything that reads through the spooler's ReadPort gets raw bytes including whatever framing
  the printer uses, since the monitor does no de-framing.

### Independent worked example

One-page job, plug-in output delivered in two WritePort calls: buf1 = 4096 bytes, buf2 = 5 bytes
`AA BB CC DD EE` (placeholders; real content comes from xtl300.dll). W = write, R = read.

```
StartDocPort                       nothing on the wire
WritePort #1 (4096 bytes)
  W  C3 00 00 00 09 60 10          7 bytes
  W  01 80                         2 bytes
  R  17 bytes requested: xx xx xx xx xx xx xx xx xx s0 s1 s2 s3 s4 s5 s6 s7
       bytes 0..8 not checked (values unknown)
       go if (s0 & 0x10)==0 and (s0 & 0x0C)!=0x04 and (s0 & 0x03)!=0x02
             and (s1 & 0x38)!=0x30 and (s2 & 0x07) not in {2,3,7}
       e.g. s0..s7 all 00 passes. No reply within 2 s also passes.
  W  C3 00 00 10 07 60 11          7 bytes (0x1000 + 7 = 0x00001007)
  W  <4096 bytes of buf1>
WritePort #2 (5 bytes)
  W  C3 00 00 00 0C 60 11          7 bytes (5 + 7 = 0x0C)
  W  AA BB CC DD EE
EndDocPort                         nothing on the wire, no read
  only if the job was deleted, e.g. JobId 18 (0x12):
  W  C3 00 00 00 0E 60 01
  W  01 61 04 12 00 00 00
```

This matches section 8 of the report byte for byte.

### Overall

The report is accurate for the monitor layer and can be implemented from. Remaining risk is not
in the report but in what the monitor cannot tell us: the reply's first 9 bytes, the meaning of
most status bits, whether header and payload may share one USB transfer, and the maximum frame
size. The payload of the type-0x11 frames must come from the xtl300.dll plug-in report.
