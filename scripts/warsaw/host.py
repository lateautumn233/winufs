#!/usr/bin/env python3
"""Run PowerShell on the Windows debug host, or copy files to it.

  host.py ps [ARGS...] < script.ps1      run stdin; ARGS are passed to it as $args / param()
  host.py run FILE.ps1 [ARGS...]         run a local script file with arguments
  host.py put SRC... [--to DIR]          scp to D:/winufs/remote/pe46/ (or DIR)

Working directory on the host: D:\\winufs\\remote\\pe46 (override with WINUFS_HOST_DIR); PYTHONPATH points at its
deps\\ (pyfatfs). Password: $WINUFS_HOST_PASS or ~/.config/winufs/host.pass (mode 600, never in the repo).
Host (user@address): $WINUFS_HOST or ~/.config/winufs/host. The phone's ADB serial ($WINUFS_SERIAL or
~/.config/winufs/serial) is passed to the scripts as $env:WINUFS_SERIAL. Lines that look like keys are dropped from
the output.
"""
import base64
import os
import re
import subprocess
import sys
from pathlib import Path

WORKDIR = os.environ.get('WINUFS_HOST_DIR', r'D:\winufs\remote\pe46')


def local_config(env, name, required):
    """$env, else ~/.config/winufs/NAME: addresses and serials stay out of the repo, like the password"""
    if os.environ.get(env):
        return os.environ[env]
    p = Path.home() / '.config/winufs' / name
    if p.exists():
        return p.read_text().strip()
    if required:
        sys.exit(f'no {name}: set {env} or create {p}')
    return ''


HOST = local_config('WINUFS_HOST', 'host', True)
SERIAL = local_config('WINUFS_SERIAL', 'serial', False)


def password():
    if os.environ.get('WINUFS_HOST_PASS'):
        return os.environ['WINUFS_HOST_PASS']
    p = Path.home() / '.config/winufs/host.pass'
    if not p.exists():
        sys.exit(f'no debug host password: set WINUFS_HOST_PASS or create {p} (chmod 600)')
    return p.read_text().strip()


def ps_quote(a):
    return "'" + a.replace("'", "''") + "'"


def run_ps(body, args):
    script = base64.b64encode(body.encode()).decode()
    ps = ("$ProgressPreference='SilentlyContinue'; "
          f"Set-Location {ps_quote(WORKDIR)}; $env:PYTHONPATH=\"$pwd\\deps\"; $env:PYTHONWARNINGS='ignore'; "
          f"$env:WINUFS_SERIAL={ps_quote(SERIAL)}; "
          f"$__s=[scriptblock]::Create([Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('{script}'))); "
          "try { & $__s " + ' '.join(ps_quote(a) for a in args) +
          " } catch { 'ERROR: ' + ($_ | Out-String); exit 1 }")
    env = dict(os.environ, SSHPASS=password())
    # the Windows command line is limited to 8191 characters: only a bootstrap goes there, the script via stdin.
    # The bootstrap reads up to an end marker line: stdin EOF does not always reach the remote PowerShell, and
    # ReadToEnd() then waits forever.
    boot = ("$__l=New-Object Collections.Generic.List[string]; "
            "while ($true) { $__x=[Console]::In.ReadLine(); if ($__x -eq $null -or $__x -eq '#__WINUFS_END__') { break }; "
            "$__l.Add($__x) }; Invoke-Expression ($__l -join [char]10)")
    cmd = ['sshpass', '-e', 'ssh', '-o', 'ConnectTimeout=6', HOST,
           'powershell -NoProfile -NonInteractive -EncodedCommand ' + base64.b64encode(boot.encode('utf-16le')).decode()]
    r = subprocess.run(cmd, input=(ps + '\n#__WINUFS_END__\n').encode(), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
    try:
        text = r.stdout.decode('utf-8')
    except UnicodeDecodeError:
        text = r.stdout.decode('gbk', 'replace')    # error text from a Chinese-locale console
    for line in text.splitlines():
        if line.startswith(('#< CLIXML', '<Objs ')):
            continue                    # PowerShell progress records on stderr
        if not re.search(r'key=|key:|[a-z0-9]{7,}\.[a-z0-9]{7,}\.', line, re.I):
            print(line)
    return r.returncode


def put(argv):
    dest = 'D:/winufs/remote/pe46/'
    if '--to' in argv:
        i = argv.index('--to')
        dest = argv[i + 1]
        argv = argv[:i] + argv[i + 2:]
    env = dict(os.environ, SSHPASS=password())
    return subprocess.call(['sshpass', '-e', 'scp', '-r', *argv, f'{HOST}:{dest}'], env=env)


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in ('ps', 'run', 'put'):
        sys.exit(__doc__)
    mode, rest = sys.argv[1], sys.argv[2:]
    if mode == 'ps':
        sys.exit(run_ps(sys.stdin.read(), rest))
    if mode == 'run':
        sys.exit(run_ps(Path(rest[0]).read_text(), rest[1:]))
    sys.exit(put(rest))


if __name__ == '__main__':
    main()
