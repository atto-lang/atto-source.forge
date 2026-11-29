"""Mutation checks of the actual stackful scheduler lifecycle regression.

Each temporary source edit must compile, then fail with the regression's
abort assertion. Compiler failure or timeout is not a killed mutant.
"""
from pathlib import Path
import resource
import signal
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SCHED = 'runtime/ActorCooperativeScheduler.hpp'
ROSTER = 'runtime/CoverageActorRosterV1.hpp'
MUTANTS = (
    ('lost_admission', SCHED, 'if (!coverage_.admit(id)) {', 'if (false) {'),
    ('lost_receipt', SCHED, 'coverage_.retire(actor.id, actor.coverage_bank);', '(void)actor;'),
    ('unfrozen_export', ROSTER, 'if (!frozen_ || count_ == 0 || retired_ != count_)', 'if (count_ == 0 || retired_ != count_)'),
    ('lost_enter', SCHED, 'Coverage::template hit<coverage_v1::Event::Enter>(actor.coverage_bank);', '(void)actor;'),
    ('lost_return', SCHED, 'Coverage::template hit<coverage_v1::Event::Return>(actor.coverage_bank);', '(void)actor;'),
    ('lost_cancel', SCHED, 'Coverage::template hit<coverage_v1::Event::Cancel>(actor.coverage_bank);', '(void)actor;'),
    ('lost_fault', SCHED, 'Coverage::template hit<coverage_v1::Event::Fault>(actor.coverage_bank);', '(void)actor;'),
    ('repeat_publish', 'runtime/CoverageSchedulerLifecycleV1.hpp', 'if (published_) return Status::Pending;', 'if (false) return Status::Pending;'),
    ('shutdown_fault_qualifies', SCHED, 'if (actor.stopping) coverage_.invalidate();', '(void)actor;'),
)


def run():
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    with tempfile.TemporaryDirectory(prefix='coverage-scheduler-') as directory:
        work = Path(directory)
        for name, path, old, new in (('baseline', SCHED, '', ''), *MUTANTS):
            override = work / name
            override.mkdir()
            if old:
                source = (ROOT / path).read_text()
                if source.count(old) != 1:
                    raise RuntimeError(f'{name}: mutation anchor missing or ambiguous')
                dest = override / path
                dest.parent.mkdir(parents=True)
                dest.write_text(source.replace(old, new, 1))
            exe = override / 'test'
            subprocess.run(['g++', '-std=c++20', '-O0', '-Wall', '-Wextra', '-Werror',
                '-I', str(override), '-I', str(ROOT), '-pthread',
                str(ROOT / 'verification/coverage_scheduler_lifecycle_test.cpp'),
                str(ROOT / 'runtime/actor.cpp'), '-o', str(exe)], check=True, timeout=60)
            result = subprocess.run([str(exe)], timeout=30, capture_output=True)
            want = 0 if name == 'baseline' else -signal.SIGABRT
            if result.returncode != want:
                raise RuntimeError(f'{name}: expected {want}, got {result.returncode}: {result.stderr!r}')
            print(f'{name}: expected result observed', flush=True)
    print(f'{len(MUTANTS)}/{len(MUTANTS)} actual scheduler mutants detected', flush=True)


if __name__ == '__main__':
    run()
