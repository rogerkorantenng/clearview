#!/bin/sh
# Run a command on the VM as root. Before seal-image.sh: through qnxuser's stock sudo.
# After it: root by SSH key (install-key.py --root put the key in root's authorized_keys).
# The path is chosen without a failed root login: OpenSSH's per-source penalties would
# otherwise refuse every connection from the host for a while. CV_ROOT=key|sudo skips the check.
# The command travels base64-encoded through the sudo path, so any quoting in it survives.
. "$(dirname "$0")/theatre-env.sh"
mode=$CV_ROOT
if [ -z "$mode" ]; then
    mode=key
    ssh $CV_SSH_OPTS qnxuser@127.0.0.1 "echo qnxuser | sudo -S -p '' true 2>/dev/null && echo sudo-ok" 2>/dev/null | grep -q sudo-ok && mode=sudo
fi
if [ "$mode" = key ]; then
    exec ssh $CV_SSH_OPTS root@127.0.0.1 "$1"
fi
b=$(printf '%s' "$1" | base64 -w0)
exec ssh $CV_SSH_OPTS qnxuser@127.0.0.1 "echo qnxuser | sudo -S -p '' sh -c \"\$(echo $b | base64 -d)\""
