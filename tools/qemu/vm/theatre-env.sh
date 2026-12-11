# Shared settings for the QEMU helper scripts. Override with environment variables.
#   CV_VM    VM directory (default ~/theatre-vm)
#   CV_PORT  host port forwarded to the guest's SSH (default 6022)
#   CV_KEY   private key whose .pub was installed by install-key.py (default ~/theatre-vm/theatre.key)
CV_VM=${CV_VM:-$HOME/theatre-vm}
CV_PORT=${CV_PORT:-6022}
CV_KEY=${CV_KEY:-$HOME/theatre-vm/theatre.key}
CV_SSH_OPTS="-i $CV_KEY -o IdentitiesOnly=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -p $CV_PORT"
