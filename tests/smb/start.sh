#!/bin/sh
set -e
id v7user >/dev/null 2>&1 || useradd -M -s /usr/sbin/nologin v7user
id someoneelse >/dev/null 2>&1 || useradd -M -s /usr/sbin/nologin someoneelse
printf 'v7-test-pass\nv7-test-pass\n' | smbpasswd -s -a v7user
printf 'other-pass\nother-pass\n' | smbpasswd -s -a someoneelse
# V7_SMB1=1: an old server that speaks SMB1 (NT1) only - V7 must refuse it, never fall back to it
conf=/etc/samba/smb.conf
[ "${V7_SMB1:-0}" = 1 ] && conf=/etc/samba/smb-nt1.conf
exec smbd --foreground --no-process-group --debug-stdout -s "$conf"
