# Sourced by the scripts that reach the console; they set $host first.
# The key is ~/.ssh/pop_r36s, or $R36S_KEY. The console's own key is written to
# local/known_hosts at the first connection and has to be the same ever after.
[[ $host =~ ^[a-zA-Z0-9._-]+$ && $host != -* ]] || { echo "Not an address: $host" >&2; exit 1; }
key=${R36S_KEY:-$HOME/.ssh/pop_r36s}
if [[ ! -s $key ]]; then
    cat >&2 <<TEXT
There is no SSH key $key. Make one and give it to the console; its root
password is in Settings -> Network -> SSH:
  ssh-keygen -t ed25519 -f '$key' -N ''
  ssh-copy-id -i '$key.pub' root@$host
TEXT
    exit 1
fi
mkdir -p local
remote="root@$host"
ssh_cmd=(ssh -T -F /dev/null -i "$key" -o IPQoS=none -o BatchMode=yes
         -o ConnectTimeout=8 -o ServerAliveInterval=5 -o ServerAliveCountMax=3
         -o IdentitiesOnly=yes -o StrictHostKeyChecking=accept-new -o HostKeyAlias=pop-r36s
         -o UserKnownHostsFile="$PWD/local/known_hosts")
