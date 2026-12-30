"""Run with paths to scalar_diagnostics_v3, atto-index and a declared revision."""
import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path

tool, index, revision = sys.argv[1:]
unit = 'src/main.atto'
reports = []


def check(body, status, codes):
    source = 'fnc main() : int { ' + body + ' }'
    result = subprocess.run([tool, revision, unit], input=source.encode(), capture_output=True)
    assert result.returncode == status, (result.returncode, result.stderr)
    report = json.loads(result.stdout)
    expected = dict(unit=unit, compiler='forge-scalar', compiler_version='diagnostics-v3',
                    compiler_git_sha=revision, backend='forge', target='scalar',
                    source_sha256=hashlib.sha256(source.encode()).hexdigest())
    assert all(report[key] == value for key, value in expected.items())
    assert report['outcome'] == ('accepted' if status == 0 else 'rejected')
    assert [d['code'] for d in report['diagnostics']] == codes, report
    reports.append(json.dumps(dict(report=report, source=source, expected=expected)))
    return report['diagnostics']


check('return 1;', 0, [])
warn = 'W_REDUNDANT_VAL_MUT'
ds = check('val mut int x = 1;\nval mut int y = 2; return x+y;', 0, [warn, warn])
assert [d['position'] for d in ds] == [dict(line=1, col=24), dict(line=2, col=5)]
check('val mut int x = 1; return missing;', 1, [warn, 'E_UNBOUND_LOCAL'])
check('rt fail;', 1, ['E_REMOVED_RT_FAIL'])
check('throw!x;', 1, ['E_BANG_KEYWORD_WHITESPACE'])
for sha, path, source in [('0'*40, unit, b''), (revision, '../x.atto', b''),
                          (revision, unit, b'a'*16385), (revision, unit, b'unsafe')]:
    result = subprocess.run([tool, sha, path], input=source, capture_output=True)
    assert result.returncode == 2 and not result.stdout

with tempfile.TemporaryDirectory() as tmp:
    db = str(Path(tmp)/'events.db')
    def cli(command, *args, data=None):
        return json.loads(subprocess.check_output([index, 'diagnostics', command, db, *args],
                                                  text=True, input=data))
    assert cli('import', data='\n'.join(reports))['reports_added'] == 5
    history = cli('history', warn)['history']
    assert len(history) == 2
    assert [r['inspection']['outcome'] for r in history] == ['rejected','accepted']
    assert history[0]['inspection']['catalog_entries'][1]['reported'] == 'E_UNBOUND_LOCAL'
    assert history[1]['inspection']['catalog_entries'][0]['definition']['severity'] == 'warning'
    assert len(cli('history', 'E_BANG_KEYWORD_WHITESPACE')['history']) == 1
print('Five native reports indexed. Four invalid or unsupported requests declined.')
