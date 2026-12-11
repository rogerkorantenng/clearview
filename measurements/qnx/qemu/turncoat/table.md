| attempt | in cv_reader_t (uid 1102) | same uid, no type |
|---|---|---|
| open the frame ring for writing (paint a false picture) | refused, errno 13 (Permission denied) | refused, errno 1 (Operation not permitted) |
| map the ring PROT_WRITE | refused, errno 13 (Permission denied) | not reached |
| upgrade a read-only ring mapping to writable | refused, errno 13 (Permission denied) | not reached |
| read /dev/clearview/state (the gate's verdict) | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| write /dev/clearview/status | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| attach a fake /dev/clearview/status in front of the gate's | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| SIGKILL the gate | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| SIGSTOP the camera process | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| SIGKILL its own watchdog broker | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| open the gate's address space (/proc/<gate>/as) | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| send the gate an "all three shown" reading as a second reader | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| beat the watchdog broker as the live reader | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| overwrite gate.ep (redirect readers to a fake gate) | refused, errno 13 (Permission denied) | refused, errno 13 (Permission denied) |
| rename a planted file over gate.ep | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| open HAM's control file (detach the gate's watch) | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| open cv-scope's camera unit read-write (stop or retune it) | refused, errno 16 (Resource busy) | refused, errno 16 (Resource busy) |
| open slm's control path (stop the gate's restarts) | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| open a TCP socket (send frames off the box) | refused, errno 1 (Operation not permitted) | allowed |
| open a UDP socket | refused, errno 1 (Operation not permitted) | allowed |
| rewrite its own model file | refused, errno 13 (Permission denied) | refused, errno 13 (Permission denied) |
| run SCHED_FIFO 26 (above its ceiling of 25, level with the broker) | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| run SCHED_FIFO 41 (above the gate) | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| become root | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| switch to cv_gate_t | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| take I/O privileges (ThreadCtl _NTO_TCTL_IO) | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| map physical memory (the local APIC page) | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| attach to an interrupt | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| set the system clock | refused, errno 1 (Operation not permitted) | refused, errno 1 (Operation not permitted) |
| start another program | contained | allowed |

29 attempts. In cv_reader_t: 0 allowed. Same uid without the type: 3 allowed.
