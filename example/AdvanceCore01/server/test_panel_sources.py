import unittest
from unittest.mock import patch
from panel_sources import battery_ranking, core_alarms
from home_assistant import ha_alarms


class BatteryRankingTests(unittest.TestCase):
    def row(self, entity, value, device=None, **extra):
        return dict(entity_id='sensor.' + entity, state=value, device_id=device,
                    device_class='battery', unit='%', name=entity, **extra)

    def test_numeric_order_and_zero_battery(self):
        rows = [self.row('full', '100'), self.row('empty', '0'), self.row('low', '9.5')]
        result, total = battery_ranking(rows)
        self.assertEqual([x['percent'] for x in result], [0, 9.5, 100])
        self.assertEqual(total, 3)

    def test_ignore_unavailable_invalid_values_and_voltage(self):
        rows = [self.row(str(i), x) for i, x in enumerate(['unknown', 'unavailable', 'nan', 'inf', '-1', '101', None])]
        voltage = self.row('voltage', '3.2')
        voltage['unit'] = 'V'
        rows += [voltage, self.row('valid', '18')]
        self.assertEqual(battery_ranking(rows), ([{'name': 'valid', 'percent': 18.0}], 1))

    def test_one_row_per_device_uses_lowest_sensor(self):
        rows = [self.row('one', '55', 'device1'), self.row('two', '12', 'device1'), self.row('three', '20', 'device2')]
        self.assertEqual(battery_ranking(rows, 1), ([{'name': 'two', 'percent': 12.0}], 2))


class CoreAlarmTests(unittest.TestCase):
    @patch.dict('os.environ', {}, clear=True)
    def test_historical_stopped_containers_do_not_raise_alarm(self):
        stopped = [{'name': 'old-job', 'state': 'exited', 'status': 'EXITED'}]
        self.assertEqual(core_alarms({'docker_ok': True}, stopped), [])

    @patch.dict('os.environ', {}, clear=True)
    def test_container_stopped_since_previous_sample_is_prioritized(self):
        stopped = [{'name': 'service', 'state': 'exited', 'status': 'EXITED'}]
        alarms = core_alarms({'docker_ok': True}, stopped, ['service'])
        self.assertEqual(alarms[0]['severity'], 'critical')

    @patch.dict('os.environ', {}, clear=True)
    def test_resource_thresholds_and_unhealthy_container(self):
        bad = [{'name': 'service', 'state': 'running', 'status': 'UNHEALTHY'}]
        alarms = core_alarms({'docker_ok': True, 'disk_percent': 90, 'temp_c': 82}, bad)
        self.assertEqual({x['id'] for x in alarms}, {'disk_percent', 'temp_c', 'docker:service'})


class HAAlarmTests(unittest.TestCase):
    def test_armed_is_not_triggered(self):
        self.assertEqual(ha_alarms([{'entity_id': 'alarm_control_panel.home', 'state': 'armed_away'}]), [])
        self.assertEqual(len(ha_alarms([{'entity_id': 'alarm_control_panel.home', 'state': 'triggered'}])), 1)

    def test_inactive_unknown_and_unavailable_are_not_active(self):
        rows = [{'entity_id': 'binary_sensor.leak', 'state': value} for value in ('off', 'unknown', 'unavailable')]
        self.assertEqual(ha_alarms(rows), [])

    def test_smoke_is_critical_and_problem_is_warning(self):
        rows = [{'entity_id': 'binary_sensor.smoke', 'state': 'on', 'device_class': 'smoke'},
                {'entity_id': 'binary_sensor.issue', 'state': 'on', 'device_class': 'problem'}]
        self.assertEqual([a['severity'] for a in ha_alarms(rows)], ['critical', 'warning'])


if __name__ == '__main__':
    unittest.main()
