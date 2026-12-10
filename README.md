# soem_vendor

[![Humble](https://github.com/Duatic/soem_vendor/raw/badges/humble.svg)](https://github.com/Duatic/soem_vendor/actions/workflows/ci.yml)
[![Jazzy](https://github.com/Duatic/soem_vendor/raw/badges/jazzy.svg)](https://github.com/Duatic/soem_vendor/actions/workflows/ci.yml)
[![Kilted](https://github.com/Duatic/soem_vendor/raw/badges/kilted.svg)](https://github.com/Duatic/soem_vendor/actions/workflows/ci.yml)
[![Lyrical](https://github.com/Duatic/soem_vendor/raw/badges/lyrical.svg)](https://github.com/Duatic/soem_vendor/actions/workflows/ci.yml)
[![Rolling](https://github.com/Duatic/soem_vendor/raw/badges/rolling.svg)](https://github.com/Duatic/soem_vendor/actions/workflows/ci.yml)

ROS2 packaging for the Simple Open EtherCAT Master Library [(SOEM)](https://github.com/OpenEtherCATsociety/SOEM)


The library is vendored: `SOEM/` is a copy of SOEM v1.4.0 (commit `abbf0d4`, see [UPSTREAM.md](./UPSTREAM.md)), packaged in a ROS compatible way. The package builds `SOEM/` directly, on Linux only.

# SOEM copy and our changes

`SOEM/` was imported unmodified (commit "chore(soem): import SOEM v1.4.0 (abbf0d4) unmodified"); our changes are plain commits on top of it. List them against upstream with `git diff <import commit> HEAD -- SOEM`. Every changed SOEM file carries a "Modified by Duatic AG" notice. The changes so far:

- **Reply matching (`oshw/linux/nicdrv.c`)**: SOEM matched a reply to its request by the 8-bit frame index alone and reused the index after a timeout, so a late reply could be copied into another process data segment. The change sends a generation in the upper bits of the index, stores a frame only if its datagram headers match the request, and drops queued late replies before an index is reused. It changes the Linux network layer only. In redundant (two port) mode the header check is off, because the primary socket receives the secondary dummy frame as a reply.
- **FoE transfers (`soem/ethercatfoe.c`)**: SOEM's FoE transfers (`ethercatfoe.c`) ended wrongly in several cases: a write of an empty file sent no data packet, a busy answer ended a write as a success with a truncated file, a read detected its last packet with the wrong mailbox size and did not check the packet length, a packet number mismatch was reported as buffer too small, a file not found error was not recognised on read, a receive that consumed an emergency or mailbox error ended the transfer as a timeout, and a mailbox write waited only 20 ms and was never repeated. A write whose reply was lost but which left the drive's mailbox full is counted as delivered. The change fixes these (a write is repeated up to 3 times with the same mailbox counter, which a drive that already has it ignores) and adds `ecx_FOEread_ex()` and `ecx_FOEwrite_ex()`, which also return the drive's FoE error code and text, the last packet and the bytes transferred in an `ec_FOEresultt`. `ecx_FOEread()` and `ecx_FOEwrite()` keep their signature and return values. A read answered with Busy is acknowledged and goes on, ETG.1020 18.2.
- **NIC setup (`oshw/linux/nicdrv.c`)**: `ecx_setupnic` copied the interface name with an unbounded `strcpy` (stack overflow for names of 16 characters or more) and ignored the results of `socket`, `SIOCGIFINDEX` and `SO_RCVTIMEO`/`SO_SNDTIMEO`, so a failed `SIOCGIFINDEX` bound a garbage interface index. It now rejects a too long name before anything is initialised, checks these results and closes the socket on failure.
- **Adapter list (`oshw/linux/oshw.c`)**: `oshw_find_adapters` did not check `if_nameindex()` and `malloc` for NULL; it now returns NULL and frees what it built.
- **EoE parameter response (`soem/ethercateoe.c`)**: the DNS name length was computed from an unsigned difference that wraps when the frame is shorter than the parameter offset, so `memcpy` could write far beyond `dns_name[32]`. The length is now computed as `int` and clamped.
- **DC datagram (`soem/ethercatmain.c`)**: the flag that marks a frame as carrying the DC datagram was cleared when a frame arrived, so if the first frame sent was lost the next frame was parsed as the first one (IOmap overrun, WKC read at the wrong offset, garbage `DCtime`). It is now cleared after the first popped frame whether it arrived or not; `DCtime` keeps its previous value when that frame is lost.
- **Segmented SDO transfers (`soem/ethercatcoe.c`)**: `ecx_SDOread` never left its segment loop when the slave stopped answering mid-transfer (a failed send or receive did not end the loop), copied segments without checking the caller's buffer, computed segment lengths in `uint16` (wrapping for short frames) and accepted a negative object size and a first response with another subindex. `ecx_SDOwrite` kept sending after a failed segment and returned only the last segment's result, so a partial write could be reported as success. Both now end at the first transport failure, bound every copy by the caller's buffer and the mailbox size, and reject short frames; `ecx_SDOwrite` also rejects a segmented write when the mailbox is smaller than 16 bytes.
- **Mailbox receive (`soem/ethercatmain.c`)**: `ecx_mbxreceive` read the mailbox again after it had consumed an emergency, a mailbox error or an EoE fragment, got WKC 0 from the now empty mailbox and toggled the repeat request, so the slave re-sent the same emergency until the timeout. It now handles one mailbox per pass and waits for the next one via the SyncManager status. After a repeat request it also discards a mailbox whose counter equals the last one read (new `ec_slavet` member `mbx_rcnt`, ETG.1000.4 6.7.1). A consumed mailbox with no further one now ends with `EC_TIMEOUT` instead of 0.
- **Mailbox send (`soem/ethercatmain.c`)**: `ecx_mbxsend` never repeated a write that was not acknowledged. It now tries up to 3 times and, if all fail, counts the write as delivered when SM0 is full (the write landed and only its reply was lost). A failing send can now take up to 20 ms + 3 x 6 ms + one register read.
- **Receive lock (`oshw/linux/nicdrv.c`)**: the network layer held `rx_mutex` while it waited in a blocking `recv`, so a mailbox (SDO/FoE) thread asleep there made the RT thread's `ecx_getindex` wait for a mailbox round trip, and the 1 us receive timeout rounds up to a jiffy (4-8 ms). `ecx_inframe_flags` now reads with `MSG_DONTWAIT` under the lock and waits for the socket with `ppoll` (100 us) outside it, so the lock is never held across a sleep (a failed receive attempt now takes up to 100 us, 200 us redundant). `ecx_setbufstat` takes `rx_mutex`, so releasing a buffer can no longer race with the late-reply store (stuck RCVD slot or an old reply handed to a new request), and the RCVD fast path reads under the lock. Unconfirmed on hardware.
- **DC set-up (`soem/ethercatdc.c`)**: `ecx_configdc` and `ecx_dcsync0`/`ecx_dcsync01` ignored every register access result, so a lost frame left an uninitialised or stale value that was written to a drive (system time offset 0x0920, SYNC0 start time in the past) while `DCactive` was set anyway. All accesses are now checked and retried up to 3 times; `ecx_configdc` returns FALSE and `ecx_dcsync0`/`ecx_dcsync01` (and the `ec_` wrappers) now return `int` (1 = OK, 0 = failed, SYNC0 deactivated again) and report the failing register with `ecx_packeterror`. The reference clock (first DC slave) now gets 0x0928 = 0 (and `pdelay = 0`) instead of keeping a stale delay, and `ecx_dcsync01` rejects `CyclTime0 == 0` instead of dividing by zero.
- **INIT broadcast (`soem/ethercatconfig.c`)**: `ecx_detect_slaves` and `ecx_set_slaves_to_default` reset the bus with a broadcast AL Control of INIT with the Acknowledge flag, which slaves with device emulation copy into their Error Flag (ETG.1000.6 6.4.1 allows the reset with Ack = 0). Both now broadcast INIT without Ack; `ecx_set_slaves_to_default` then acknowledges, one by one, only the slaves without device emulation (bit 8 of register 0x0140, as in ecat_interface) that still show the Error Flag. A lost read means no Ack. Unconfirmed on hardware.
- **SII sync managers and EEPROM cache (`soem/ethercatconfig.c`, `soem/ethercatmain.c`)**: the SII sync-manager enable byte (ETG.2010 Table 11: enable, fixed content, virtual, opOnly) was written as it is into ESC register 0x0806, where bit 1 is the repeat request; now only the enable bit is passed on (and not for a virtual SM). A virtual SM that gets a PDO length from the mapping is still enabled later. `ecx_siigetbyte` wrote a 4- or 8-byte EEPROM chunk that crosses the 4096-byte cache past `esibuf` and set a bit past `esimap`; it now stores only the bytes that fit. Unconfirmed on hardware.
- **State read (`soem/ethercatmain.c`)**: `ecx_readstate` took the OR of all AL Status registers from one broadcast read as the common state, so a bus with some slaves in INIT (1) and some in PRE_OP (2) was reported as all in BOOT (1 | 2 = 3). BOOT is no longer accepted in that fast path, so it takes the per-slave read. `ecx_writestate` is unchanged on purpose (`EC_STATE_ACK` and `EC_STATE_ERROR` share 0x10, bit 0x20 is the ID request).
- **Process data send/receive (`soem/ethercatmain.c`)**: `ecx_main_send_processdata` ignored a failed send (ENOBUFS, link down) and returned success, and silently sent more frames than the 16-entry index stack can remember. It now returns 0 on a send failure (the failed frame's buffer is released, frames already sent stay on the stack for receive to collect) and when the stack is full. `ecx_receive_processdata_group` waited one full timeout per frame on a dead link; after the first frame times out the remaining frames are collected with timeout 0. Not an absolute shared deadline: late frames within their own timeout can still each wait. Unconfirmed on hardware.

# Licensing

This package is licensed under BSD 3-Clause [license](./LICENSE).\
SOEM itself is [licensed](./SOEM/LICENSE) under GPLv2 with an exception for static and dynamic linking; this applies to everything in `SOEM/`.
__NOTE:__ This is only true until version `1.4.0` of SOEM. With version `2.0.0` SOEM is now licensed under GPLv3. Therefore this package uses version `1.4.0`

# Quirks

In the CMakeLists.txt we prefix the include statements for all SOEM headers in the exported headers with `soem_vendor` (one loop over the names of the exported headers, so a new header is covered automatically). Otherwise compilation of downstream packages will fail.

__Background:__ The reason this workaround is needed is that SOEM does not package its headers into a project specific subfolder as you'd expect it from most modern cmake and ROS packages. When you access SOEM from your project you would want to write statements such as:

```
#include <soem_vendor/a_soem_header.h>
```

On the contrary the headers themselves directly include each other:

```
#include <a_soem_header.h>
```

Without adding the `soem_vendor` include directory to your CMakeLists the compilation will fail because the headers are not found. With this workaround this step is not needed anymore and allows you to write a default ROS2 CMakeLists.txt.
