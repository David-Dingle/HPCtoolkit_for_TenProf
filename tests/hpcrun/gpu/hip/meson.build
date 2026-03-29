# SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
#
# SPDX-License-Identifier: Apache-2.0

if not rocm_dep.found() or not has_hip
  subdir_done()
endif

# Small helper that exits 77 (skip) when no ROCm/HIP GPU devices are present
# at runtime.  Passed as the first argument to every test so the shell script
# can run it before attempting anything that requires real hardware.
_hip_check = custom_target(
  output: 'hip-check',
  command: hip_ld,
  input: hip.process(files('hip-check.hip.cpp')),
)

_tstexe_vecadd_hip = custom_target(
  output: 'tstexe-vecadd-hip',
  command: hip_ld,
  input: hip.process(files('vecadd.hip.cpp')),
)

_tst = find_program(files('tst-amd-vecadd-produces-profiles'))
foreach event : ['gpu=rocm']
  test(
    f'Measurement of tstexe-vecadd-hip produces profiles (@event@)',
    _tst,
    args: [_hip_check, hpctesttool, hpcrun, _tstexe_vecadd_hip, event, ''],
    suite: ['hpcrun', 'rocm'],
    depends: hpcrun_test_depends,
  )
  test(
    f'Measurement of tstexe-vecadd-hip with tracing produces profiles (@event@)',
    _tst,
    args: [_hip_check, hpctesttool, hpcrun, _tstexe_vecadd_hip, event, '-t'],
    suite: ['hpcrun', 'rocm'],
    depends: hpcrun_test_depends,
  )
  test(
    f'Measurement of tstexe-vecadd-hip with boosted tracing produces profiles (@event@)',
    _tst,
    args: [_hip_check, hpctesttool, hpcrun, _tstexe_vecadd_hip, event, '-tt'],
    suite: ['hpcrun', 'rocm'],
    depends: hpcrun_test_depends,
  )
endforeach
