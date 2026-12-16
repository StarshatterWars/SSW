#!/bin/bash
# One-time staging on a fresh Ubuntu host. No migration or live saves.
set -euo pipefail
cd "$(dirname "$0")"
archive=FractalEconomy-linux-x86_64-20261216-SG1.tar.gz
dest=/opt/ssw/sg1
unit=ssw-economy.service
[[ $EUID == 0 && $(uname -m) == x86_64 ]]
for item in "$dest" /etc/systemd/system/$unit /var/lib/ssw-economy; do
    if [[ -e $item || -L $item ]]; then echo "Already exists: $item" >&2; exit 1; fi
done
if id ssw-economy &>/dev/null || systemctl cat "$unit" &>/dev/null || [[ -n $(ss -Hlt 'sport = :17881') ]]; then
    echo "Existing service, account or listener. Aborting." >&2
    exit 1
fi
echo "fe17e44b9fe378d93f00224e982b3fb8eb67117d13ccb160326c4bfb522c1157  $archive" | sha256sum -c -
install -d -m 755 /opt/ssw "$dest"
tar --no-same-owner -xzf "$archive" -C "$dest"
(
    cd "$dest"
    echo "c78679e95f6eb9d65347097ede8ebfd61392e53ff136822bf9958954e540d2f0  SHA256SUMS" | sha256sum -c -
    sha256sum -c --quiet SHA256SUMS
    chmod -R a+rX,go-w .
    chmod 755 FractalEconomy
)
useradd --system --user-group --home-dir /var/lib/ssw-economy --shell /usr/sbin/nologin ssw-economy
runuser -u ssw-economy -- python3 -I - "$dest/FractalEconomy" "$dest/GameData" <service_tests.py
systemd-analyze verify "./$unit"
install -m 644 "$unit" /etc/systemd/system/
install -d -o ssw-economy -g ssw-economy -m 700 /var/lib/ssw-economy{,/standby}
systemctl daemon-reload
systemctl start "$unit"
python3 check-standby.py --restart
systemctl enable "$unit"
