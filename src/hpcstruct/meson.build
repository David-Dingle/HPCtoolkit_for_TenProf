# SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
#
# SPDX-License-Identifier: Apache-2.0

subdir('hpcproflm')

# No external shell tools are required: the parallel hpcstruct backend now
# uses direct fork/exec calls instead of a generated Makefile.

_srcs = files(
  'BinUtils.cpp',
  'ElfHelper.cpp',
  'Fatbin.cpp',
  'InputFile.cpp',
  'RelocateCubin.cpp',
  'Struct-Inline.cpp',
  'Struct-Output.cpp',
  'Struct.cpp',
  'VMAInterval.cpp',
  'intel/GPUBlock.cpp',
  'intel/GPUCFG.cpp',
  'intel/GPUCFGFactory.cpp',
  'intel/GPUCodeSource.cpp',
  'intel/GPUFunction.cpp',
  'intel/IntelGPUBinutils.cpp',
  'xml.cpp',
)

_struct_dtd = fs.read(dtd_hpc_structure)
foreach line : _struct_dtd.split('\n')
  if line.contains('Version')
    _struct_dtd_ver = line.strip().split()[2]
    break
  endif
endforeach
_srcs += [
  configure_file(
    output: 'static.data.cpp',
    input: 'static.data.cpp.in',
    configuration: {
      'HPCSTRUCT_DTD': _struct_dtd,
      'HPCSTRUCT_DTD_VERSION': _struct_dtd_ver,
    },
  ),
  fs.copyfile('static.data.h'),  # Needed to compile the above
]

if nvdisasm.found()
  _srcs += files('gpu/CudaCFG.cpp')
endif

if iga_dep.found()
  _srcs += files('intel/GPUCFG_Intel.cpp')
endif

_deps = [
  boost_dep,
  dyninst_dep,
  iga_dep,
  libdw_dep,
  libelf_dep,
  openmp_dep,
  xed_dep,
  zydis_dep,
]

_srcs += common_srcs
_deps += common_deps

# TENPROF Step 4: expose hpcstruct's cubin-IO + common support library (no main)
# so the GPU blame-shift driver (hpcprof/advisor/tensor_blame) can reuse it
# instead of re-enumerating the InputFile/Fatbin/ElfHelper/RelocateCubin cascade.
hpcstruct_support_srcs = _srcs
hpcstruct_support_deps = _deps

hpcstruct = executable(
  'hpcstruct',
  version_cpp,
  _srcs,
  'Args.cpp',
  'main.cpp',
  'MeasDir.cpp',
  'SingleBin.cpp',
  'Structure-Cache.cpp',
  'Structure-Version.cpp',
  dependencies: _deps,
  install: true,
)

hpcstruct_test_depends = [hpcproflm]
test_depends += hpcstruct_test_depends
_env = {
  'HPCTOOLKIT_HPCSTRUCT': hpcstruct.full_path(),
  'HPCTOOLKIT_HPCPROFLM': hpcproflm.full_path(),
}
hpcstruct_test_env = environment(_env)
meson.add_devenv(hpcstruct_test_env)
foreach k, v : _env
  test_env.set(k, v)
endforeach


dotgraph = executable('dotgraph', 'DotGraph.cpp', _srcs, dependencies: _deps)
