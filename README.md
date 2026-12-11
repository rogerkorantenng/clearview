# clearview

*Hold the clip. Cystic plate not shown.* That is the one thing this program says during a laparoscopic
gallbladder removal, and it says it on the video tower's monitor, from a QNX Neutrino 8.0 box.

It watches the laparoscope picture and says nothing while the dissection goes on. When a clip
applier or scissors comes into view and the critical view of safety is not established, it speaks
once and names what is missing. When it cannot vouch for
the picture (smoke, a dark or lost view, its own model running late or crashing) it says "I can't
see the field" instead of staying quiet, because a silent gate that has stopped looking is worse
than no gate.

## At the clip

We scored ClearView at the moment of the first clip, against the surgeons' own Cholec80-CVS labels, on
held-out operations replayed through cv-replay on the QNX 8.0 target. On 22 operations, seventeen first
clips came before the critical view. ClearView raised sixteen warnings (94%; exact 95% interval 71-100%),
seven within 5 s, eight more within 10 s and one at 29 s, and every warning named a criterion the surgeons
had also scored missing. At four clips made after a safe view it stayed quiet.

Scoring: [clip_moment.py](tools/eval/clip_moment.py). The operations after the first sixteen were fetched in
an order and under a time budget committed before any of them was downloaded
([PREREGISTERED.txt](measurements/qnx/qemu/clip-moment-all/PREREGISTERED.txt)). Timelines, method and
scores: [clip-moment-all](measurements/qnx/qemu/clip-moment-all/); the first four operations alone are in
[clip-moment](measurements/qnx/qemu/clip-moment/).

![OR monitor on a held-out SAGES clip: all three criteria seen](docs/screens/clear.png)

## Background

- Bile duct injury happens in about 0.3-0.5% of cholecystectomies, and in 1.57 million US Medicare
  patients it nearly tripled the hazard of death (HR 2.79; Flum, JAMA 2003). Within the 9.2-year
  follow-up, 19.5% of injured patients remained alive against 55.2% of the rest.
- 97% of 252 injuries began with a visual misperception (Way, Ann Surg 2003). Surgeons dictate a
  critical view the video does not show: operative notes claimed it in 80% of complicated cases,
  video review found 10.8%, and none of the injured patients had it (Nijssen, World J Surg 2015).
- In England, 418 NHS claims after laparoscopic cholecystectomy cost GBP 20.4 million, bile duct
  injury the most common and most successful claim (Alkhaffaf, Ann Surg 2010). In Vanderhoof v.
  Berk (Ill. App. 2015) the surgeon cut the common bile duct thinking it was the cystic duct; the
  patient died; the jury award of $910,742.79 was affirmed.

Sources and more cases: [docs/research/harm.md](docs/research/harm.md).

## Why a real-time OS

A warning that arrives after the clip closes is worthless, and a gate that silently stops
watching is dangerous. Both are scheduling problems, not model problems:

- The gate process is the highest-priority thread in the pipeline and owns no camera and no model.
  Every blocking receive carries a kernel timeout, so if inference stalls or dies, the gate still
  wakes on time and fails safe. Readings older than their deadline are discarded, never trusted.
- The model, the one part most likely to be slow or to crash, is a separate low-priority process
  with no privileges, not even access to HAM. When it crashes or hangs, the gate's 400 ms reading
  deadline turns the screen to "cannot assess" on the gate's own clock, and slm and HAM restart it,
  so the monitor never shows a stale "all clear".
- The latency from the frame that shows the instrument to the spoken warning is recorded as
  tracelogger user events next to the kernel's own scheduling events.

## How it is split

```
 camera / Sensor Framework (libcamapi, event mode)
        |
   cv-scope  (SCHED_FIFO 30) --frames--> anonymous shm ring (8 slots, seqlock, no name)
        | pulse "frame N"                       | read-only, via a per-pid shm handle
        v                                       v
   cv-reader (SCHED_FIFO 25)         ONNX Runtime: 3 CVS criteria + clip applier + scissors,
   cv_reader_t: priority<=25,        model-free view check (dark / smoke / blur);
   a channel, 3 connect rules        no path, no socket, no HAM (cv-turncoat: 29 attempts, 0 allowed)
        |
        | MsgSend(Reading), 100 ms send timeout
        v
   cv-gate   (SCHED_FIFO 40, fixed-priority channel, TimerTimeout on every MsgReceive)
        |  owns /dev/clearview/{state,status} (resource manager, blocking reads)
        +--> cv-voice   (SCHED_FIFO 35)  tone patterns
        +--> cv-monitor (normal)         OR-monitor view, SDL2 on QNX Screen
   cv-ham --broker (SCHED_FIFO 26): takes the reader's beats, beats HAM; HAM kills a reader that
   stops beating; slm restarts it. slm: boot order and secpol types for all of the above
```

## QNX code

Built with QNX SDP 8.0 for x86_64 and aarch64le and run on the SDP's x86_64 disk image (QSTI) in QEMU; measured
results are in "Measured on QNX 8.0" below. The secpol policy is pushed by a boot hook before any clearview
process starts, so every component runs typed from boot (`tools/qemu/target/boot-clearview.sh`).

| File | QNX APIs |
|---|---|
| `src/os/qnx/qnx_platform.cpp` `QnxGateServer` | a channel created with disconnect notification and fixed priority (`_NTO_CHF_DISCONNECT \| _NTO_CHF_FIXED_PRIORITY`), `TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE)`, `MsgReceive`, `MsgReply`, `MsgError`, `ConnectDetach` on `_PULSE_CODE_DISCONNECT` |
| `qnx_platform.cpp` `QnxGateClient` | `ConnectAttach(.., _NTO_SIDE_CHANNEL)`, `MsgSend` bounded by `TimerTimeout(_NTO_TIMEOUT_SEND \| _NTO_TIMEOUT_REPLY)` |
| `qnx_platform.cpp` `QnxFrameLink` | the ring is `shm_open(SHM_ANON)`; cv-scope answers a `MsgSend` with `shm_create_handle(fd, sender pid, O_RDONLY)` only for a kernel-stamped `cv_reader_t` / `cv_monitor_t` sender, the client maps it after `shm_open_handle`; `MsgSendPulse` per frame (camera never blocks), `MsgReceivePulse` with poll-mode `TimerTimeout` to drain to the newest frame |
| `qnx_platform.cpp` `write_endpoint` / `read_endpoint` | channel endpoints ("pid chid") live in `/var/run/clearview` (root, group sensor, 1770), never in world-writable `/dev/shmem`; written with `O_EXCL\|O_NOFOLLOW` + `rename`, read only after `lstat`/`fstat` owner and mode checks |
| `qnx_platform.cpp` `QnxHeartbeat` (cv-gate) | `ham_attach_self`, `ham_heartbeat`, a missed-heartbeat (high) condition whose action sends SIGKILL to its own pid, `ham_detach_name` of a stale entity; `attach_reader_death_pulse`: `ham_condition(CONDDEATH, HREARMAFTERRESTART)` + `ham_action_notify_pulse` to the gate's channel |
| `src/os/qnx/cv_ham.cpp` (beat broker, `cv_ham_t`) | beats arrive as `MsgSend`; the reader's pid and `type_id` come from `_msg_info`, never from the message; `ham_attach_self("cv-reader-hb")`, then a missed-heartbeat (high) condition, its SIGKILL action armed on that pid; `mlockall`, FIFO 26 (above the logins' cap of 19 and the reader's 25) |
| `src/os/qnx/state_resmgr.cpp` | attaches `/dev/clearview/state` and `/dev/clearview/status` with `resmgr_attach` on a `dispatch_create` context, `iofunc_func_init`, `iofunc_attr_init`, `iofunc_read_verify`, deferred `MsgReply` from the gate thread after a `MsgInfo` check that the parked rcvid is still the same client, `close_ocb` handler |
| `src/os/qnx/camapi_source.cpp` | opens the camera (`camera_open`), sets the viewfinder properties and starts it, then takes a pulse per frame via `camera_enable_viewfinder_event`; `camera_get_viewfinder_buffers`, `camera_return_buffer` |
| `qnx_platform.cpp` `trace`, `trace_latency` | `TraceEvent(_NTO_TRACE_INSERTSUSEREVENT / _NTO_TRACE_INSERTCUSEREVENT)` at frame in, read start/done, gate decision, gate say, voice start |
| `qnx_platform.cpp` logging | `slog2_register`, `slog2f` |
| `src/core/frame_ring.cpp` | `shm_open(SHM_ANON)` + `mmap` (writer), `mmap(PROT_READ)` of the handle's descriptor (reader), header bounds checked before use |
| `config/qnx/qemu/clearview-qemu-secpol.slm.xml` (run by `tools/qemu/target/cv-start.sh` with `CV_TYPED=1`, and by the boot hook) | one slm component per process: `SLM:type` (its secpol type), `SLM:user` (its own uid), SCHED_FIFO set by each binary's `--prio`/`--broker` (gate 40, voice 35, scope 30, broker 26, reader 25), `SLM:waitfor` on `/dev/clearview/state` and the endpoints, `SLM:repair` restart |
| `config/qnx/clearview.secpol` | one type per process; `cv_reader_t` may connect only to the gate's channel and holds no abilities |
| `tools/qnx/gate_kev_timing.sh` | `tracelogger` capture for the System Profiler |
| `cmake/nto-x86_64.toolchain.cmake`, `cmake/nto-aarch64le.toolchain.cmake` | `qcc -Vgcc_ntox86_64_cxx` / `gcc_ntoaarch64le_cxx` |

The same pipeline runs on Linux through a small adapter (`src/os/host/`: Unix sockets, a
polled shared-memory state board, a fork/exec supervisor standing in for HAM) so the logic,
model and UI are tested today.

## Build and run it on QNX 8.0

Needs QNX SDP 8.0 (`~/qnx800`, qcc 12.2), host clang++ 21, CMake, QEMU with KVM, Python 3. Full detail: [docs/build.md](docs/build.md).

```sh
source ~/qnx800/qnxsdp-env.sh
python3 -I tools/libroot/apk_libroot.py x86_64            # apk sysroot: ONNX Runtime 1.24.4, SDL2, camapi
cmake -S . -B build-qnx-x86_64 -DCMAKE_TOOLCHAIN_FILE=cmake/nto-x86_64.toolchain.cmake && cmake --build build-qnx-x86_64 -j2
# (aarch64le for the Pi 5: cmake/nto-aarch64le.toolchain.cmake)

# target: the SDP's x86_64 quick-start image (QSTI), booted headless from an overlay
python3 -I tools/qemu/vm/unpack_theatre_image.py ~/theatre-vm/qsti       # once
tools/qemu/vm/new-overlay.sh
tools/qemu/mkifs-cap.sh ~/theatre-vm/cap20 20                     # procnto -P 20
CV_IFS=~/theatre-vm/cap20/ifs-cap20.bin CV_VNC=46 CV_RES=1920x1080 tools/qemu/vm/theatre-boot.sh
python3 -I tools/qemu/vm/install-key.py ~/theatre-vm/serial.sock ~/theatre-vm/theatre.key.pub --root
tools/qemu/install-on-guest.sh                                                     # binaries, libs, model, policy, HAM
tools/qemu/make_clip.sh <laparoscopy.mp4> sages-e60de21a.mov 90          # real footage -> file camera
tools/qemu/vm/theatre-ssh.sh 'cat > /data/home/qnxuser/sages-e60de21a.mov' < sages-e60de21a.mov   # no sftp on the image
tools/qemu/vm/theatre-root.sh 'mkdir -p /data/share/sensor && mv /data/home/qnxuser/sages-e60de21a.mov /data/share/sensor/ && chown -R 521:521 /data/share/sensor'
# then on the target as root (tools/qemu/vm/theatre-root.sh '...'):
/data/clearview/bin/boot-clearview.sh     # sensor service, secpol push, typed stack, OR monitor
cat /dev/clearview/status                 # mode=watching|clear|warn|blind ...
/data/clearview/bin/fault.sh crash        # or stall, frozen, slow, hang, gate-kill
/data/clearview/bin/seal-image.sh      # last: close the image's passwordless root; reboots come back policed
```
`CV_PORT` (default 6022) picks the host SSH port, `CV_VM` the VM directory. The monitor is visible on
VNC display :46. `tools/record/` records that display and the SSH session for the demo.

## The gate (portable, `src/core/gate.cpp`)

- Per criterion, a time-based moving average of the model's probability, with its own pair of
  thresholds (two structures / triangle / cystic plate): "supports seen" at or above 0.770 / 0.785 / 0.820,
  "supports not seen" at or below 0.520 / 0.535 / 0.570 (90% specificity on validation frames,
  `eval/operating_point.json`). "Seen" latches after 1.5 s of good frames above the high threshold. A latch
  drops to "not seen" after 3 s of good frames at or below the low threshold, and to "can't confirm" if it is
  not re-seen above the high threshold within 10 s of good frames. Between the two thresholds nothing is
  confirmed, which counts as missing. A 0.5 s hole in the readings, any blind spell, or 0.2 s of bit-identical
  readings (frozen input) drops every latch. Values: `src/core/gate.h` (`GateConfig`).
- Clip applier or scissors evidence above 0.55 opens an "instrument coming" episode. If any
  criterion is missing, the gate speaks once for that episode, and again only if a new gap opens.
- Blind (fail safe) when: no on-time reading for 400 ms (kernel timeout), readings arriving but
  older than 250 ms, the reader crashed, or 0.5 s of dark / smoke / blur frames. Smoke frames never
  update the anatomy evidence. "I can't see the field" is spoken after 2 s blind, or at once if an
  instrument was coming in the last 5 s.
- Model thresholds were chosen on validation data and folded into the exported graph, so 0.5 is
  the decision point on target.

## Results

Measured on the Linux host. Reader model (v3, shipped as `models/clearview_reader.onnx`):
MobileNetV3-Large from ImageNet, 192x320 input, five sigmoid outputs, 13.9 MB ONNX, about 5 ms per frame on
the host CPU. Trained on Endoscapes-CVS201 train (120 videos), the SAGES 2024 training clips that had
downloaded (a small part of the 700), and Cholec80 instrument labels from 6 videos. Epoch and thresholds
chosen on validation data. Test sets scored by `tools/train/score_heldout.py` (`eval/results.json`). A
criterion counts as met when at least 2 of 3 raters said so. Brackets: 95% bootstrap over videos.

| Criterion | videos / frames | balanced accuracy % | sens / spec % | AP % |
|---|---|---|---|---|
| **Endoscapes-CVS201 test** | | | | |
| Two structures | 40 / 1799 (423 met) | 71.4 (66-77) | 74 / 69 | 54.1 |
| Triangle | 40 / 1799 (302 met) | 70.6 (65-75) | 60 / 81 | 45.3 |
| Cystic plate | 40 / 1799 (501 met) | 68.7 (62-74) | 80 / 58 | 47.9 |
| mean | | **70.2** | | 49.1 |
| **SAGES CVS 2024 test split** (215 of its 300 clips whose rated frames downloaded; see note) | | | | |
| Two structures | 215 / 3870 (443 met) | 69.2 (66-72) | 64 / 74 | 32.0 |
| Triangle | 215 / 3870 (975 met) | 67.6 (65-70) | 86 / 49 | 61.3 |
| Cystic plate | 215 / 3870 (445 met) | 68.5 (65-72) | 78 / 59 | 33.1 |
| mean | | **68.5** | | 42.1 |

Note on the SAGES rows: this is the challenge's own test split (CC BY-NC 4.0), rated by 3 raters per frame. The challenge as a whole pools clips from 54 institutions in 24 countries (arXiv:2509.17100), but we have not checked which institutions the test clips come from, and some SAGES training clips from the same challenge are in our training set. So it is a second dataset with different raters and recording set-ups from Endoscapes, not a proven unseen-hospital test.

Published models on the same Endoscapes test split (arXiv:2312.12429 Table 7; mean balanced accuracy /
mAP %): ResNet50 63.8 / 51.5, ResNet50-MoCov2 66.7 / 57.4, DeepCVS 67.1 / 50.5 (71.2 with segmentation
masks), LG-CVS 74.9 / 63.3 (bounding-box supervision). The DeepCVS paper reports 71.4% balanced accuracy
under 5-fold cross-validation (PMID 33201104). So balanced accuracy is above the label-only baselines and
below LG-CVS; average precision is below all of them, i.e. the ranking of frames is weaker than the
thresholded decision suggests. Always answering "not met" scores 50%. Detail: [docs/research/baselines.md](docs/research/baselines.md).

**Clip applier** on held-out Cholec80 videos (2 of the planned 3 downloaded so far): balanced
accuracy 75%, AP 53%. Of 10 clip-applier appearances it called 8, median
0 s after the first labelled second (1 fps labels; 90th percentile 2.6 s), and missed 2. On
Endoscapes test frames from more than 30 s before the first clip it says "clip applier" on 0.6% of
frames; on SAGES test frames (instrument presence unknown) on 6.0%.

**How we got here, plainly.** Three models were trained and all three were scored on these test sets.
v1 had no instrument negatives outside Cholec80 and caught 2 of 8 clip appearances; v2 weighted the rare
instrument frames and caught most, but said "clip applier" on 60% of frames from other hospitals. Seeing
that on the test sets is what led to v3's weak labels (Endoscapes frames more than 30 s before the end of
each sequence are marked instrument-free, since Endoscapes stops before the first clip). Expect the true
numbers on new hospitals to be somewhat lower than the table. All three results are in `eval/`.

**What this means for the gate.** A model at about 70% gets many single frames wrong, so the gate does not
trust single frames. A criterion is latched only after 1.5 s of good-quality frames above a threshold set for
90% specificity on validation (`eval/operating_point.json`); smoke, dark, blurred or missing frames add no
evidence and a gap resets it; a latch must be re-confirmed within 10 s and drops after 3 s of contrary evidence;
uncertain counts as missing. The timing was chosen on the 14 validation clips only, by the rule "highest true
'established' with false 'established' at most 5%" (`eval/gate_tuning.json`; on validation: 1.3% false, 32% true).

**Gate against the raters, held-out SAGES test clips** (`tools/eval/replay_vs_raters.py report --split test`,
`eval/gate_vs_raters_test.json`; scored once, after the choice above). Ground truth is the raters' frame labels:
a criterion is met when 2 of 3 raters say so, each label holding for the 5 s around it.

| 18 held-out clips, 27 min | |
|---|---|
| Time the raters did not have all three criteria | 1515 s |
| ... of which the gate said "established" (the dangerous error) | **101.6 s, 6.7%**, on 8 of the 18 clips |
| Time the raters had all three criteria | 105 s |
| ... of which the gate said "established" | 21 s, 20% |

On held-out clips the gate is wrong in the dangerous direction **five times as often as on validation**, and
it confirms the view only a fifth of the time it is really there. The worst single clip (e60de21a) shows
"established" for 43 s before the raters agree. Said plainly: at this model's accuracy, a silent clearview is not
evidence that the critical view was achieved. What it does reliably is name a criterion that is missing, and
refuse when it cannot see. A better CVS model is the work that would change this; the gate, the deadline and the
fail-safe path around it do not depend on which model sits in the reader.

**Where the 6.7% comes from, and what would lower it** (from `eval/gate_vs_raters_test.json`; no new training
was done for this). Two clips carry most of it: e60de21a 43.0 s and db0927f2 14.1 s, 57 of the 101.6 s. In the
other six clips with a false "established", it starts between 76.7 s and 85.8 s into a 90 s clip and lasts
3.9-10.1 s: late in the dissection, when the anatomy is nearly cleared but the raters do not yet agree that all
three criteria are met. Per criterion, the model's false "seen" time is 87 s (two structures), 130 s (triangle)
and 239 s (cystic plate), so the plate is the weakest input. What would lower it, in the order we would try:
more SAGES training clips (only a small part of the 700 downloaded, and the model has seen few hospitals); a
higher specificity point for the cystic plate threshold, chosen again on validation (costs recall, which is
already 20%); a longer `confirm_s` for the last criterion to latch; and a temporal model over several seconds
of frames instead of one frame at a time. Each has to be tuned on validation and scored once on the test clips,
as here. None of this has been done yet, so the 6.7% figure is the one that stands.

**Outage resets every latch (fixed 2026-11-14).** Earlier builds kept criteria latched before a camera stall or
frozen picture, so the gate could say "established" again about 0.5-1 s after the picture came back, without having
seen the anatomy again. Now any blind episode (no picture, frozen, dark, smoke, blur, late readings, reader
restart) drops every latch, and frames seen while blind add nothing: after recovery each criterion has to be
re-observed on fresh frames (unit tests `frozen_picture_drops_every_latch`, `short_stall_drops_every_latch`,
`evidence_during_blind_does_not_count`; the first two failed before the fix). Re-scored on the same held-out
clips and tuned config: false "established" 102.1 s -> 101.6 s (rate still 6.7%, still 8 of 18 clips; one clip,
10784ea7, lost 0.5 s); true "established" unchanged at 21.0 s. Validation false "established" unchanged at 15.4 s.
The clips have few outages, so the eval barely moves; the fix is about what happens in theatre when video drops.

**Fail-safe behaviour** (`tests/e2e_host.py`: real processes, real clip, host adapter; `eval/e2e_host.json`):

| Fault injected | Gate response | Measured on host |
|---|---|---|
| picture lost (scope stops) | blind, "No picture" | 399 ms (deadline 400 ms + 100 ms tick) |
| picture stays lost | says "I can't see the field" | 2.4 s |
| reader 400 ms slow per frame | blind, "Running behind" | 0.42 s |
| reader crashes | "Safety check restarting", then back | 40 ms to blind, 0.2 s to recovered |

Capture to gate decision on the host: p50 10.0 ms, p99 34.0 ms (Linux, no real-time
priorities, laptop CPU). QNX numbers are in the next section.

## Measured on QNX 8.0 (x86_64 QSTI disk under QEMU and KVM)

Raw logs: `measurements/qnx/qemu/`. QEMU timings include host vCPU scheduling; they are not hardware numbers.
The aarch64le build (Raspberry Pi 5) compiles and links with 0 warnings; the runs below are x86_64.

**Latest run, 2026-12-10, the demo video** (1 GB RAM, 2 vCPU, procnto `-P 20`, policy pushed at boot, OR monitor
on the guest's own QNX Screen display; `measurements/qnx/qemu/r9-demo/`, `submission/shotlist.md`). Fresh clone, fresh
overlay on the stock quick-start disk, `tools/qemu/install-on-guest.sh`, then `boot-clearview.sh`:

| Fault, each started while the screen read "established" | Off "established" after | Shown | Back |
|---|---|---|---|
| camera service frozen (SIGSTOP) | 420 ms | blind, "No picture" | 4.2 s (fault lasted 4 s) |
| same frame re-sent | 416 ms (latches dropped), "Picture frozen" at 664 ms | blind | 6.8 s (fault lasted 6 s) |
| model 400 ms slow per frame | 353 ms | blind | 4.0 s (fault lasted 4 s) |
| model crash (SIGSEGV) | 573 ms (400 ms reading deadline) | blind | 2.3 s, slm restart |
| model hang (SIGSTOP) | 313 ms | blind | 4.3 s, HAM kill through cv-ham, slm restart |
| gate killed (SIGKILL) | 613 ms | monitor "gate offline" | 1.4 s, slm restart |

"Established" was never shown between detection and recovery in any of the six (`tools/qemu/drill_report.py`).
After `seal-image.sh`, as qnxuser: `sudo -n true` and `sudo -n reboot` refused, `cv-spin 4 63 3` refused
(runs at 10), `ham_connect` refused; in `cv_reader_t`, sockets and `resmgr_attach` refused. `shutdown -S reboot`
as root: root SSH and `/dev/clearview/status` back 10.3 s later with every process typed and the monitor up.
Found in this run and fixed: an unthrottled monitor redraw starved the camera on 2 vCPU (6.3 fps, 101 blind
spells; now capped at 15 fps: 10.0 fps, none, `measurements/qnx/qemu/r9-monitor/`), and the monitor did not reopen
`/dev/clearview/state` after a gate restart, so it stayed on "gate offline" (now it reopens after 1.5 s of silence).

Earlier runs, kept with their logs:

| Check | Result |
|---|---|
| Host vs QNX, 18 held-out SAGES test clips, same RGB bytes into `cv-replay` | 16,200 frames, 0 differences in decision or spoken line, identical probabilities (`measurements/qnx/qemu/parity/summary.json`, re-run 2026-11-14 with the frozen-picture gate) |
| Live: libcamapi file camera playing real SAGES and Cholec80 footage | pipeline runs non-root (gate uid 1101, reader 1102, scope 1103) under its own slm and HAM; ring frame matches the source colours (`measurements/qnx/qemu/colour/`) |
| Fault drill, 3 rounds x 7 faults on live footage (`measurements/qnx/qemu/drill2/summary.json`, gate before the frozen-picture fix) | 21/21 shown as "cannot assess". "Established" was never shown after a fault was detected, but until detection the last state stayed up: we measured 2,064 ms of "established" into a frozen picture, 351 ms into a camera stall, 235 ms into a slow reader |
| Frozen-picture fix: one repeated reading drops every latch at once, a re-sent identical buffer is "frozen" after 0.2 s, a frozen flag blinds with no grace period. 3 s frozen spell while established, real held-out readings, on QNX (`measurements/qnx/qemu/relatch/score-qnx-v2.json`) | "established" frames during the frozen spell: 5 before the fix, **0** now; host and QNX output byte-identical |
| Drill again with the fixed gate, 1 round x 7, scored from fault onset (`measurements/qnx/qemu/drill3/summary.json`) | 7/7 "cannot assess", 0 ms of "established" from onset; but the picture was already blind when every fault began, so this run does not exercise dropping a latch (drill4, next row, does) |
| **Drill from "established"**: 1 round x 7 faults on live unit 2 (SAGES e60de21a), each fault started only after `/dev/clearview/status` read `mode=clear` (`tools/qemu/target/drill-est.sh`, `measurements/qnx/qemu/drill4/summary.json`). Time from onset (logged just before the signal) to the first state that is no longer "established" | camera stall 391 ms (blind "No picture"); frozen picture 273 ms (latches dropped), blind at 486 ms; reader 400 ms slow 210 ms; reader crash 4.7 ms; reader hang 282 ms; gate hang 585 ms and gate killed 506 ms (monitor "gate offline" rule; a hung gate cannot publish, so the last "established" stays on screen until that rule fires). 7/7 then "cannot assess", all 7 recovered; "established" was not shown again during any fault |
| camera service frozen (SIGSTOP `sensor`) | "No picture" in 333-398 ms |
| frozen picture (before the fix) | "Picture frozen" in 1.96-2.18 s |
| reader 400 ms slow | "Running behind" in 257-398 ms |
| reader crash (SIGSEGV) | without the policy: blind in 4.2 and 11.1 ms (HAM death pulse), 316 ms once (deadline). **With the policy, as deployed: the 400 ms reading deadline is the detection path** (154-368 ms measured); slm restarts the reader |
| reader hang (SIGSTOP) | blind in 227-329 ms (reading deadline); HAM kills it after 2 missed 1 s beats, slm restarts it. Under the policy, through the cv-ham broker: killed and restarted 3/3, new reader pid 2975, 4237 and 5079 ms after SIGSTOP (`measurements/qnx/qemu/connection-ability/reader-hang-broker.txt`) |
| gate hang (SIGSTOP) | monitor rule shows "gate offline" in 531-588 ms; HAM kills the gate, slm restarts it |
| gate killed | "gate offline" in 506-608 ms, back in about 2.2 s |
| capture -> gate decision, tracelogger, idle (`measurements/qnx/qemu/trace/idle.json`) | p50 66.8 ms, p90 103 ms, max 118 ms (83 frames); reader -> gate p50 0.03 ms |
| same with 4 uid-1000 spinners at FIFO 9 on every CPU | p50 68.3 ms, p90 106 ms, max 115 ms (80 frames) |
| uid 1000 (no abilities), 4 threads at FIFO 63, stock image | **whole VM froze**: SSH gone for more than 2.5 min, never recovered (`measurements/qnx/qemu/attack-stock/`) |
| same attack, image rebuilt with procnto `-P 30` (`tools/qemu/mkifs-cap.sh`), gate at FIFO 40 via the priority ability | spinners refused (`EPERM`, ran at 10 other); VM stayed up; gate state never offline, largest gap between states 130 ms over 20 s (`measurements/qnx/qemu/attack-cap30/`) |
| same image, spinners asking for FIFO 30 | also refused, ran at 10; they compete with the reader (FIFO 10 in that build; 25 since e53b23a), the gate went blind (no picture / running behind), never offline, largest state gap 489 ms, never "established" (`measurements/qnx/qemu/attack-cap30-p30/`) |
| procnto `-P 10` | stock image: non-root `random` cannot start its seed thread and `io-sock` dies (`measurements/qnx/qemu/cap10-boot/`). With `random` started as root, network comes up but users can no longer run at the default priority 10 and sshd's fork fails (`measurements/qnx/qemu/cap10-privrandom/`); not usable |
| **shipped: procnto `-P 20`** (users 1-19, below io-sock 21), `random` started as root, gate 40f / scope 30f via the priority ability; uid 1000, 4 threads at **FIFO 19 (cap-1)**, 15 s, gate state mirrored to the serial console | spinners run at 19; SSH (sshd at 10) and the reader (10 in that build) starve, so the gate goes blind ("No picture"); 374 states, largest gap 101 ms, never offline; VM recovers by itself after the attack (`measurements/qnx/qemu/attack-cap20-p19/`). The first run also kept the gate alive (874 states, max gap 104 ms) but cv-spin never stopped, since SIGALRM waits on its own main thread at 10; fixed (`attack-cap20-p19b/`). In this run the picture was already blind; a later independent run started the same attack from "established" and saw it dropped in 214 ms |
| same `-P 20` image, FIFO 63 x4 | refused (`EPERM`, ran at 10 other), 515 states, never offline (`measurements/qnx/qemu/attack-cap20-p63/`) |
| Security policy enforced, pushed at run time on the quick-start image (`tools/qemu/target/load-policy.sh`, `CV_TYPED=1 cv-start.sh`; `measurements/qnx/qemu/secpol/`) | SLM in `cv_slm_t` starts gate, scope and reader in `cv_gate_t`, `cv_scope_t`, `cv_reader_t` (`pidin -f a_n`). `/dev/clearview/status`: readable from `cv_monitor_t` and `cv_voice_t`, "Operation not permitted" from `cv_scope_t` and `cv_ham_t`. uid 1000 asking for FIFO 63: refused untyped and in two types; FIFO 30 allowed only in `cv_scope_t`, refused in `cv_reader_t`. Gate stayed at `mode=clear` with frames advancing. Not a booted policy: processes started before the push stay untyped and are not restricted |
| **Policy pushed before any component starts**, then the 7-fault drill from "established" (`measurements/qnx/qemu/drill5-secpol/`) | 7/7 faults began at `mode=clear`, all detected and recovered: camera stall 360 ms, frozen picture 487 ms, reader slow 305 ms, reader crash 368 ms, reader hang 283 ms (all to "blind"), gate hang 591 ms and gate kill 607 ms (to "offline"). The reader crash took 368 ms here against 4.7 ms without the policy: the gate's own reading deadline caught it, not HAM's death pulse. Typing HAM did not fix it: with HAM in `ham_t` and the gate's `tell-gate-<pid>` death condition present in `/proc/ham/cv-reader`, crashes from `mode=clear` still dropped in 154-307 ms (5 crashes, `measurements/qnx/qemu/crash6-hamtyped`, `crash6b-hamtyped`), so under the policy the death pulse is lost and the 400 ms reading deadline is what catches a crash. Also seen: after slm restarts the reader, its self-attached HAM entity comes back without the gate's condition. We did not find the cause, so the claim is the deadline: **under the policy a reader crash is detected by the gate's 400 ms reading deadline, not by HAM**. The deadline is the bound we design and test against, because it is the one path that needs nothing from the dying process, from HAM or from the policy: the gate stops receiving readings and drops to "cannot assess" on its own clock. The ~5 ms death pulse is a bonus on unconfined builds only |
| uid 1000 attack under the same policy (`measurements/qnx/qemu/attack-secpol-p63/`, `-p19/`, `attack-secpol-summary.txt`) | FIFO 63 x4: refused (`EPERM`, ran at 10), gate stayed `clear`/`watching`, frames 240 -> 340, largest gap 101 ms, never offline. FIFO 19 x4 (allowed by the `-P 20` cap): reader and camera starve, the gate shows "blind" for the whole 15 s (frames stop), largest gap 102 ms, never offline, never "established" |
| Reader confinement under the policy (`tools/qemu/cv_probe.c`, `measurements/qnx/qemu/secpol-enforced/`) | `on -T cv_reader_t` probe: `socket(AF_INET)` refused (the same uid untyped gets one), `resmgr_attach()` refused (also refused for any non-root uid without the pathspace ability). `ChannelCreate` and `dispatch_create` are allowed (it needs its frame-bell channel). `/dev/clearview/status`: the policy alone lets the reader read it (its one connect rule is to `cv_gate_t`, which covers the resmgr channel too, and secpolcompile refuses relabelling `/dev/clearview`), so cv-gate now refuses opens whose kernel-stamped type is the reader's, resolved with `secpol_get_type_id("cv_reader_t")` when the resource manager starts: `cv_reader_t` and `cv_scope_t` get "Operation not permitted"; `cv_monitor_t` and `cv_voice_t` still read |
| **Reader has no HAM access** (`measurements/qnx/qemu/hamprobe/hamprobe.txt`) | HAM has no per-entity ACL, so any type that can `ham_connect` can `ham_detach_name` the gate's watch. The reader no longer needs to: it sends one pulse per beat to `cv-ham --broker` (`cv_ham_t`, uid 1104, memory-locked, FIFO 26), which beats HAM as entity `cv-reader-hb` and arms, for each new reader pid, a HAM action that SIGKILLs that pid after two missed 1 s beats. Two faults were found behind an earlier failure: every beat pulse failed with EPERM (QNX needs PROCMGR_AID_CONNECTION to pulse a channel owned by another uid; `cv_reader_t` now holds `connection`, and its connect rules still allow only `cv_gate_t` and `cv_ham_t`), and HAM's `slay cv-reader` execute action never killed the reader (entity reached MISSEDHIGH, reader lived), so the kill is now a HAM signal action. Measured on target under the policy: 3/3 hung readers killed and restarted in 2975, 4237, 5079 ms (`measurements/qnx/qemu/connection-ability/reader-hang-broker.txt`). The policy drops `cv_reader_t ham_t:channel connect`; only `cv_gate_t` and `cv_ham_t` keep it. `cv-hamprobe` on target: `cv_reader_t` as 1102:521 (the reader's real credentials) and 1102:1102 get `ham_connect: Operation not permitted`; uid 1000 refused; `cv_gate_t` and `cv_ham_t` connect; re-checked after the connection fix (`measurements/qnx/qemu/connection-ability/hamprobe.txt`), and `cv_reader_t` cannot signal the broker (`kill: Operation not permitted`) |
| Passwordless root on the quick-start image (`tools/qemu/target/seal-image.sh`, `measurements/qnx/qemu/secpol-enforced/sudo-lockdown.txt`) | QSTI puts qnxuser in `sudo` and `abuild` and grants `%abuild ... NOPASSWD: ALL`: before the fix, `sudo -n id` as uid 1000 gave `uid=0`, which walks past the priority cap and the policy. After the lockdown script both groups are empty and both grants disabled: `sudo -n id` "a password is required", `sudo -S id` "not allowed". Run on target (`measurements/qnx/qemu/connection-ability/sudo-lockdown.txt`, `lockdown-run.txt`): no NOPASSWD line left in /etc/sudoers or any /etc/sudoers.d file (QSTI's `02-shutdown` included); as qnxuser `sudo -n true`, `sudo -n /usr/bin/shutdown -S reboot`, `sudo -n reboot` and `sudo -n -l` all "a password is required"; `su root` with password "root" over a pty "Authentication error"; plain `shutdown -S reboot` fails. Root is SSH-key only. A legitimate reboot (root, `shutdown -S reboot`) brings the policy back: the script adds a boot hook to post_startup.sh (before its `exit 0`) that pushes the policy and starts the typed stack. After the reboot, measured (`measurements/qnx/qemu/connection-ability/after-reboot.txt`): all components in their types, `cv_reader_t` ham_connect refused, a hung reader killed and restarted in 2907 ms, qnxuser `sudo -n true` refused; uid-1000 FIFO 19 x4 ran at 19 (gate alive, max state gap 101 ms, never offline, picture "blind" throughout), FIFO 63 x4 EPERM (ran at 10, frames kept advancing) |

Found and fixed on the target: the `/dev/clearview` channel was created by `dispatch_create()` with
`_NTO_CHF_UNBLOCK`, so a hung gate held the monitor on its last "established" state for 2.1-2.3 s (now
`ChannelCreate(_NTO_CHF_DISCONNECT)` + `dispatch_create_channel()`); slm `<SLM:depend>` started extra readers
each time the gate restarted (five at once); sensor-service pulses dragged cv-scope from 30 to 10 (camera
channel now `_NTO_CHF_FIXED_PRIORITY`); `/dev/shmem` has no `rename()`; HAM refuses heartbeats under 1 s;
the file camera needs page-aligned frame buffers (1024x576 clips). Observation, same on the host: after a
frozen-picture or camera stall ended, the gate could return to "established" within about 1 s because latches
held during the blind spell were kept. Fixed (see "Outage resets every latch" above). Checked with real
held-out readings (clip e60de21a, 3 s frozen-picture flag starting at 8.0 s while established,
`tools/eval/outage_relatch.py`, `measurements/qnx/qemu/relatch/`): the pre-fix gate said "established" 0.5 s after
the picture came back; the fixed gate first says it 3.2 s after, once all three were re-observed. cv-replay
on QNX gives output identical to the host. A live camera version (`bin/relatch.sh`) ran 5 min on the QEMU
clip but the gate never reached "established" on that clip's live stretch, so it gave no measurement.


Unit tests: 46 (gate, view check, frame ring, C++/Python preprocessing parity), all passing (`build/cv-tests`). `e2e_host` reports Skipped until you run `python3 tools/data/fetch_sages_clips.py --demo` (the clip is CC BY-NC and not redistributed).

## Voice lines

"Hold the clip." / "Hold the scissors." then one or more of "Triangle not cleared.", "Cystic plate
not shown.", "Two structures not confirmed."; "I can't see the field."; "Safety check
restarting." cv-voice plays a distinct tone pattern for each line; recorded speech is next.

## Data and credits

SAGES CVS Challenge 2024 (Alapatt, Eckhoff et al., arXiv:2509.17100, CC BY-NC 4.0); Endoscapes2023
(Murali, Alapatt, Mascagni et al., arXiv:2312.12429, CC BY-NC-SA 4.0); Cholec80 (Twinanda et al.,
IEEE TMI 2017, CC BY-NC-SA 4.0). No dataset is in this repository: no videos, no training or test frames, no rater labels; `tools/data/` fetches the labelled frames from the publishers. What is included and derived from that data: the trained weights (`models/`, CC BY-NC-SA 4.0, see `models/LICENSE.txt`), five monitor screenshots with real frames behind them (`docs/screens/`, see its LICENSE.txt), two frames in `measurements/qnx/qemu/colour/`, and per-frame model readings for five clips (`eval/replay/*.jsonl`, probabilities only, no pixels) that drive `cv-replay`. Fonts: Barlow and Barlow Semi Condensed (SIL OFL, `assets/fonts/OFL.txt`).
Text rendering: stb_truetype (public domain). Code: MIT. For research use; not for clinical decisions. The QNX Everywhere
licence it is built under is non-commercial.
