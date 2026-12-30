"""Read Home Assistant battery metadata and selected alarms via REST templates."""
import json
import os
from pathlib import Path
import re
from urllib.error import HTTPError, URLError
from urllib.parse import urlsplit
from urllib.request import HTTPRedirectHandler, Request, build_opener

from panel_sources import battery_ranking, display_text

TEMPLATE = r'''
{% set ns = namespace(batteries=[], alarms=[]) %}
{% set selected = __SELECTED__ %}
{% set alarm_classes = __CLASSES__ %}
{% for s in states %}
  {% if s.domain == 'sensor' and s.attributes.get('device_class') == 'battery' and s.attributes.get('unit_of_measurement') == '%' %}
    {% set d = device_id(s.entity_id) %}
    {% set n = (device_attr(d, 'name_by_user') or device_attr(d, 'name')) if d else none %}
    {% set ns.batteries = ns.batteries + [dict(entity_id=s.entity_id, device_id=d, name=n or s.name, state=s.state, device_class='battery', unit='%')] %}
  {% elif s.domain == 'alert' or s.domain == 'alarm_control_panel' or s.entity_id in selected or (s.domain == 'binary_sensor' and s.attributes.get('device_class') in alarm_classes) %}
    {% set ns.alarms = ns.alarms + [dict(entity_id=s.entity_id, name=s.name, state=s.state, device_class=s.attributes.get('device_class', ''))] %}
  {% endif %}
{% endfor %}
{{ dict(batteries=ns.batteries, alarms=ns.alarms) | to_json }}
'''


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def ha_alarms(rows):
    alarms = []
    for row in rows:
        if not isinstance(row, dict):
            continue
        entity, state = str(row.get('entity_id', '')), str(row.get('state', ''))
        domain = entity.split('.')[0]
        active = state == 'triggered' if domain == 'alarm_control_panel' else state in ('on', 'problem', 'alarm', 'triggered')
        if active:
            kind = row.get('device_class', '')
            detail = {'smoke': 'Humo detectado', 'gas': 'Gas detectado', 'carbon_monoxide': 'CO detectado',
                      'moisture': 'Fuga de agua', 'safety': 'Aviso de seguridad',
                      'problem': 'Problema detectado', 'tamper': 'Manipulacion detectada'}.get(kind, state)
            alarms.append({'id': 'ha:' + entity, 'source': 'HA',
                           'severity': 'warning' if kind == 'problem' else 'critical',
                           'title': display_text(row.get('name') or entity), 'detail': display_text(detail)})
    return alarms


def fetch_home_assistant():
    result = {'ok': False, 'error': 'not_configured', 'batteries': [], 'battery_count': 0}
    base = os.environ.get('HA_URL', '').rstrip('/')
    if not base:
        return result, []
    try:
        parts = urlsplit(base)
        if parts.scheme not in ('http', 'https') or not parts.hostname or parts.username or parts.password or parts.query or parts.fragment:
            raise ValueError('Invalid HA URL')
        token = Path(os.environ['HA_TOKEN_FILE']).read_text().strip()
        if not token or '\n' in token or '\r' in token:
            raise ValueError('Invalid token file')
        selected = [s.strip() for s in os.environ.get('HA_ALARM_ENTITIES', '').split(',') if s.strip()]
        if any(not re.fullmatch(r'[a-z_]+\.[a-z0-9_]+', s) for s in selected):
            raise ValueError('Invalid entity ID')
        classes = [s.strip() for s in os.environ.get('HA_ALARM_CLASSES', 'smoke,gas,carbon_monoxide,moisture,safety,problem,tamper').split(',') if s.strip()]
        if any(not re.fullmatch(r'[a-z_]+', s) for s in classes):
            raise ValueError('Invalid device class')
        template = TEMPLATE.replace('__SELECTED__', json.dumps(selected)).replace('__CLASSES__', json.dumps(classes))
        request = Request(base + '/api/template', data=json.dumps({'template': template}).encode(),
                          headers={'Authorization': 'Bearer ' + token, 'Content-Type': 'application/json'})
        with build_opener(NoRedirect()).open(request, timeout=8) as response:
            raw = response.read(1024 * 1024 + 1)
        if len(raw) > 1024 * 1024:
            raise ValueError('Response too large')
        data = json.loads(raw)
        if not isinstance(data, dict) or not isinstance(data.get('batteries'), list) or not isinstance(data.get('alarms'), list):
            raise ValueError('Invalid response')
        ranked, count = battery_ranking(data['batteries'])
        return {'ok': True, 'error': '', 'batteries': ranked, 'battery_count': count}, ha_alarms(data['alarms'])
    except HTTPError as error:
        result['error'] = 'authentication' if error.code in (401, 403) else 'http_error'
    except (OSError, URLError, TimeoutError):
        result['error'] = 'unreachable'
    except (ValueError, KeyError, TypeError):
        result['error'] = 'configuration_or_response'
    return result, []
