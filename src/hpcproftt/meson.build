# SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
#
# SPDX-License-Identifier: Apache-2.0

_srcs = files('Args.cpp', 'main.cpp')

hpcproftt = executable(
  'hpcproftt',
  version_cpp,
  _srcs,
  common_srcs,
  implicit_include_directories: false,
  dependencies: [common_deps, iga_dep, libdw_dep, libelf_dep, lzma_dep, xerces_dep],
  install: get_option('buildtype') == 'debug',
)

_devenv = environment()
_devenv.prepend('PATH', meson.current_build_dir())
meson.add_devenv(_devenv)
