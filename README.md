# soem_vendor

[![Humble](https://github.com/Duatic/soem_vendor/raw/badges/humble.svg)](https://github.com/Duatic/soem_vendor/actions/workflows/ci.yml)
[![Jazzy](https://github.com/Duatic/soem_vendor/raw/badges/jazzy.svg)](https://github.com/Duatic/soem_vendor/actions/workflows/ci.yml)
[![Kilted](https://github.com/Duatic/soem_vendor/raw/badges/kilted.svg)](https://github.com/Duatic/soem_vendor/actions/workflows/ci.yml)
[![Lyrical](https://github.com/Duatic/soem_vendor/raw/badges/lyrical.svg)](https://github.com/Duatic/soem_vendor/actions/workflows/ci.yml)
[![Rolling](https://github.com/Duatic/soem_vendor/raw/badges/rolling.svg)](https://github.com/Duatic/soem_vendor/actions/workflows/ci.yml)

ROS2 packaging for the Simple Open EtherCAT Master Library [(SOEM)](https://github.com/OpenEtherCATsociety/SOEM)


The upstream library is fetched with `FetchContent` from the SOEM repository at the `v1.4.0` commit (`abbf0d4`) and packaged in a ROS compatible way.

The patches in `patches/` are applied on top of that commit:

- `0001-fix-nicdrv-match-replies-to-their-request-and-tag-index-reuse.patch`: SOEM matched a reply to its request by the 8-bit frame index alone and reused the index after a timeout, so a late reply could be copied into another process data segment. The patch sends a generation in the upper bits of the index, stores a frame only if its datagram headers match the request, and drops queued late replies before an index is reused. It changes the Linux network layer only. In redundant (two port) mode the header check is off, because the primary socket receives the secondary dummy frame as a reply.
- `0002-fix-foe-repair-busy-empty-file-and-error-reporting.patch`: SOEM's FoE transfers (`ethercatfoe.c`) ended wrongly in several cases: a write of an empty file sent no data packet, a busy answer ended a write as a success with a truncated file, a read detected its last packet with the wrong mailbox size and did not check the packet length, a packet number mismatch was reported as buffer too small, a file not found error was not recognised on read, a receive that consumed an emergency or mailbox error ended the transfer as a timeout, and a mailbox write waited only 20 ms and was never repeated. The patch fixes these (a write is repeated up to 3 times with the same mailbox counter, which a drive that already has it ignores) and adds `ecx_FOEread_ex()` and `ecx_FOEwrite_ex()`, which also return the drive's FoE error code and text, the last packet and the bytes transferred in an `ec_FOEresultt`. `ecx_FOEread()` and `ecx_FOEwrite()` keep their signature and return values.
- `0003-feat-nicdrv-serialise-datagrams-through-per-port-bus-lock-hooks.patch`: threads sharing a port could put frames on the bus at the same time, so a mailbox datagram could be in flight during a process data exchange. The patch adds `ecx_setbuslock()`, which registers a lock and an unlock function for a port (at most 8 ports per process). `ecx_srconfirm()` holds the lock for each attempt (send and wait) and takes it anew for a retry, and `ecx_getindex()` drains late replies under it. The caller holds it from `ecx_send_processdata()` until `ecx_receive_processdata()` returns, and since `ecx_send_processdata()` calls `ecx_getindex()`, the lock must be recursive. While a port has hooks, one attempt waits at most 500 us for its reply, so a lost frame does not hold the bus for `EC_TIMEOUTRET`. The hooks are kept outside `ecx_portt`, whose layout is unchanged; ports without hooks behave as before. Linux only.

# Licensing

This package is licensed under BSD 3-Clause [license](./LICENSE).\
SOEM itself is [licensed](https://github.com/OpenEtherCATsociety/SOEM/blob/v1.4.0/LICENSE) under GPLv2 with an exception for static and dynamic linking.
__NOTE:__ This is only true until version `1.4.0` of SOEM. With version `2.0.0` SOEM is now licensed under GPLv3. Therefore this package uses version `1.4.0`

# Quirks

In the CMakeList we prefix the include statements for all SOEM headers in the export headers with `soem_vendor`. Otherwise compilation of downstream packages will fail.

__Background:__ The reason this workaround is needed is that SOEM does not package its headers into a project specific subfolder as you'd expect it from most modern cmake and ROS packages. When you access SOEM from your project you would want to write statements such as:

```
#include <soem_vendor/a_soem_header.h>
```

On the contrary the headers themselves directly include each other:

```
#include <a_soem_header.h>
```

Without adding the `soem_vendor` include directory to your CMakeLists the compilation will fail because the headers are not found. With this workaround this step is not needed anymore and allows you to write a default ROS2 CMakeLists.txt.
