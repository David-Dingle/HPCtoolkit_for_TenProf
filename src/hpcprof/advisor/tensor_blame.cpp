// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// TENPROF Step 4: GPU memory-stall blame-shift -> Tensor Stall Cost.
//
// Focused driver reusing GPA's examined lib/cuda (readCubinCFG: nvdisasm CFG +
// raw control-bit decode -> per-instruction opcode + barrier wait/set) WITHOUT
// GPA's Prof::CCT coupling. Pipeline:
//   1. read pc_sampling/pc_samples.csv  (kernel_id, pystates_hash, cubin_hash,
//      pc_offset, stall_reason, samples) and torch_view/torch_view_report.csv
//      ((pystates_hash, pc) -> tensor view).
//   2. disassemble every gpubin; per function build a consumer-pc -> producing-
//      LOAD-pc map via a barrier last-writer scan (control bits: bsrcs=waits,
//      bdsts=sets). A long/short_scoreboard stall at the waiting consumer is the
//      load-dependency stall GPA blame-shifts to the LOAD.
//   3. for each memory stall, shift samples from the consumer pc to the producing
//      LOAD pc, then join (pystates_hash, load_pc) to torch_view -> the accessed
//      tensor. pystates_hash is the canonical DrGPUM join key: it is content-based
//      (hash of the Python call stack) and therefore IDENTICAL across processes,
//      so this works both for kernel_replay (single process) AND for application
//      replay / `-e both` (the pc_sampling and torch_view passes are SEPARATE
//      processes -- kernel_id would not match across them, but pystates_hash does).
//   4. emit tensor_stall_cost.csv (view, samples).

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>
#include <sys/stat.h>

#include "../../hpcstruct/InputFile.hpp"
#include "../../hpcstruct/Struct-Inline.hpp"
#include "../../hpcstruct/ElfHelper.hpp"
#include "../../hpcstruct/RelocateCubin.hpp"
#include "../../common/FileUtil.hpp"

#include <CodeSource.h>
#include <CodeObject.h>

#include "../cuda/ReadCubinCFG.hpp"
#include "../cuda/AnalyzeInstruction.hpp"
#include "../cuda/DotCFG.hpp"  // full CudaParse::Function/Block/Instruction defs

using namespace Dyninst;

static bool is_load(const std::string &op) { return op.find(".LOAD") != std::string::npos; }

// memory-dependency stalls GPA shifts to the producing load; throttle/barrier
// stalls stay at the stall pc (charged directly to whatever tensor that pc reads).
static bool is_mem_dep_stall(const std::string &r) {
  return r.find("long_scoreboard") != std::string::npos ||
         r.find("short_scoreboard") != std::string::npos;
}

// Join is on (pystates_hash, pc) -- the canonical DrGPUM key. pystates_hash is a
// uint64 (can exceed LONG_MAX), so it is parsed/stored unsigned.
struct Sample { uint64_t hash; long pc; long samples; bool mem_dep; std::string reason; };

// A producer-load dependency for a consumer instruction (ops carried with the
// edge so labels are correct despite function-relative pc collisions across
// kernels -- the real function is selected by the (kernel_id, load_pc) join).
struct LoadDep { long load_pc; std::string load_op, consumer_op; };
// consumer pc -> its producing-LOAD dependencies (may span functions; the join
// later picks the one whose load_pc is a tensor access in this kernel).
static std::unordered_map<long, std::vector<LoadDep>> g_consumer_to_loads;
// pc -> opcode, for labeling accessed/stalled instructions in the forest dot.
static std::unordered_map<long, std::string> g_pc_op;

// a blame-shift edge that actually carried stall samples to a tensor.
struct BlameEdge {
  // long load_pc, consumer_pc, samples, view;  // TENPROF: view_id is uint64 and can exceed
  // LONG_MAX (high bit set); as a signed long it overflowed so ALL views collapsed to LONG_MAX.
  long load_pc, consumer_pc, samples;
  uint64_t view;
  std::string reason, load_op, consumer_op;
  bool shifted;
};

static void analyze_gpubin(const std::string &gpubin, const std::string &search_path) {
  InputFile inputFile;
  std::string gp = gpubin;
  if (!inputFile.openFile(gp, InputFileError_WarningNothrow)) return;
  ElfFileVector *vec = inputFile.fileVector();
  if (!vec) return;
  for (size_t i = 0; i < vec->size(); i++) {
    ElfFile *elfFile = (*vec)[i];
    relocateCubin(elfFile->getMemory(), elfFile->getLength(), elfFile->getElf());
    SymtabAPI::Symtab *symtab = Inline::openSymtab(elfFile);
    if (!symtab) continue;
    ParseAPI::CodeSource *cs = nullptr;
    ParseAPI::CodeObject *co = nullptr;
    // parseDotCFG runs nvdisasm per function -- parallelize across functions
    // (the per-cubin disassembly dominates on big multi-kernel torch cubins).
    int nthreads = 16;
    if (const char *e = getenv("TB_THREADS")) nthreads = atoi(e);
    if (!readCubinCFG(search_path, elfFile, symtab, true, nthreads, &cs, &co,
                      /*dump*/ true, /*control*/ true, /*slice*/ false, false))
      continue;
    std::string inst_file =
        search_path + "/nvidia/" + FileUtil::basename(elfFile->getFileName().c_str()) + ".inst";
    std::vector<CudaParse::Function *> functions;
    if (!CudaParse::readCudaInstructions(inst_file, functions)) continue;
    // Do NOT relocate: keep function-relative pcs (pc_samples/torch_view use them).
    for (auto *func : functions) {
      std::vector<CudaParse::InstructionStat *> in;
      for (auto *blk : func->blocks)
        for (auto *ist : blk->insts)
          if (ist->inst_stat) in.push_back(ist->inst_stat);
      std::sort(in.begin(), in.end(),
                [](CudaParse::InstructionStat *a, CudaParse::InstructionStat *b) { return a->pc < b->pc; });
      std::map<int, size_t> last_setter;  // barrier -> producer index (per function)
      for (size_t k = 0; k < in.size(); k++) {
        auto *c = in[k];
        g_pc_op[c->pc] = c->op;
        for (int b : c->bsrcs) {
          auto it = last_setter.find(b);
          if (it == last_setter.end()) continue;
          auto *p = in[it->second];
          if (is_load(p->op)) g_consumer_to_loads[c->pc].push_back({p->pc, p->op, c->op});
        }
        for (int b : c->bdsts) last_setter[b] = k;
      }
    }
  }
}

static long parse_long(const std::string &s) {
  return s.empty() ? -1 : strtol(s.c_str(), nullptr, 0);  // 0 -> auto hex/dec
}
static uint64_t parse_u64(const std::string &s) {
  return s.empty() ? 0 : strtoull(s.c_str(), nullptr, 0);
}

int main(int argc, char **argv) {
  if (argc < 3) {
    std::cerr << "usage: tensor_blame <gpubins_dir> <measurements_dir>\n";
    return 1;
  }
  std::string gpubins_dir = argv[1];
  std::string meas = argv[2];
  // Scratch for the GPU CFG disassembly (dumped cubin, per-thread nvdisasm .dotN,
  // and the .inst files) lives INSIDE the measurements dir -- like DrGPUM -- so it
  // doesn't litter the launch directory.
  std::string search_path = meas + "/cfg";
  mkdir(search_path.c_str(), 0755);
  mkdir((search_path + "/nvidia").c_str(), 0755);

  // ---- pc_samples.csv ----
  std::vector<Sample> samples;
  {
    std::ifstream f(meas + "/pc_sampling/pc_samples.csv");
    std::string line;
    std::getline(f, line);  // header: kernel_id,pystates_hash,cubin_hash,pc_offset,stall_reason,samples
    while (std::getline(f, line)) {
      std::stringstream ss(line);
      std::string kid, ph, ch, pc, reason, n;
      std::getline(ss, kid, ','); std::getline(ss, ph, ','); std::getline(ss, ch, ',');
      std::getline(ss, pc, ','); std::getline(ss, reason, ','); std::getline(ss, n, ',');
      Sample s{parse_u64(ph), parse_long(pc), parse_long(n), is_mem_dep_stall(reason), reason};
      if (s.samples > 0 && s.hash != 0) samples.push_back(s);  // hash=0 = outside any aten op
    }
  }

  // ---- torch_view_report.csv: each tensor (id) lists its python states
  // (pytates_hash, on one line) and its accessed pcs (label then value on the
  // next line). The join key is every (pytates_hash, pc) pair the tensor touches
  // -- exactly DrGPUM get_pystate_total_stalls. ----
  // std::map<std::pair<uint64_t, long>, long> tv;  // TENPROF: view value was signed long -> overflow
  std::map<std::pair<uint64_t, long>, uint64_t> tv;  // (pystates_hash, accessed_pc) -> view (uint64)
  {
    std::ifstream f(meas + "/torch_view/torch_view_report.csv");
    std::string line;
    // long view = -1;  // TENPROF: view_id is uint64; parse_long overflowed ids > LONG_MAX
    uint64_t view = 0;
    std::vector<uint64_t> hashes;
    std::vector<long> pcs;
    auto flush = [&]() {
      for (uint64_t h : hashes) for (long p : pcs) if (h && p >= 0) tv[{h, p}] = view;
      hashes.clear(); pcs.clear();
    };
    while (std::getline(f, line)) {
      while (!line.empty() && (line.back() == ' ' || line.back() == '\r')) line.pop_back();
      // TENPROF: parse_u64 (was parse_long -> overflowed view_ids > LONG_MAX into LONG_MAX,
      // collapsing every tensor into one bogus node V9223372036854775807).
      if (line.rfind("id ", 0) == 0 && line.rfind("ctx_id", 0) != 0) { flush(); view = parse_u64(line.substr(3)); }
      else if (line.rfind("pytates_hash ", 0) == 0) hashes.push_back(parse_u64(line.substr(13)));
      else if (line == "pc") { if (std::getline(f, line)) pcs.push_back(parse_long(line)); }
    }
    flush();
  }
  std::printf("loaded %zu pc-samples, %zu torch_view (hash,pc) entries\n", samples.size(), tv.size());

  // ---- disassemble all gpubins -> consumer->load map ----
  DIR *d = opendir(gpubins_dir.c_str());
  if (d) {
    struct dirent *e;
    while ((e = readdir(d))) {
      std::string nm = e->d_name;
      if (nm.size() > 7 && nm.substr(nm.size() - 7) == ".gpubin")
        analyze_gpubin(gpubins_dir + "/" + nm, search_path);
    }
    closedir(d);
  }
  std::printf("built consumer->load map: %zu consumer pcs\n", g_consumer_to_loads.size());

  // ---- blame-shift + join to tensor ----
  // std::map<long, long> tensor_stall;  // TENPROF: view key was signed long -> collapsed to LONG_MAX
  std::map<uint64_t, long> tensor_stall;  // view (uint64) -> samples
  std::vector<BlameEdge> edges;       // attributed edges, for the blame dot
  size_t shifted = 0, direct = 0, unattributed = 0;
  for (auto &s : samples) {
    bool done = false;
    if (s.mem_dep) {
      auto it = g_consumer_to_loads.find(s.pc);
      if (it != g_consumer_to_loads.end()) {
        for (auto &dep : it->second) {
          auto tvit = tv.find({s.hash, dep.load_pc});
          if (tvit != tv.end()) {
            tensor_stall[tvit->second] += s.samples; shifted++; done = true;
            edges.push_back({dep.load_pc, s.pc, s.samples, tvit->second, s.reason,
                             dep.load_op, dep.consumer_op, true});
            break;
          }
        }
      }
    }
    if (!done) {  // direct: stall pc is itself a tensor access (e.g. throttle, or stall on the load)
      auto tvit = tv.find({s.hash, s.pc});
      if (tvit != tv.end()) {
        tensor_stall[tvit->second] += s.samples; direct++; done = true;
        edges.push_back({s.pc, s.pc, s.samples, tvit->second, s.reason, "", "", false});
      }
    }
    if (!done) unattributed++;
  }

  // ---- tensor transformation FOREST (graphviz, TenProf paper Figure 7 / S6.1) ----
  // Reproduces the paper's GUI exactly (styling emitted directly, rendered by
  // plain graphviz `dot` -- no post-processing viewer):
  //   * one ELLIPSE per tensor; BASE tensors = solid outline, VIEW tensors =
  //     dashed outline (S6.1).
  //   * directed transformation edges (Algorithm 1's tree): SOLID if the
  //     transformation involves a tensor access, DASHED if not.
  //   * node size proportional to the tensor's % of whole-application memory
  //     stalls; edge thickness proportional to the transformation's stall
  //     contribution.
  //   * the stall-blamed tensors/edges are highlighted RED (Figure 5/7).
  //   * a popout tooltip per node/edge carries the call path + stall %.
  {
    // Keep only printable ASCII in emitted strings (opcode/context buffers and
    // some torch_view file_name fields carry raw bytes); swap '"' so it cannot
    // close a dot attribute, drop control/non-ASCII bytes.
    auto clean = [](std::string s) {
      std::string o; o.reserve(s.size());
      for (unsigned char c : s) {
        if (c == '"') o += '\'';
        else if (c == '\t') o += ' ';  // file:line<TAB>func -> readable in tooltip
        else if (c >= 0x20 && c < 0x7f) o += (char)c;
      }
      return o;
    };

    // forest.txt encodes the transformation tree via nested braces (redshow
    // ViewNode::delete_children_nodes): an OPEN line "<view>: { <memaddr> <pc:cnt>..."
    // (non-leaf, no closing brace; children follow) or "<view>: {<memaddr> <pc:cnt>... }"
    // (leaf, self-closing), and a CLOSE line "  }<view>". Top-level nodes are
    // base tensors; nested nodes are view tensors derived by a transformation.
    struct FNode { bool is_base = false; bool has_access = false; uint64_t parent = 0; };
    std::map<uint64_t, FNode> fnodes;
    std::vector<std::pair<uint64_t, uint64_t>> tree_edges;  // (parent, child)
    {
      std::ifstream f(meas + "/torch_view/forest.txt");
      std::string line;
      std::vector<uint64_t> stack;
      while (std::getline(f, line)) {
        size_t b = line.find_first_not_of(" \t\r\n");
        if (b == std::string::npos) continue;
        std::string t = line.substr(b);
        if (t[0] == '}') { if (!stack.empty()) stack.pop_back(); continue; }  // CLOSE
        auto colon = t.find(':'); auto brace = t.find('{');
        if (colon == std::string::npos || brace == std::string::npos) continue;
        uint64_t view = parse_u64(t.substr(0, colon));
        std::string rest = t.substr(brace + 1);
        bool leaf = rest.find('}') != std::string::npos;
        bool has_acc = false;  // any "pchex:countdec" token (the bare memaddr has no ':')
        { std::stringstream ss(rest); std::string tok;
          while (ss >> tok) { if (tok == "}") break; if (tok.find(':') != std::string::npos) has_acc = true; } }
        FNode &n = fnodes[view];
        n.is_base = stack.empty();
        n.has_access = has_acc;
        n.parent = stack.empty() ? 0 : stack.back();
        if (n.parent) tree_edges.push_back({n.parent, view});
        if (!leaf) stack.push_back(view);
      }
    }
    // report: per-view python call-path (frames "file:line<TAB>func" joined by
    // '#') and the creating aten op (the function_name "^aten::<op>" suffix ->
    // edge/transformation label).
    std::map<uint64_t, std::string> tensor_ctx, view_op;
    {
      std::ifstream f(meas + "/torch_view/torch_view_report.csv");
      std::string line; uint64_t view = 0, file_func_seen = 0;
      std::string cur_file, cur_func;
      std::set<std::pair<uint64_t, std::string>> seen;
      // Each report "block" (index/.../function_name/.../pytates_hash) is ONE call
      // frame. A view's creation spans consecutive blocks that share one
      // pytates_hash, listed innermost->outermost (e.g. as_strided, permute,
      // numpy_T for a.T). The user-facing transform is the OUTERMOST = the last op
      // in that first-hash group -> we keep overwriting view_op while the block's
      // hash matches the view's first hash.
      std::map<uint64_t, uint64_t> first_hash;
      std::string pending_op;
      auto friendly = [](std::string op) {
        if (op == "numpy_T" || op == "t") return std::string("transpose");
        return op;
      };
      while (std::getline(f, line)) {
        while (!line.empty() && (line.back() == ' ' || line.back() == '\r')) line.pop_back();
        if (line.rfind("id ", 0) == 0 && line.rfind("ctx_id", 0) != 0) { view = parse_u64(line.substr(3)); pending_op.clear(); }
        else if (line.rfind("file_name ", 0) == 0) { cur_file = clean(line.substr(10)); file_func_seen = 1; }
        else if (line.rfind("function_name ", 0) == 0) {
          cur_func = line.substr(14);
          auto c = cur_func.find('^');
          if (c != std::string::npos) {
            std::string op = cur_func.substr(c + 1);                 // e.g. aten::numpy_T
            auto a = op.rfind("::"); if (a != std::string::npos) op = op.substr(a + 2);
            pending_op = op;                 // committed below once we see this block's hash
            cur_func = cur_func.substr(c + 1);
          } else pending_op.clear();
        }
        else if (line.rfind("pytates_hash ", 0) == 0 && view) {
          uint64_t h = parse_u64(line.substr(13));
          if (!first_hash.count(view)) first_hash[view] = h;            // creation hash
          if (h == first_hash[view] && !pending_op.empty()) view_op[view] = friendly(pending_op);
          pending_op.clear();
        }
        else if (line.rfind("lineno ", 0) == 0 && view && file_func_seen) {  // not function_first_lineno
          std::string frame = cur_file + ":" + line.substr(7) + "\t" + cur_func;
          if (seen.insert({view, frame}).second) {
            if (!tensor_ctx[view].empty()) tensor_ctx[view] += "#";
            tensor_ctx[view] += frame;
          }
          file_func_seen = 0;
        }
      }
    }

    // every view that carried stalls must appear even if absent from forest.txt
    for (auto &kv : tensor_stall) fnodes[(uint64_t)kv.first];
    long total_all = 0; for (auto &s : samples) total_all += s.samples;
    if (total_all == 0) total_all = 1;
    long max_view_stall = 1; for (auto &kv : tensor_stall) max_view_stall = std::max(max_view_stall, kv.second);
    auto stall_of = [&](uint64_t v) -> long {
      auto it = tensor_stall.find(v); return it == tensor_stall.end() ? 0 : it->second; };  // TENPROF: uint64 key
    auto pct = [&](long v) { char b[24]; std::snprintf(b, sizeof b, "%.1f%%", 100.0 * v / total_all); return std::string(b); };

    // short sequential display ids (full view_id is in the tooltip)
    std::map<uint64_t, int> disp; int next_id = 1;
    for (auto &kv : fnodes) disp[kv.first] = next_id++;

    std::ofstream g(meas + "/blame.dot");
    g << "digraph TenProf {\n"
      << "  graph [rankdir=TB, pad=0.4, tooltip=\" \"];\n"
      << "  node  [shape=ellipse, fontname=\"Helvetica\", fixedsize=false];\n"
      << "  edge  [fontname=\"Helvetica\", arrowsize=0.8];\n";
    for (auto &[view, n] : fnodes) {
      long st = stall_of(view);
      double frac = (double)st / max_view_stall;     // visual normalization
      bool hot = st > 0;
      std::string tip = clean(tensor_ctx.count(view) ? tensor_ctx[view] : "");
      for (auto &ch : tip) if (ch == '#') ch = '\n';  // one frame per line in popout
      tip += "\\nview_id: " + std::to_string(view) + "\\nstall: " + pct(st) +
             " (" + std::to_string(st) + " samples)";
      // Figure 7: numeric id on the node; the transformation name rides on the edge.
      g << "  \"V" << view << "\" [label=\"" << disp[view] << "\""
        << ", style=\"" << (n.is_base ? "solid" : "dashed") << "\""
        << ", width=" << (0.8 + frac * 2.6) << ", height=" << (0.5 + frac * 0.9)
        << ", penwidth=" << (hot ? 2.2 : 1.0)
        << ", color=\"" << (hot ? "#d62728" : "#000000") << "\""
        << ", tooltip=\"" << tip << "\"];\n";
    }
    for (auto &[parent, child] : tree_edges) {
      long cst = stall_of(child);
      double frac = (double)cst / max_view_stall;
      bool acc = fnodes.count(child) && fnodes[child].has_access;
      std::string op = view_op.count(child) ? view_op[child] : "";
      g << "  \"V" << parent << "\" -> \"V" << child << "\" ["
        << "style=\"" << (acc ? "solid" : "dashed") << "\""
        << ", penwidth=" << (1.0 + frac * 5.0)
        << ", color=\"" << (cst > 0 ? "#d62728" : "#000000") << "\""
        << ", label=\"" << clean(op) << "\""
        << ", tooltip=\"" << clean(op) << " : " << pct(cst) << "\"];\n";
    }
    g << "}\n";
    std::printf("wrote %s/blame.dot (forest: %zu tensors, %zu transformation edges)\n"
                "  render with graphviz: dot -Tsvg %s/blame.dot -o %s/blame.dot.svg\n",
                meas.c_str(), fnodes.size(), tree_edges.size(), meas.c_str(), meas.c_str());
  }

  // ---- emit ----
  std::string out = meas + "/tensor_stall_cost.csv";
  std::ofstream o(out);
  o << "tensor_view,stall_samples\n";
  // std::vector<std::pair<long, long>> rows(...);  // TENPROF: view is uint64
  std::vector<std::pair<uint64_t, long>> rows(tensor_stall.begin(), tensor_stall.end());
  std::sort(rows.begin(), rows.end(), [](auto &a, auto &b) { return a.second > b.second; });
  long total = 0;
  for (auto &r : rows) { o << r.first << "," << r.second << "\n"; total += r.second; }
  std::printf("blame: shifted=%zu direct=%zu unattributed=%zu ; tensors=%zu total_stall=%ld\n",
              shifted, direct, unattributed, rows.size(), total);
  std::printf("wrote %s\n", out.c_str());
  return 0;
}
