#!/bin/sh
# Run a command on the VM as qnxuser.
. "$(dirname "$0")/theatre-env.sh"
exec ssh $CV_SSH_OPTS qnxuser@127.0.0.1 "$@"
