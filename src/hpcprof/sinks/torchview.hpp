// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*-

// TenProf: Tensor (torch_view) post-profile analysis sink.
//
// Ported from DrGPUM's standalone hpcprof analysis CallPath-TorchView.cpp.
// Reads redshow's torch_view_report.csv, correlates each redshow ctx_id with a
// Context from the new hpcprof pipeline (via the always-on cctId extension),
// builds the C++/CUDA call-path string for each correlated Context, and emits a
// Graphviz-friendly `<report>.context` file. The GPA/PC-sampling stall-weight
// blame-shifting path from DrGPUM is intentionally dropped here.

#ifndef HPCTOOLKIT_PROF2_SINKS_TORCHVIEW_H
#define HPCTOOLKIT_PROF2_SINKS_TORCHVIEW_H

#include "../sink.hpp"
#include "../stdshim/filesystem.hpp"

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace hpctoolkit::sinks {

class TorchView final : public hpctoolkit::ProfileSink {
public:
  // torchViewDir is the redshow `torch_view/` directory found inside the
  // measurements directory (holds torch_view_report.csv).
  explicit TorchView(hpctoolkit::stdshim::filesystem::path torchViewDir);
  ~TorchView() = default;

  void write() override;

  hpctoolkit::DataClass accepts() const noexcept override {
    using namespace hpctoolkit;
    return DataClass::contexts;
  }

  hpctoolkit::ExtensionClass requirements() const noexcept override {
    using namespace hpctoolkit;
    // We walk Context scopes to render call-path frames, so we need the scopes
    // classified and their source paths resolved.
    return ExtensionClass::classification | ExtensionClass::resolvedPath;
  }

  void notifyContext(const hpctoolkit::Context&) override;

private:
  // ---- DrGPUM data model (near-verbatim port) -----------------------------
  struct ctx_node_t {
    int32_t ctx_id = 0;
    std::string context;
    std::vector<uint64_t> pcs;
    ctx_node_t() = default;
    explicit ctx_node_t(int32_t cid) : ctx_id(cid) {}
  };

  struct python_context_t {
    std::string file_name;
    std::string function_name;
    int function_first_lineno = 0;
    int lineno = 0;
  };

  struct py_state_t {
    int index = 0;
    int num_states = 0;
    std::vector<python_context_t> python_contexts;
    std::string hash;
  };

  struct torch_view_access_t {
    uint64_t global_id = 0;   // view_node_id or mem_block_id
    uint8_t access_type = 0;  // 0 = view node, 1 = mem block
    uint64_t total_stalls = 0;
    uint64_t map_size = 0;
    std::vector<std::vector<py_state_t>> py_states;
    std::vector<std::vector<ctx_node_t>> ctx_ids;
  };

  using VIEW_CTX_MAP = std::vector<torch_view_access_t>;

  // ---- pipeline stages ----------------------------------------------------
  static void read_memory_node(const stdshim::filesystem::path& file,
                               VIEW_CTX_MAP& view_ctx_map);
  void matchCCTNode(VIEW_CTX_MAP& ctx_node_map) const;
  static void outputContext(const stdshim::filesystem::path& file,
                            const VIEW_CTX_MAP& ctx_node_map);

  // Build the root->leaf call-path string for a Context, frames joined by "#\n".
  static std::string buildContextString(const hpctoolkit::Context& leaf);

  // ---- correlation state --------------------------------------------------
  hpctoolkit::stdshim::filesystem::path torchViewDir;
  std::mutex cctLock;
  // All Contexts seen, collected during notifyContext. The cctId userdata is
  // read lazily in write(), after all sources have finished stamping it (the
  // source stamp and notifyContext are not ordered relative to each other).
  std::vector<const hpctoolkit::Context*> allContexts;
  std::unordered_map<uint32_t, const hpctoolkit::Context*> cctMap;
};

} // namespace hpctoolkit::sinks

#endif // HPCTOOLKIT_PROF2_SINKS_TORCHVIEW_H
