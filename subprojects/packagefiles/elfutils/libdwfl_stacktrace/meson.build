# SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
#
# SPDX-License-Identifier: MIT

install_headers('libdwfl_stacktrace.h')

_srcs = files(
  'dwflst_process_tracker.c',
  'dwflst_sample_frame.c',
  'dwflst_tracker_dwfltab.c',
  'dwflst_tracker_elftab.c',
  'dwflst_tracker_find_elf.c',
  'libdwfl_stacktrace_next_prime.c',
)

libdwfl_stacktrace_lib = static_library(
  'dwfl_stacktrace',
  _srcs,
  pic: true,
  include_directories: include_directories(
    '../libelf',
    '../libebl',
    '../libdw',
    '../libdwelf',
    '../libdwfl',
  ),
)
libdwfl_stacktrace_headers = _eu_headers
