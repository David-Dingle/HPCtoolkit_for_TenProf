# SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
#
# SPDX-License-Identifier: Apache-2.0

_srcs = files(
  'accumulators.cpp',
  'args.cpp',
  'attributes.cpp',
  'context.cpp',
  'dataclass.cpp',
  'expression.cpp',
  'finalizer.cpp',
  'finalizers/denseids.cpp',
  'finalizers/directclassification.cpp',
  'finalizers/kernelsyms.cpp',
  'finalizers/logical.cpp',
  'finalizers/struct.cpp',
  'lexical.cpp',
  'metric.cpp',
  'module.cpp',
  'mpi/accumulate-thread.cpp',
  'packedids.cpp',
  'pipeline.cpp',
  'scope.cpp',
  'sink.cpp',
  'sinks/hpctracedb2.cpp',
  'sinks/metadb.cpp',
  'sinks/metricsyaml.cpp',
  'sinks/packed.cpp',
  'sinks/sparsedb.cpp',
  'sinks/torchview.cpp',
  'source.cpp',
  'sources/hpcrun4.cpp',
  'sources/packed.cpp',
  'stdshim/atomic.cpp',
  'stdshim/futex-detail.c',
  'stdshim/shared_mutex.cpp',
  'util/file-posix.cpp',
  'util/log.cpp',
  'util/lzmastream.cpp',
  'util/once.cpp',
  'util/ragged_vector.cpp',
  'util/stable_hash.cpp',
  'util/xml.cpp',
)
_srcs += configure_file(
  output: 'static.data.cpp',
  input: 'static.data.cpp.in',
  configuration: {
    'FORMATS_MD': fs.read(meson.project_source_root() / 'doc/FORMATS.md'),
    'METRICS_YAML': fs.read(meson.project_source_root() / 'doc/METRICS.yaml'),
  },
)

_deps = [
  libdw_dep,
  libelf_dep,
  lzma_dep,
  openmp_dep,
  xerces_dep,
  xxhash_dep,
  yaml_cpp_dep,
]

# TENPROF Step 4: GPA GPU SASS analyzer (lib/cuda) vendored under cuda/. Built as
# an isolated static lib first so its Dyninst-13 adaptation is contained. Provides
# readCubinCFG() -> CudaParse::Function/InstructionStat (opcodes + register/barrier
# def-use) consumed by the GPUAdvisor blame-shift.
hpcprof_cuda_lib = static_library(
  'hpcprof_cuda',
  files(
    'cuda/AnalyzeInstruction.cpp',
    'cuda/CFGParser.cpp',
    'cuda/CudaBlock.cpp',
    'cuda/CudaCFGFactory.cpp',
    'cuda/CudaCodeSource.cpp',
    'cuda/CudaFunction.cpp',
    'cuda/GraphReader.cpp',
    'cuda/Instruction.cpp',
    'cuda/ReadCubinCFG.cpp',
  ),
  implicit_include_directories: false,
  dependencies: [dyninst_dep, boost_dep, libelf_dep, libdw_dep, openmp_dep],
)

# TENPROF Step 4: GPU memory-stall blame-shift -> Tensor Stall Cost driver.
# Reuses hpcstruct's cubin-IO support (InputFile/Fatbin/ElfHelper/RelocateCubin +
# common) + the lib/cuda SASS analyzer (hpcprof_cuda_lib). Standalone tool first;
# folded into the hpcprof pipeline once validated.
tensor_blame = executable(
  'tensor_blame',
  version_cpp,
  'advisor/tensor_blame.cpp',
  hpcstruct_support_srcs,
  implicit_include_directories: false,
  link_with: hpcprof_cuda_lib,
  dependencies: [hpcstruct_support_deps],
  # GPA's GraphReader uses boost::read_graphviz_detail::parse_graphviz_from_string,
  # which boost 1.74's shared lib no longer exports; the static archive still has
  # it (and its graphviz tokenizer pulls in boost::regex).
  link_args: [
    '/usr/lib/x86_64-linux-gnu/libboost_graph.a',
    '-lboost_regex',
  ],
  install: true,
)

_srcs += common_lean_srcs
_deps += common_lean_deps

hpcprof = executable(
  'hpcprof',
  version_cpp,
  _srcs,
  'main.cpp',
  'mpi/standalone.cpp',
  implicit_include_directories: false,
  dependencies: [_deps],
  install: true,
)

test(
  'hpcprof-metricsyaml',
  executable(
    'hpcprof-metricsyaml-test',
    'sinks/metricsyaml_test.cpp',
    version_cpp,
    _srcs,
    'mpi/standalone.cpp',
    implicit_include_directories: false,
    dependencies: [_deps, gtest_main_dep, gmock_dep],
  ),
  protocol: 'gtest',
)

if get_option('hpcprof_mpi').enable_auto_if(mpi_dep.found()).enabled()
  hpcprof_mpi = executable(
    'hpcprof-mpi',
    version_cpp,
    _srcs,
    'main-mpi.cpp',
    'mpi.cpp',
    'tree.cpp',
    implicit_include_directories: false,
    dependencies: [_deps, mpi_dep],
    install: true,
  )
endif
