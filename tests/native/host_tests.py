"""Bounded native host framing and real current-user IPC checks on Windows."""
import json
import os
from pathlib import Path
import struct
import subprocess
import time
import tempfile
import csv

root = Path(__file__).resolve().parents[2]
binary = root / 'build' / 'native'
flags = subprocess.CREATE_NO_WINDOW
config_directory = tempfile.TemporaryDirectory(prefix='companion-host-config-')
sid = next(csv.reader(subprocess.check_output(['whoami', '/user', '/fo', 'csv', '/nh'], creationflags=flags).decode().strip().splitlines()))[1]
config_path = Path(config_directory.name) / 'config.json'
config_path.write_text(json.dumps({'schemaVersion': 1, 'extensionId': 'a' * 32, 'hostName': 'org.material_companion.host', 'ownerSid': sid}, sort_keys=True, separators=(',', ':')), encoding='utf-8')
env = dict(os.environ, MATERIAL_COMPANION_HOST_CONFIG=str(config_path))

def call(payload, origin='chrome-extension://' + 'a' * 32 + '/'):
    return subprocess.run([str(binary / 'companion-host.exe'), origin], input=payload,
                          capture_output=True, env=env, creationflags=flags, timeout=12)

def frame(data):
    return struct.pack('<I', len(data)) + data

assert call(b'', 'chrome-extension://' + 'b' * 32 + '/').returncode == 2
assert call(b'\x01\x00').returncode == 3
assert call(struct.pack('<I', 262145)).returncode == 3
assert call(frame(b'{"method":"approve","request":{},"version":1}')).returncode == 6
assert call(frame(b'{"method":"query","request":{},"version":1,"version":1}')).returncode == 6

temporary_store = tempfile.TemporaryDirectory(prefix='companion-ipc-test-')
service = subprocess.Popen([str(binary / 'companion-service.exe'), '--data-root', temporary_store.name], env=env,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                           creationflags=flags)
try:
    time.sleep(0.25)
    assert service.poll() is None, 'service startup unavailable or endpoint already owned'
    duplicate = subprocess.run([str(binary / 'companion-service.exe'), '--data-root', temporary_store.name], env=env, creationflags=flags, capture_output=True, timeout=5)
    assert duplicate.returncode != 0
    assert service.poll() is None
    data = json.dumps({'method': 'hello', 'request': {},
                       'version': 1}, sort_keys=True, separators=(',', ':')).encode()
    answer = call(frame(data))
    assert answer.returncode == 0, answer.returncode
    size = struct.unpack('<I', answer.stdout[:4])[0]
    assert size == len(answer.stdout) - 4
    assert json.loads(answer.stdout[4:]) == {'state': 'ready', 'version': 1, 'capabilities': ['text.sha256'], 'reviewTransport': 'unavailable'}
    invalid_submit = b'{"method":"submit","request":{},"version":1}'
    answer = call(frame(invalid_submit))
    assert json.loads(answer.stdout[4:])['state'] == 'rejected'
    print('PASS 10 native host and live IPC assertions')
finally:
    service.terminate()
    service.wait(timeout=5)
    temporary_store.cleanup()

fixture_store = tempfile.TemporaryDirectory(prefix='companion-review-fixture-')
fixture = subprocess.Popen([str(binary / 'companion-broker-fixture.exe'), fixture_store.name, '--approved-test-fixture'], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=flags)
def message(method, request):
    data = json.dumps({'method': method, 'request': request, 'version': 1}, sort_keys=True, separators=(',', ':')).encode()
    answer = call(frame(data))
    assert answer.returncode == 0, answer.returncode
    return json.loads(answer.stdout[4:])
try:
    time.sleep(0.25)
    assert fixture.poll() is None, 'fixture endpoint unavailable'
    assert message('hello', {})['reviewTransport'] == 'available'
    request = {'requestId': 'roundtrip1', 'projectId': 'fixture', 'scope': 'https://example.com/project', 'url': 'https://example.com/project/page', 'adapterVersion': '1', 'actionId': 'text.sha256', 'text': 'abc', 'targetId': 'submitted-data', 'targetRevision': '1', 'documentId': 'test-document', 'tabId': 'test-tab', 'frameId': '0', 'grantGeneration': 1}
    assert message('submit', request)['state'] == 'pending'
    query = {'projectId': 'fixture', 'requestId': 'roundtrip1'}
    outcome = message('query', query)
    assert outcome['state'] == 'succeeded'
    assert outcome['result'] == 'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad'
    assert message('submit', request)['jobId'] == outcome['jobId']
    changed = dict(request, text='changed')
    assert message('submit', changed)['state'] == 'rejected'
    assert message('cancel', query)['state'] == 'succeeded'
    config_path.unlink()
    payload = json.dumps({'method': 'hello', 'request': {}, 'version': 1}, sort_keys=True, separators=(',', ':')).encode()
    assert call(frame(payload)).returncode != 0
    print('PASS 8 real host/broker/native-approved-fixture roundtrip assertions; no UI approval claim')
finally:
    fixture.terminate()
    fixture.wait(timeout=5)
    fixture_store.cleanup()
    config_directory.cleanup()
