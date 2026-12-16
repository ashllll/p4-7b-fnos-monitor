#!/usr/bin/env python3
"""Host-only recovery test: real launch entry, root supervisor and reader protocol.

No Docker socket or real privilege change: the server child runs an in-process
request loop while the supervisor/readers use real fork, socketpair and SCM_RIGHTS.
"""
import importlib.util
import json
import os
import select
import signal
import socket
import sys
import tempfile
import time
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

sys.dont_write_bytecode = True
BASE = Path(__file__).resolve().parent / 'nasscreencompanion'
sys.path.insert(0, str(BASE / 'app/server'))
import docker_api as api

spec = importlib.util.spec_from_file_location('docker_launch_recovery', BASE / 'cmd/docker_launch.py')
launch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(launch)


def take_action(command):
    path = os.environ['TEST_RECOVERY_STATE']
    with open(path, encoding='utf-8') as stream:
        state = json.load(stream)
    actions = state.get(command, [])
    action = actions.pop(0) if actions else 'ok'
    state[command] = actions
    temporary = '%s.%d.tmp' % (path, os.getpid())
    with open(temporary, 'w', encoding='utf-8') as stream:
        json.dump(state, stream)
    os.replace(temporary, path)
    return action


def peripheral_action(command):
    action = take_action(command)
    if action == 'death':
        os._exit(17)
    if action == 'stop':
        os.kill(os.getpid(), signal.SIGSTOP)
    return action


def fake_snapshot(limit, metrics=False):
    action = peripheral_action('R')
    if action == 'oversize':
        return {'rows': [{'n': 'x' * (api.MAX_FRAME + 1024)}], 'total': 1, 'ts': 1}
    return {'rows': [{'n': 'alpha', 'up': True, 's': 'Up'}], 'total': 1, 'ts': 123}


def fake_mpt_temperatures():
    action = peripheral_action('T')
    if action == 'oversize':
        return {'rows': [{'n': 'x' * (api.MAX_FRAME + 1024)}], 'errors': [], 'ts': 1}
    return {'rows': [{'n': 'mpt3sas IOC', 'dev': 'mpt', 'dn': 'HBA', 'ch': 'IOC', 'c': 42.0}],
            'errors': [], 'ts': 123}


def server_loop(cmd_fd, reply_fd):
    pending = b''
    while True:
        chunk = os.read(cmd_fd, 64)
        if not chunk:
            return
        pending += chunk
        while b'\n' in pending:
            line, pending = pending.split(b'\n', 1)
            try:
                if line == b'R':
                    data = api.containers()
                elif line == b'T':
                    data = api.controller_temperatures()
                else:
                    raise ValueError('unknown test command')
                reply = {'ok': True, 'data': data}
            except BaseException as exc:
                reply = {'ok': False, 'type': type(exc).__name__, 'error': str(exc)}
            os.write(reply_fd, (json.dumps(reply) + '\n').encode())


class DockerRecoveryTests(unittest.TestCase):
    def test_spawn_reader_fork_failure_closes_socketpair(self):
        sockets = []
        real_pair = socket.socketpair

        def tracked(*args, **kwargs):
            pair = real_pair(*args, **kwargs)
            sockets.extend(pair)
            return pair

        with patch.object(launch.socket, 'socketpair', side_effect=tracked), \
             patch.object(launch.os, 'fork', side_effect=OSError('fork failed')):
            with self.assertRaises(OSError):
                launch._spawn_reader(None, 0, os.getpid())
        self.assertEqual(len(sockets), 2)
        self.assertTrue(all(s.fileno() == -1 for s in sockets))

    def test_transport_recovers_and_receipt_uses_supervisor_pid(self):
        with tempfile.TemporaryDirectory() as tmp:
            state_path = os.path.join(tmp, 'state.json')
            log_path = os.path.join(tmp, 'service.log')
            cmd_r, cmd_w = os.pipe()
            reply_r, reply_w = os.pipe()
            pid = os.fork()
            if pid == 0:
                try:
                    os.close(cmd_w)
                    os.close(reply_r)
                    os.environ['TEST_RECOVERY_STATE'] = state_path
                    launch.snapshot = fake_snapshot
                    launch.mpt_temperatures = fake_mpt_temperatures
                    launch.trusted_code = lambda path: None
                    # Synthetic non-root identity: CI runs as root, but production rejects uid/gid 0.
                    identity = {'uid': 0, 'gid': 0}
                    launch.pwd.getpwnam = lambda name: SimpleNamespace(pw_uid=1234)
                    launch.grp.getgrnam = lambda name: SimpleNamespace(gr_gid=1234)
                    launch.os.getuid = lambda: identity['uid']
                    launch.os.getgid = lambda: identity['gid']
                    launch.os.setgroups = lambda groups: None
                    launch.os.setgid = lambda value: identity.__setitem__('gid', value)
                    launch.os.setuid = lambda value: identity.__setitem__('uid', value)

                    def fake_execv(executable, argv):
                        server_loop(cmd_r, reply_w)
                        os._exit(0)

                    launch.os.execv = fake_execv
                    sys.argv = ['docker_launch.py', '--user', 'test-package', '--group', 'test-package',
                                '--python', '/test/python', '--server', '/test/server.py', '--log', log_path]
                    code = launch.main()
                    os._exit(0 if code == -signal.SIGTERM else 1)
                except BaseException:
                    os._exit(2)

            os.close(cmd_r)
            os.close(reply_w)
            pending = b''

            def set_actions(**actions):
                state = {'R': list(actions.get('R', [])), 'T': list(actions.get('T', []))}
                temporary = state_path + '.set'
                with open(temporary, 'w', encoding='utf-8') as stream:
                    json.dump(state, stream)
                os.replace(temporary, state_path)

            def call(kind):
                nonlocal pending
                os.write(cmd_w, (kind + '\n').encode())
                deadline = time.monotonic() + 20
                while b'\n' not in pending:
                    remaining = deadline - time.monotonic()
                    if remaining <= 0:
                        raise AssertionError('server reply timed out')
                    ready, _, _ = select.select([reply_r], [], [], remaining)
                    if not ready:
                        raise AssertionError('server reply timed out')
                    chunk = os.read(reply_r, 65536)
                    if not chunk:
                        raise AssertionError('server closed reply pipe')
                    pending += chunk
                line, pending = pending.split(b'\n', 1)
                return json.loads(line)

            def expect_ok(reply, kind):
                self.assertTrue(reply['ok'], reply)
                if kind == 'R':
                    self.assertEqual(reply['data']['rows'][0]['n'], 'alpha')
                else:
                    self.assertEqual(reply['data']['rows'][0]['c'], 42.0)

            def expect_error(reply, error_type, kind=None):
                self.assertFalse(reply['ok'], reply)
                self.assertEqual(reply['type'], error_type, reply)

            try:
                set_actions()
                expect_ok(call('R'), 'R')
                expect_ok(call('T'), 'T')

                set_actions(R=['death'])
                expect_error(call('R'), 'ConnectionError')
                expect_ok(call('R'), 'R')
                expect_ok(call('T'), 'T')

                set_actions(R=['stop'])
                expect_error(call('R'), 'TimeoutError')
                expect_ok(call('R'), 'R')
                expect_ok(call('T'), 'T')

                set_actions(R=['oversize'])
                expect_error(call('R'), 'OSError')
                expect_ok(call('R'), 'R')
                expect_ok(call('T'), 'T')

                set_actions(R=['death'])
                expect_error(call('R'), 'ConnectionError')
                expect_ok(call('R'), 'R')
                set_actions(T=['oversize'])
                expect_error(call('T'), 'OSError')
                expect_ok(call('T'), 'T')
                expect_ok(call('R'), 'R')

                set_actions(R=['death'])
                expect_error(call('R'), 'ConnectionError')
                set_actions(T=['death'])
                expect_error(call('T'), 'ConnectionError')
                expect_ok(call('T'), 'T')
                expect_ok(call('R'), 'R')
            finally:
                try:
                    os.kill(pid, signal.SIGTERM)
                except ProcessLookupError:
                    pass
                deadline = time.monotonic() + 4
                status = None
                while time.monotonic() < deadline:
                    found, status = os.waitpid(pid, os.WNOHANG)
                    if found:
                        break
                    time.sleep(0.02)
                else:
                    os.kill(pid, signal.SIGKILL)
                    _, status = os.waitpid(pid, 0)
                os.close(cmd_w)
                os.close(reply_r)
                self.assertIsNotNone(status)
                self.assertTrue(os.WIFEXITED(status), status)
                self.assertEqual(os.WEXITSTATUS(status), 0)


if __name__ == '__main__':
    unittest.main()
