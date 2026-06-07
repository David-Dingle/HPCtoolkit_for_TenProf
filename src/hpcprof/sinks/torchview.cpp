// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*-

#include "torchview.hpp"

#include "../context.hpp"
#include "../lexical.hpp"
#include "../module.hpp"
#include "../scope.hpp"
#include "../util/log.hpp"

#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>

using namespace hpctoolkit;
using namespace hpctoolkit::sinks;
namespace fs = hpctoolkit::stdshim::filesystem;

TorchView::TorchView(fs::path tvDir) : torchViewDir(std::move(tvDir)) {}

void TorchView::notifyContext(const Context& c) {
  // The cctId userdata may not be stamped yet (source stamp and this callback
  // are unordered), so just record the Context; we read cctId in write().
  std::unique_lock<std::mutex> l(cctLock);
  allContexts.push_back(&c);
}

// ---------------------------------------------------------------------------
// read_memory_node: parse redshow's torch_view_report.csv (whitespace tokens).
// Near-verbatim port of DrGPUM CallPath-TorchView.cpp::read_memory_node.
// ---------------------------------------------------------------------------
void TorchView::read_memory_node(const fs::path& file, VIEW_CTX_MAP& view_ctx_map) {
  std::ifstream fileread(file);
  std::string word;
  bool is_id = false;
  bool is_index = false;
  bool is_num_states = false;
  bool is_file_name = false;
  bool is_function_name = false;
  bool is_function_first_lineno = false;
  bool is_lineno = false;
  bool is_pytates_hash = false;
  bool is_object_type = false;
  bool is_ctx_id = false;
  bool is_pcs = false;

  std::set<int32_t> _ctx_set;

  auto clear_flags = [&]() {
    is_id = is_index = is_num_states = is_file_name = is_function_name =
        is_function_first_lineno = is_lineno = is_pytates_hash = is_object_type =
            is_ctx_id = is_pcs = false;
  };

  while (fileread >> word) {
    if (word == "id") {
      clear_flags();
      is_id = true;

      if (!view_ctx_map.empty()) { // skip the first loop when the map is empty
        if (view_ctx_map.back().ctx_ids.empty()) {
          view_ctx_map.pop_back(); // if the block is empty, remove the block
        } else {
          // remove any py_state that got no ctx_id (or only the sentinel 0)
          for (int it = (int)(view_ctx_map.back().ctx_ids.size()) - 1; it >= 0; --it) {
            if (view_ctx_map.back().ctx_ids.at(it).empty() ||
                (view_ctx_map.back().ctx_ids.at(it).size() == 1 &&
                 view_ctx_map.back().ctx_ids.at(it).at(0).ctx_id == 0)) {
              view_ctx_map.back().py_states.erase(view_ctx_map.back().py_states.begin() +
                                                  it);
              view_ctx_map.back().ctx_ids.erase(view_ctx_map.back().ctx_ids.begin() + it);
              view_ctx_map.back().map_size--;
            }
          }
        }
      }

      view_ctx_map.emplace_back();
      continue;
    }
    if (word == "python_state") {
      clear_flags();
      continue;
    }
    if (word == "index") {
      clear_flags();
      is_index = true;

      view_ctx_map.back().map_size++;
      view_ctx_map.back().ctx_ids.emplace_back();
      view_ctx_map.back().py_states.emplace_back();
      view_ctx_map.back().py_states.back().emplace_back();
      continue;
    }
    if (word == "num_states") {
      clear_flags();
      is_num_states = true;
      continue;
    }
    if (word == "py_state") {
      clear_flags();
      continue;
    }
    if (word == "file_name") {
      clear_flags();
      is_file_name = true;
      view_ctx_map.back().py_states.back().back().python_contexts.emplace_back();
      continue;
    }
    if (word == "function_name") {
      clear_flags();
      is_function_name = true;
      continue;
    }
    if (word == "function_first_lineno") {
      clear_flags();
      is_function_first_lineno = true;
      continue;
    }
    if (word == "lineno") {
      clear_flags();
      is_lineno = true;
      continue;
    }
    if (word == "pytates_hash") {
      clear_flags();
      is_pytates_hash = true;
      continue;
    }
    if (word == "object_type") {
      clear_flags();
      is_object_type = true;
      continue;
    }
    if (word == "ctx_id") {
      clear_flags();
      is_ctx_id = true;
      _ctx_set.clear();
      continue;
    }
    if (word == "pc") {
      clear_flags();
      is_pcs = true;
      continue;
    }

    if (is_id) {
      view_ctx_map.back().global_id = (uint64_t)std::stoull(word);
      continue;
    }
    if (is_index) {
      view_ctx_map.back().py_states.back().back().index = std::stoi(word);
      continue;
    }
    if (is_num_states) {
      view_ctx_map.back().py_states.back().back().num_states = std::stoi(word);
      continue;
    }
    if (is_file_name) {
      view_ctx_map.back().py_states.back().back().python_contexts.back().file_name = word;
      continue;
    }
    if (is_function_name) {
      view_ctx_map.back().py_states.back().back().python_contexts.back().function_name =
          word;
      continue;
    }
    if (is_function_first_lineno) {
      view_ctx_map.back()
          .py_states.back()
          .back()
          .python_contexts.back()
          .function_first_lineno = std::stoi(word);
      continue;
    }
    if (is_lineno) {
      view_ctx_map.back().py_states.back().back().python_contexts.back().lineno =
          std::stoi(word);
      continue;
    }
    if (is_pytates_hash) {
      view_ctx_map.back().py_states.back().back().hash = word;
      continue;
    }
    if (is_object_type) {
      view_ctx_map.back().access_type = (uint8_t)std::stoul(word);
      continue;
    }
    if (is_ctx_id) {
      int32_t ctx = (int32_t)std::stol(word);
      if (_ctx_set.find(ctx) == _ctx_set.end()) {
        view_ctx_map.back().ctx_ids.back().emplace_back(ctx);
        _ctx_set.insert(ctx);
      }
      continue;
    }
    if (is_pcs) {
      uint64_t pc = (uint64_t)std::stoull(word);
      view_ctx_map.back().ctx_ids.back().back().pcs.push_back(pc);
      continue;
    }
  }
  fileread.close();
}

// ---------------------------------------------------------------------------
// buildContextString: walk a Context's parent chain to the root, rendering one
// frame per Context, joined root->leaf with "#\n" (matches DrGPUM's format).
// Replaces DrGPUM's Prof::CCT ancestor walk (matchCCTNode) for the new pipeline
// Context model.
// ---------------------------------------------------------------------------
std::string TorchView::buildContextString(const Context& leaf) {
  std::vector<std::string> frames;

  for (util::optional_ref<const Context> cur = leaf; cur;
       cur = cur->direct_parent()) {
    const Scope& s = cur->scope().flat();
    std::ostringstream frame;
    switch (s.type()) {
    case Scope::Type::function: {
      const Function& f = s.function_data();
      std::string fname = f.name().empty() ? std::string("<anonymous>") : f.name();
      if (auto loc = f.sourceLocation()) {
        frame << loc->first.path().string() << ":" << loc->second << "\t" << fname;
      } else {
        frame << "Unknown:0\t" << fname;
      }
      break;
    }
    case Scope::Type::line: {
      auto [fl, ln] = s.line_data();
      frame << fl.path().string() << ":" << ln << "\t <op>";
      break;
    }
    case Scope::Type::lexical_loop:
    case Scope::Type::binary_loop: {
      auto [fl, ln] = s.line_data();
      frame << fl.path().string() << ":" << ln << "\t <loop>";
      break;
    }
    case Scope::Type::point: {
      auto [m, off] = s.point_data();
      frame << m.path().string() << " +0x" << std::hex << off << std::dec
            << "\t <point>";
      break;
    }
    case Scope::Type::placeholder: {
      auto name = s.enumerated_pretty_name();
      if (!name.empty())
        frame << name;
      else
        frame << s.enumerated_fallback_name();
      break;
    }
    default:
      // global / unknown: nothing useful to render
      break;
    }

    std::string fs = frame.str();
    if (!fs.empty())
      frames.push_back(std::move(fs));
  }

  std::reverse(frames.begin(), frames.end()); // root -> leaf
  std::string out;
  for (auto& fr : frames) {
    out.append(fr);
    out.append("#\n");
  }
  return out;
}

// ---------------------------------------------------------------------------
// matchCCTNode: for every redshow ctx_id, find the correlated Context (by
// cctId, trying both the id and its negation as DrGPUM did) and render its
// call-path string into node.context.
// ---------------------------------------------------------------------------
void TorchView::matchCCTNode(VIEW_CTX_MAP& ctx_node_map) const {
  for (auto& iter : ctx_node_map) {
    for (auto& citer : iter.ctx_ids) {
      for (auto& node : citer) {
        const Context* ctx = nullptr;

        auto it = cctMap.find((uint32_t)node.ctx_id);
        if (it != cctMap.end()) {
          ctx = it->second;
        } else {
          auto nit = cctMap.find((uint32_t)(-node.ctx_id));
          if (nit != cctMap.end())
            ctx = nit->second;
        }

        if (ctx)
          node.context = buildContextString(*ctx);
      }
    }
  }
}

// ---------------------------------------------------------------------------
// outputContext: emit the `<report>.context` file. Port of DrGPUM's
// outputContext with the GPA stall-weight path removed.
// ---------------------------------------------------------------------------
void TorchView::outputContext(const fs::path& file, const VIEW_CTX_MAP& ctx_node_map) {
  std::ofstream out(file.string() + ".context");
  for (auto& iter : ctx_node_map) {
    if (iter.access_type != 0)
      continue;
    out << iter.global_id << " / "
        << (iter.access_type == 0 ? "View Node" : "Memory Block") << std::endl;
    int map_size = (int)iter.map_size;
    for (int i = 0; i < map_size; i++) {
      for (auto& _states : iter.py_states.at(i)) {
        out << "arg index: " << _states.index << " num_states: " << _states.num_states
            << std::endl;
        out << " pystates_hash: " << _states.hash << std::endl;
        for (auto& _state : _states.python_contexts) {
          out << "  " << _state.file_name << ":" << _state.function_name << ":"
              << _state.function_first_lineno << ":" << _state.lineno << std::endl;
        }
      }
      for (auto& _ctxs : iter.ctx_ids.at(i)) {
        out << "ctx_id: " << _ctxs.ctx_id << std::endl;
        out << _ctxs.context;
        out << "pcs_size: " << _ctxs.pcs.size() << std::endl;
        out << "pc:";
        for (auto& pc : _ctxs.pcs) {
          out << " " << std::hex << pc << std::dec;
        }
        out << std::endl;
      }
      out << std::endl;
    }
    out << "---------------------------------------------" << std::endl << std::endl;
  }
  out.close();
}

// ---------------------------------------------------------------------------
// write: drive the per-report pipeline (read -> match -> output) for every
// report file in the torch_view directory.
// ---------------------------------------------------------------------------
void TorchView::write() {
  if (torchViewDir.empty() || !fs::is_directory(torchViewDir)) {
    util::log::info{} << "TenProf TorchView: no torch_view directory, skipping";
    return;
  }

  // Build the cct_id -> Context map now that all sources have finished stamping
  // the cctId userdata.
  for (const Context* c : allContexts) {
    uint32_t id = c->userdata[src.cctId()];
    if (id != 0)
      cctMap[id] = c;
  }
  util::log::info{} << "TenProf TorchView: correlated " << cctMap.size()
                    << " contexts by cct_id";

  for (const auto& de : fs::directory_iterator(torchViewDir)) {
    if (!de.is_regular_file())
      continue;
    // Only process redshow report CSVs; skip our own .context outputs.
    if (de.path().extension() != ".csv")
      continue;

    VIEW_CTX_MAP view_ctx_map;
    read_memory_node(de.path(), view_ctx_map);
    matchCCTNode(view_ctx_map);
    outputContext(de.path(), view_ctx_map);

    util::log::info{} << "TenProf TorchView: wrote " << de.path().string()
                      << ".context";
  }
}
