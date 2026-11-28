#!/usr/bin/env python3
# SPDX-License-Identifier: BSL-1.0
# Upgrade lgr100-nondesktop without crashing gnome-shell.
#
# keepalive <= 1-7 closes its leased DRM fd before mutter revokes the lease;
# mutter 51 then crashes on the failed revoke (ENOENT). This script (run as
# root) takes a copy of the running keepalive's lease fd with pidfd_getfd,
# so the kernel lease stays alive until mutter has revoked it, then installs
# the package, restarts the user unit and only afterwards drops the copy.
#
# usage: sudo python3 -I safe-keepalive-upgrade.py <user> <package.pkg.tar.zst>... [user unit]
#   unit defaults to lgr100-keepalive.service; for monado.service the unit is
#   stopped (not restarted), socket activation starts the new one on demand.
import ctypes, os, subprocess, sys, time

SYS_pidfd_getfd = 438
libc = ctypes.CDLL(None, use_errno=True)

user, rest = sys.argv[1], sys.argv[2:]
unit = rest.pop() if rest and rest[-1].endswith('.service') else 'lgr100-keepalive.service'
pkgs = rest
restart = unit == 'lgr100-keepalive.service'
uid = int(subprocess.check_output(['id', '-u', user]).strip())
env = dict(os.environ, XDG_RUNTIME_DIR=f'/run/user/{uid}')


def userctl(*args, check=True):
    return subprocess.run(['runuser', '-u', user, '--', 'systemctl', '--user', *args],
                          env=env, check=check, capture_output=True, text=True).stdout.strip()


held = []
pid = int(userctl('show', '-p', 'MainPID', '--value', unit) or 0)
if pid:
    pidfd = os.pidfd_open(pid)
    for name in os.listdir(f'/proc/{pid}/fd'):
        if os.readlink(f'/proc/{pid}/fd/{name}').startswith('/dev/dri/'):
            fd = libc.syscall(SYS_pidfd_getfd, pidfd, int(name), 0)
            if fd < 0:
                sys.exit(f'pidfd_getfd failed: {os.strerror(ctypes.get_errno())}')
            held.append(fd)
    os.close(pidfd)
print(f'{unit} pid {pid}, holding {len(held)} DRM fd copies')

try:
    if not restart:
        userctl('stop', unit)
    subprocess.run(['pacman', '-U', '--noconfirm', *pkgs], check=True)
    userctl('daemon-reload')
    if restart:
        userctl('restart', unit)
    time.sleep(3)  # mutter revokes the old lease, new keepalive gets a new one
finally:
    for fd in held:
        os.close(fd)
print(unit, userctl('is-active', unit, check=False))
