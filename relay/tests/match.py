"""Run the native Windows clients against the actual room logic on a local Deno adapter."""
from pathlib import Path
import base64
import http.client
import math
import re
import os
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
engine = Path(sys.argv[1]).resolve()
deno = sys.argv[2] if len(sys.argv) > 2 else 'deno'
one_way_ms = int(sys.argv[3]) if len(sys.argv) > 3 else 0

def upgrade(port, role, signature):
    conn = http.client.HTTPConnection('127.0.0.1', port, timeout=4)
    conn.request('GET', f'/v1/{role}/123456789/{signature}', headers={
        'Connection': 'Upgrade', 'Upgrade': 'websocket', 'Sec-WebSocket-Version': '13',
        'Sec-WebSocket-Key': base64.b64encode(os.urandom(16)).decode()})
    status = conn.getresponse().status
    return conn, status

with subprocess.Popen([deno, 'run', '--allow-net=127.0.0.1', str(root/'relay/tests/local.mjs'), str(one_way_ms),
                       '400' if one_way_ms else '0'],
                      stdout=subprocess.PIPE, text=True) as server:
    try:
        line = server.stdout.readline()
        assert line.startswith('PORT '), line
        port = int(line.split()[1])
        host, status = upgrade(port, 'host', '1'*16)
        assert status == 101, status
        for role, build, expected in [('host', '1'*16, 409), ('join', '2'*16, 412)]:
            conn, status = upgrade(port, role, build)
            conn.close()
            assert status == expected, (role, status)
        guest, status = upgrade(port, 'join', '1'*16)
        assert status == 101, status
        third, status = upgrade(port, 'join', '1'*16)
        third.close()
        assert status == 409, status
        host.close()
        guest.close()
        with tempfile.TemporaryDirectory(dir=engine.parent) as temp:
            staged = Path(temp)/engine.name
            shutil.copy2(engine, staged)
            (staged.parent/'coop-relay.txt').write_text(f'http://127.0.0.1:{port}\n', encoding='ascii')
            minimum = min(12, math.ceil(one_way_ms * 54.7068 / 1000))
            subprocess.run([sys.executable, str(root/'engine/tests/private_coop.py'), str(staged), '--relay',
                            '--min-delay-frames', str(minimum)],
                           check=True, timeout=130)
            matches = {}
            for path in (staged.parent/'logs').glob('*.log'):
                log = path.read_text(encoding='utf-8')
                match = re.search(r'event=start .*?match=([0-9a-f]{16}).*?role=(host|guest)', log)
                assert match and 'event=end' in log, path
                matches.setdefault(match[1], {})[match[2]] = log
            assert len(matches) == 2 and all(set(pair) == {'host','guest'} for pair in matches.values())
            complete, = [pair for pair in matches.values() if 'frame=1700 event=end' in pair['host']]
            for log in complete.values():
                assert 'event=sample' in log and 'event=rtt' in log
                if one_way_ms:
                    assert 'event=waiting' in log
                    gaps = re.findall(r'event=slow stage=rx_gap ms=([\d.]+)', log)
                    assert any(float(gap) >= 300 for gap in gaps), gaps
            if not one_way_ms:
                for outcome in ('loss', 'win'):
                    subprocess.run([sys.executable, str(root/'engine/tests/private_coop.py'), str(staged),
                                    '--relay', '--rematch', outcome], check=True, timeout=170)
                (staged.parent/'coop-partner.txt').write_text('123456780 00000000000000af\n', encoding='ascii')
                subprocess.run([sys.executable, str(root/'engine/tests/private_coop.py'), str(staged),
                                '--relay', '--partner', '--trios', '--rematch', 'loss'], check=True, timeout=170)
        print('Relay refused room collision, wrong build and a third player')
    finally:
        server.terminate()
