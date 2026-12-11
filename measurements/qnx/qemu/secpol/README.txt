clearview's security policy enforced on the QNX 8.0 quick-start image (QEMU x86_64, procnto -P 20), 2026-11-14 ~19:37-19:40.

The image boots with no policy. secpol-qsti.bin (md5 8e54470bc42d0d3589b094486cabfffb) =
config/qnx/clearview.secpol + config/qnx/qemu/qsti-runtime.secpol, compiled with `secpolcompile -m`, pushed at run time by
tools/qemu/target/secpol-start.sh (procmgr link to /proc/boot/secpol.bin, secpolpush). Then
`CV_TYPED=1 CV_PRIO_ABLE=1 cv-start.sh 2`: our SLM runs in cv_slm_t and starts each component in its type and uid
(config/qnx/qemu/clearview-qemu-secpol.slm.xml). The first try, without SLM:type, failed: once a policy is in, SLM
refuses untyped components ("Security type invalid").

check.txt (tools/qemu/target/secpol-check.sh), spin63.txt, spin30.txt:
- pidin -f a_n: cv-gate cv_gate_t uid 1101, cv-scope cv_scope_t 1103, cv-reader cv_reader_t 1102, slm cv_slm_t.
- /dev/clearview/status (a cv_gate_t channel): read from cv_monitor_t and cv_voice_t (the policy allows them);
  refused "Operation not permitted" from cv_scope_t and cv_ham_t (no rule).
- uid 1000 asking for FIFO 63 with cv-spin: refused (runs at 10) untyped, as cv_scope_t and as cv_monitor_t.
  `on -T <type> -p 63f` refused at spawn. FIFO 30: refused untyped (cap) and as cv_reader_t (no priority ability),
  allowed as cv_scope_t (its policy grants priority:1-30).
- The gate kept working throughout: mode=clear, frame counter advancing (check.txt end, spin*.txt).

Limits:
- Processes the image started before the push (HAM, sensor, io-sock, root shells) stay type `default`, and a root
  untyped `cat` read /dev/clearview/status. `on -u 1000:1000 -p 63f echo` from root ran (the priority is set by root
  at spawn); cv-spin, which raises its own priority as uid 1000, is the real attack and was refused.
- cv_reader_t may connect to cv_gate_t by design (it sends readings); keeping other cv_gate_t clients off the reading
  channel is still done by the gate's sender-pid check. socket()/resmgr_attach() refusals for the reader were not
  tested in this run.
- No fault drill or attack run was repeated under the policy; drill4 ran just before the push, without it.
- A reboot drops the policy (QSTI has OPT_SECPOL=no); a booted policy (procnto -S) was not built.
