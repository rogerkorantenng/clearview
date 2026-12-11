#!/bin/sh
# Close the quick-start image's passwordless-root hole (run as root, once; idempotent).
# QSTI puts qnxuser (uid 1000) in groups sudo (27) and abuild (2001) and ships
# `%abuild ALL=(ALL:ALL) NOPASSWD: ALL` in /etc/sudoers.d/01-abuild, so the login user
# is passwordless root and could step past the -P 20 cap and the security policy.
# Empty both groups and disable the two group grants.
# After this, `sudo -n id` fails for qnxuser. Admin then needs the root console (or the
# pre-lockdown qcow2 snapshot on the host: `qemu-img snapshot -a pre-lockdown overlay.qcow2`).
for g in sudo abuild; do
    grep -q "^$g:" /etc/group && sed -i "/^$g:/ s/^\($g:[^:]*:[0-9]*:\).*/\1/" /etc/group
done
# qnxuser also leaves `sensor` (521): HAM's objects are rw for 521 (cv-start.sh), so a member
# could ham_detach_name() the gate's watch. The clearview components keep 521 via their slm entries.
grep -q "^sensor:" /etc/group && sed -i '/^sensor:/ { s/\([:,]\)qnxuser,/\1/; s/,qnxuser$//; s/:qnxuser$/:/; }' /etc/group
[ -f /etc/sudoers.d/00-sudo ]   && sed -i 's/^%sudo[[:space:]]/#clearview-lockdown-disabled &/'   /etc/sudoers.d/00-sudo
[ -f /etc/sudoers.d/01-abuild ] && sed -i 's/^%abuild[[:space:]]/#clearview-lockdown-disabled &/' /etc/sudoers.d/01-abuild
# Every other NOPASSWD rule goes too (02-shutdown lets qnxuser `sudo -n shutdown -S reboot`, i.e.
# reboot the safety system at will). Checks every file under /etc/sudoers.d, not a fixed list.
for f in /etc/sudoers /etc/sudoers.d/*; do
    [ -f "$f" ] && sed -i 's/^\([^#].*NOPASSWD.*\)$/#clearview-lockdown-disabled \1/' "$f"
done
# QSTI root password is "root": lock password logins for root (key-only SSH/console stay).
sed -i 's/^root:[^:]*:/root:*LOCKED*:/' /etc/shadow
# Admin after this: root by SSH key only (the operator's key in /root/.ssh/authorized_keys).
for f in /etc/ssh/sshd_config.d/*.conf; do
    sed -i 's/^PermitRootLogin no/PermitRootLogin prohibit-password/' "$f"
done
# Policy on every boot: the image boots unpoliced, so post_startup.sh runs clearview's boot hook
# (push secpol-qsti.bin, start the typed stack). Without it a reboot would drop the policy.
# post_startup.sh ends with `exit 0`, so a line appended after it never runs (found on target, two
# reboots without the policy): drop our old lines and that exit, append the hook, put `exit 0` back.
P=/system/etc/startup/post_startup.sh
grep -v -e '^exit 0$' -e 'boot-clearview' -e '^# clearview:' $P > /tmp/post_startup.new
echo '# clearview: push the policy and start the typed stack (seal-image.sh)' >> /tmp/post_startup.new
echo '[ -x /data/clearview/bin/boot-clearview.sh ] && /data/clearview/bin/boot-clearview.sh </dev/null >/dev/null 2>&1 &' >> /tmp/post_startup.new
echo 'exit 0' >> /tmp/post_startup.new
cat /tmp/post_startup.new > $P
# The running sshd keeps the PermitRootLogin it read at start ("no") until it re-reads its
# config, so without this root by key is refused until the next boot and, with sudo gone, there
# is no admin path at all. SIGHUP makes sshd re-exec with the new config;
# open sessions (including the one running this script) stay up.
# slay's exit status is the number of processes signalled (1 = success), so send the HUP with
# the shell's kill and check that instead.
P_SSHD=$(/system/bin/slay -p sshd)
if [ -n "$P_SSHD" ] && kill -HUP $P_SSHD; then
    echo "sshd ($P_SSHD) reloaded (PermitRootLogin prohibit-password now live)"
else
    echo "WARNING: sshd NOT reloaded: root SSH stays refused until reboot; keep this root shell open"
fi
echo "== lockdown: sudo/abuild groups + grants =="
grep -E "^(sudo|abuild|sensor):" /etc/group
grep -nE "%(sudo|abuild)" /etc/sudoers.d/00-sudo /etc/sudoers.d/01-abuild
echo "== remaining NOPASSWD (should be none) =="
grep -n "^[^#].*NOPASSWD" /etc/sudoers /etc/sudoers.d/* || echo none
