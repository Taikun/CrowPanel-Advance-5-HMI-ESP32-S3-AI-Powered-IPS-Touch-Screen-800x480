"""Pure presentation rules for server alarms and Home Assistant batteries."""
import math
import os
import unicodedata


def display_text(value, limit=48):
    text = unicodedata.normalize('NFKD', str(value)).encode('ascii', 'ignore').decode()
    return ' '.join(text.split())[:limit]


def battery_ranking(rows, limit=10):
    devices = {}
    for row in rows:
        if not isinstance(row, dict) or row.get('device_class') != 'battery' or row.get('unit') != '%':
            continue
        try:
            value = float(row.get('state', ''))
        except (TypeError, ValueError):
            continue
        if not math.isfinite(value) or not 0 <= value <= 100:
            continue
        entity = str(row.get('entity_id', ''))
        if not entity.startswith('sensor.'):
            continue
        device = str(row.get('device_id') or entity)
        item = {'name': display_text(row.get('name') or entity, 38), 'percent': round(value, 1)}
        if device not in devices or value < devices[device]['percent']:
            devices[device] = item
    ranked = sorted(devices.values(), key=lambda row: (row['percent'], row['name']))
    return ranked[:limit], len(ranked)


def core_alarms(metrics, containers, previously_running=()):
    alarms = []

    def alarm(key, title, detail, severity='warning'):
        alarms.append({'id': key, 'source': 'Core01', 'severity': severity,
                       'title': display_text(title), 'detail': display_text(detail)})

    for field, env, default, label, unit in [
        ('cpu_percent', 'PANEL_CPU_WARN', 95, 'CPU alta', '%'),
        ('ram_percent', 'PANEL_RAM_WARN', 90, 'RAM alta', '%'),
        ('disk_percent', 'PANEL_DISK_WARN', 85, 'Disco lleno', '%'),
        ('temp_c', 'PANEL_TEMP_WARN', 80, 'Temperatura alta', ' C'),
    ]:
        value = metrics.get(field)
        if isinstance(value, (int, float)) and value >= float(os.environ.get(env, default)):
            alarm(field, label, f'{value:g}{unit} (limite {float(os.environ.get(env, default)):g}{unit})')
    if not metrics.get('docker_ok'):
        alarm('docker', 'Docker no disponible', 'No se puede consultar el estado', 'critical')
    required = {name.strip() for name in os.environ.get('PANEL_REQUIRED_CONTAINERS', '').split(',') if name.strip()}
    expected = required | set(previously_running)
    all_names = {item['name'] for item in containers}
    for item in containers:
        if item['status'] in ('UNHEALTHY', 'RESTARTING', 'DEAD'):
            alarm('docker:' + item['name'], item['name'], item['status'], 'critical')
        elif item['name'] in expected and item['state'] != 'running':
            alarm('docker:' + item['name'], item['name'], 'Se ha detenido', 'critical')
    for name in sorted(required - all_names):
        alarm('docker:' + name, name, 'Contenedor requerido ausente', 'critical')
    return alarms
