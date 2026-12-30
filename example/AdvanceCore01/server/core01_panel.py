#!/usr/bin/env python3
"""Small read-only metrics bridge for the Core01 e-paper panel (stdlib only)."""
import argparse
import datetime as dt
import hmac
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from home_assistant import fetch_home_assistant
from panel_sources import core_alarms

STATE = Path(os.environ.get('PANEL_STATE', '/run/core01-panel/status.json'))


def cpu_sample():
    values = list(map(int, Path('/proc/stat').read_text().splitlines()[0].split()[1:9]))
    return sum(values), values[3] + values[4]


def collect():
    first = cpu_sample()
    time.sleep(0.3)
    second = cpu_sample()
    total = second[0] - first[0]
    cpu = round(100 * (1 - (second[1] - first[1]) / total), 1) if total else 0
    memory = {line.split(':')[0]: int(line.split()[1]) * 1024
              for line in Path('/proc/meminfo').read_text().splitlines()}
    disk = shutil.disk_usage('/')
    temperature = None
    for hwmon in Path('/sys/class/hwmon').glob('hwmon*'):
        try:
            if (hwmon / 'name').read_text().strip() in ('coretemp', 'k10temp'):
                temperature = max(int(p.read_text()) / 1000 for p in hwmon.glob('temp*_input'))
        except (OSError, ValueError):
            pass
    containers = []
    docker_ok = True
    try:
        output = subprocess.run(['docker', 'ps', '-a', '--format', '{{json .}}'],
                                check=True, capture_output=True, text=True, timeout=15).stdout
        for line in output.splitlines():
            item = json.loads(line)
            status, state = item['Status'], item['State']
            label = ('UNHEALTHY' if '(unhealthy)' in status else
                     'STARTING' if '(health: starting)' in status else
                     'OK' if '(healthy)' in status else
                     'UP' if state == 'running' else state.upper())
            containers.append({'name': item['Names'], 'state': state, 'status': label})
    except (OSError, subprocess.SubprocessError, ValueError, KeyError):
        docker_ok = False
    containers.sort(key=lambda c: (0 if c['status'] in ('UNHEALTHY', 'RESTARTING', 'DEAD')
                                  else 1 if c['state'] == 'running' else 2, c['name']))
    result = {
        'version': 1, 'hostname': 'Core01', 'generated_at': int(time.time()),
        'updated': dt.datetime.now().strftime('%d/%m %H:%M'),
        'cpu_percent': max(0, min(100, cpu)),
        'ram_used_gb': round((memory['MemTotal'] - memory['MemAvailable']) / 2**30, 1),
        'ram_total_gb': round(memory['MemTotal'] / 2**30, 1),
        'ram_percent': round(100 * (1 - memory['MemAvailable'] / memory['MemTotal'])),
        'disk_used_gb': round(disk.used / 2**30, 1),
        'disk_total_gb': round(disk.total / 2**30, 1),
        'disk_percent': round(100 * disk.used / disk.total),
        'temp_c': temperature,
        'uptime_hours': int(float(Path('/proc/uptime').read_text().split()[0]) / 3600),
        'docker_ok': docker_ok,
        'running': sum(c['state'] == 'running' for c in containers),
        'stopped': sum(c['state'] != 'running' for c in containers),
        'container_total': len(containers), 'containers': containers[:10],
    }
    STATE.parent.mkdir(parents=True, exist_ok=True)
    history = STATE.with_name('container-history.json')
    try:
        previously_running = set(json.loads(history.read_text()))
    except (OSError, ValueError, TypeError):
        previously_running = set()
    sources = {s.strip() for s in os.environ.get('PANEL_ALARM_SOURCES', 'core01,ha').split(',')}
    alarms = core_alarms(result, containers, previously_running) if 'core01' in sources else []
    result['ha'], ha_alerts = fetch_home_assistant()
    if 'ha' in sources:
        alarms.extend(ha_alerts)
        if os.environ.get('HA_URL') and not result['ha']['ok']:
            alarms.append({'id': 'ha:unavailable', 'source': 'HA', 'severity': 'warning',
                           'title': 'Home Assistant sin datos', 'detail': result['ha']['error']})
    alarms.sort(key=lambda a: (0 if a['severity'] == 'critical' else 1, a['source'], a['id']))
    result['alarm_count'] = len(alarms)
    result['alarms'] = alarms[:6]
    # Keep stopped services in the observed set until removed or running again.
    # Existing historical jobs do not become alarms on first deployment.
    if docker_ok:
        names = {c['name'] for c in containers}
        observed = (previously_running & names) | {c['name'] for c in containers if c['state'] == 'running'}
        history.write_text(json.dumps(sorted(observed)))
    temporary = STATE.with_suffix('.tmp')
    temporary.write_text(json.dumps(result, separators=(',', ':'), ensure_ascii=True))
    temporary.chmod(0o644)
    temporary.replace(STATE)
    return result


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path != '/status':
            self.send_error(404)
            return
        expected = 'Bearer ' + os.environ['PANEL_TOKEN']
        if not hmac.compare_digest(self.headers.get('Authorization', ''), expected):
            self.send_error(401)
            return
        try:
            payload = STATE.read_bytes()
            data = json.loads(payload)
            if time.time() - data['generated_at'] > 180:
                raise ValueError('stale collector')
        except (OSError, ValueError, KeyError):
            self.send_error(503, 'Metrics unavailable')
            return
        self.send_response(200)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Content-Length', str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)

    def setup(self):
        super().setup()
        self.connection.settimeout(5)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--collect', action='store_true')
    args = parser.parse_args()
    if args.collect:
        collect()
    else:
        if len(os.environ.get('PANEL_TOKEN', '')) < 32:
            raise SystemExit('PANEL_TOKEN must be configured')
        ThreadingHTTPServer((os.environ.get('PANEL_BIND', '127.0.0.1'), 8099), Handler).serve_forever()
