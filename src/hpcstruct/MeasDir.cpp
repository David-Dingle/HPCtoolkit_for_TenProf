// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*- // technically C99

#include <sys/types.h>
#include <sys/stat.h>
#include <dirent.h>
#include <fcntl.h>

#include <iostream>
using std::cerr;
using std::endl;

#include <algorithm>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

#include "hpcstruct.hpp"

#include "../common/diagnostics.h"
#include "../common/lean/cpuset_hwthreads.h"
#include "../common/lean/gpu-binary-naming.h"
#include "../common/realpath.h"

using namespace std;

// ============================================================
// BinaryInfo: all metadata for one binary drawn from all.lm
// ============================================================

struct BinaryInfo {
  std::string entry;       // raw line from all.lm — passed as binary arg to hpcstruct
  std::string full_path;   // resolved filesystem path (for stat)
  std::string name;        // basename (for struct file naming and display messages)
  std::string struct_path; // output .hpcstruct path
  std::string warn_path;   // output .warnings path
  bool        is_gpu;
  off_t       size;        // file size via stat(); 0 if stat fails
};

// ============================================================
// run_proflm: fork/exec hpcproflm directly (no shell).
//
// proflm_path  — absolute path to hpcproflm
// meas_dir     — measurements directory (last argv element)
// exclude_val  — raw exclude value without the "-x" flag (empty → omit)
// include_val  — raw include value without the "-i" flag (empty → omit)
// stdout_file  — if non-empty, redirect child stdout to this path
// show_files   — prepend "--show-files" to argv when true
//
// Returns the child waitpid status, or -1 on fork/waitpid failure.
// ============================================================

static int
run_proflm(
  const std::string &proflm_path,
  const std::string &meas_dir,
  const std::string &exclude_val,
  const std::string &include_val,
  const std::string &stdout_file,
  bool show_files
)
{
  std::vector<std::string> argv_strs;
  argv_strs.emplace_back(proflm_path);
  if (show_files)
    argv_strs.emplace_back("--show-files");
  if (!exclude_val.empty()) {
    argv_strs.emplace_back("-x");
    argv_strs.emplace_back(exclude_val);
  }
  if (!include_val.empty()) {
    argv_strs.emplace_back("-i");
    argv_strs.emplace_back(include_val);
  }
  argv_strs.emplace_back(meas_dir);

  std::vector<char *> argv;
  argv.reserve(argv_strs.size() + 1);
  for (auto &s : argv_strs) argv.push_back(&s[0]);
  argv.push_back(nullptr);

  pid_t pid = fork();
  if (pid < 0) {
    DIAG_EMsg("fork failed: " << strerror(errno));
    return -1;
  }
  if (pid == 0) {
    // child: optionally redirect stdout before exec
    if (!stdout_file.empty()) {
      int fd = open(stdout_file.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
      if (fd < 0) {
        fprintf(stderr, "hpcstruct: failed to open %s: %s\n",
                stdout_file.c_str(), strerror(errno));
        _exit(1);
      }
      dup2(fd, STDOUT_FILENO);
      close(fd);
    }
    execvp(argv[0], argv.data());
    fprintf(stderr, "hpcstruct: failed to exec hpcproflm (%s): %s\n",
            argv[0], strerror(errno));
    _exit(127);
  }

  int status = 0;
  while (waitpid(pid, &status, 0) < 0) {
    if (errno == EINTR) continue;
    DIAG_EMsg("waitpid failed: " << strerror(errno));
    return -1;
  }
  return status;
}

// ============================================================
// read_all_lm: open meas_dir/all.lm and build a BinaryInfo
// vector for all binaries that pass the cpu/gpu filters.
// ============================================================

static std::vector<BinaryInfo>
read_all_lm(
  const std::string &meas_dir,
  const std::string &structs_dir,
  bool compute_gpu_cfg,
  bool analyze_gpu,
  bool analyze_cpu
)
{
  std::vector<BinaryInfo> bins;

  std::string lm_path = meas_dir + "/all.lm";
  std::ifstream lm_file(lm_path);
  if (!lm_file.is_open()) {
    DIAG_EMsg("Unable to open " << lm_path << ": " << strerror(errno));
    return bins;
  }

  std::string line;
  while (std::getline(lm_file, line)) {
    if (line.empty()) continue;

    bool is_gpu = (line.find(GPU_BINARY_NAME) != std::string::npos);

    if (is_gpu  && !analyze_gpu) continue;
    if (!is_gpu && !analyze_cpu) continue;

    BinaryInfo bin;
    bin.entry  = line;
    bin.is_gpu = is_gpu;

    // full_path: absolute lines stay as-is; relative lines get meas_dir prepended
    if (line[0] == '/') {
      bin.full_path = line;
    } else {
      bin.full_path = meas_dir + "/" + line;
    }

    // name: text after the last '/', or the whole line when no '/' present
    size_t slash = line.rfind('/');
    bin.name = (slash != std::string::npos) ? line.substr(slash + 1) : line;

    // size via stat; 0 on failure
    struct stat st;
    bin.size = (stat(bin.full_path.c_str(), &st) == 0) ? st.st_size : 0;

    // struct_path and warn_path
    std::string cfg_str = compute_gpu_cfg ? "yes" : "no";
    if (is_gpu) {
      bin.struct_path = structs_dir + "/" + bin.name + "-gpucfg-" + cfg_str + ".hpcstruct";
      bin.warn_path   = structs_dir + "/" + bin.name + "-gpucfg-" + cfg_str + ".warnings";
    } else {
      bin.struct_path = structs_dir + "/" + bin.name + ".hpcstruct";
      bin.warn_path   = structs_dir + "/" + bin.name + ".warnings";
    }

    bins.push_back(std::move(bin));
  }

  return bins;
}

// ============================================================
// launch_hpcstruct: fork an hpcstruct child.
// Both stdout and stderr are redirected to bin.warn_path.
// Returns the child pid, or -1 on fork failure.
// ============================================================

static pid_t
launch_hpcstruct(
  const std::string &hpcstruct_path,
  const std::string &cache_path,
  bool nocache,
  int threads,
  const BinaryInfo &bin,
  const std::string &meas_dir,
  bool compute_gpu_cfg
)
{
  std::vector<std::string> argv_strs;
  argv_strs.emplace_back(hpcstruct_path);

  // cache args: explicit cache path, or --nocache
  if (!nocache && !cache_path.empty()) {
    argv_strs.emplace_back("-c");
    argv_strs.emplace_back(cache_path);
  } else {
    argv_strs.emplace_back("--nocache");
  }

  argv_strs.emplace_back("-j");
  argv_strs.emplace_back(std::to_string(threads));

  // GPU-only flag
  if (bin.is_gpu) {
    argv_strs.emplace_back("--gpucfg");
    argv_strs.emplace_back(compute_gpu_cfg ? "yes" : "no");
  }

  argv_strs.emplace_back("-o");
  argv_strs.emplace_back(bin.struct_path);
  argv_strs.emplace_back("-M");
  argv_strs.emplace_back(meas_dir);
  argv_strs.emplace_back(bin.entry);  // raw all.lm line, unmodified

  std::vector<char *> argv;
  argv.reserve(argv_strs.size() + 1);
  for (auto &s : argv_strs) argv.push_back(&s[0]);
  argv.push_back(nullptr);

  pid_t pid = fork();
  if (pid < 0) {
    DIAG_EMsg("fork failed: " << strerror(errno));
    return -1;
  }
  if (pid == 0) {
    // child: redirect both stdout and stderr to warn_path
    int fd = open(bin.warn_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
      fprintf(stderr, "hpcstruct: failed to open %s: %s\n",
              bin.warn_path.c_str(), strerror(errno));
      _exit(1);
    }
    dup2(fd, STDOUT_FILENO);
    dup2(fd, STDERR_FILENO);
    close(fd);

    execvp(argv[0], argv.data());
    // execvp only returns on failure; stderr now goes to warn_path
    fprintf(stderr, "hpcstruct: failed to exec hpcstruct (%s): %s\n",
            argv[0], strerror(errno));
    _exit(127);
  }

  return pid;
}

// ============================================================
// process_warnings: read bin.warn_path, count real errors,
// extract cache status, then print the "end" message.
// ============================================================

static void
process_warnings(const BinaryInfo &bin, int threads, bool compute_gpu_cfg)
{
  int errs = 0;
  std::string cache_stat;

  {
    std::ifstream wf(bin.warn_path);
    if (wf.is_open()) {
      std::string line;
      while (std::getline(wf, line)) {
        if (line.empty()) continue;

        if (line.find("CACHESTAT") != std::string::npos) {
          if (cache_stat.empty()) {
            // strip "CACHESTAT" and any leading whitespace that follows it
            size_t pos   = line.find("CACHESTAT");
            std::string rest  = line.substr(pos + 9 /* len("CACHESTAT") */);
            size_t start = rest.find_first_not_of(" \t");
            cache_stat   = (start != std::string::npos) ? rest.substr(start) : "";
          }
          continue;
        }
        if (line.find("DEBUG")  != std::string::npos) continue;
        if (line.find("INFO")   != std::string::npos) continue;
        if (line.find("ADVICE") != std::string::npos) continue;
        ++errs;
      }
    }
  }

  if (errs == 1) {
    std::cout << "WARNING: incomplete analysis of " << bin.name
              << "; see " << bin.warn_path << " for details\n";
  }

  std::string parstat = (threads > 1) ? "parallel" : "concurrent";
  std::string kind    = bin.is_gpu ? "GPU" : "CPU";

  std::cout << "   end  " << parstat;
  if (bin.is_gpu)
    std::cout << " [gpucfg=" << (compute_gpu_cfg ? "yes" : "no") << "]";
  std::cout << " analysis of " << kind << " binary " << bin.name;
  if (!cache_stat.empty())
    std::cout << " " << cache_stat;
  std::cout << "\n";
  std::cout.flush();
}

// ============================================================
// run_analysis_pass: launch hpcstruct on each qualifying binary,
// keeping at most max_jobs children alive at once.
//
// large_pass == true  → process binaries where size > par_size
// large_pass == false → process binaries where size <= par_size
//
// Returns true if any child exited abnormally or with non-zero status.
// ============================================================

static bool
run_analysis_pass(
  const std::vector<BinaryInfo> &bins,
  long par_size,
  bool large_pass,
  int max_jobs,
  int threads,
  const std::string &hpcstruct_path,
  const std::string &cache_path,
  bool nocache,
  const std::string &meas_dir,
  const std::string &structs_dir,
  bool compute_gpu_cfg
)
{
  std::map<pid_t, BinaryInfo> running;
  bool any_failed = false;

  for (const BinaryInfo &bin : bins) {
    // size-based pass filter
    if (large_pass  && bin.size <= par_size) continue;
    if (!large_pass && bin.size >  par_size) continue;

    // stat failed → size is 0; skip
    if (bin.size == 0) continue;

    // skip if output already exists (e.g. from a previous run)
    {
      struct stat st;
      if (stat(bin.struct_path.c_str(), &st) == 0) continue;
    }

    // for GPU binaries, remove the alternate-cfg output so stale files
    // from a prior run with a different --gpucfg setting are not left around
    if (bin.is_gpu) {
      std::string alt     = compute_gpu_cfg ? "no" : "yes";
      std::string alt_struct = structs_dir + "/" + bin.name + "-gpucfg-" + alt + ".hpcstruct";
      std::string alt_warn   = structs_dir + "/" + bin.name + "-gpucfg-" + alt + ".warnings";
      unlink(alt_struct.c_str());
      unlink(alt_warn.c_str());
    }

    // print the "begin" message before forking
    std::string parstat = (threads > 1) ? "parallel" : "concurrent";
    std::string kind    = bin.is_gpu ? "GPU" : "CPU";
    std::cout << " begin " << parstat;
    if (bin.is_gpu)
      std::cout << " [gpucfg=" << (compute_gpu_cfg ? "yes" : "no") << "]";
    std::cout << " analysis of " << kind << " binary " << bin.name
              << " (size = " << (long long)bin.size
              << ", threads = " << threads << ")\n";
    std::cout.flush();

    // if at capacity, reap one finished child before launching another
    if ((int)running.size() >= max_jobs) {
      int status;
      pid_t done = waitpid(-1, &status, 0);
      if (done > 0) {
        auto it = running.find(done);
        if (it != running.end()) {
          process_warnings(it->second, threads, compute_gpu_cfg);
          if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
            any_failed = true;
          running.erase(it);
        }
      }
    }

    // fork the child
    pid_t pid = launch_hpcstruct(hpcstruct_path, cache_path, nocache,
                                  threads, bin, meas_dir, compute_gpu_cfg);
    if (pid < 0) {
      any_failed = true;
    } else {
      running[pid] = bin;
    }
  }

  // drain all remaining children
  while (!running.empty()) {
    int status;
    pid_t done = waitpid(-1, &status, 0);
    if (done > 0) {
      auto it = running.find(done);
      if (it != running.end()) {
        process_warnings(it->second, threads, compute_gpu_cfg);
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
          any_failed = true;
        running.erase(it);
      }
    } else if (done < 0 && errno != EINTR) {
      break;
    }
  }

  return any_failed;
}

// ============================================================
// do_clean: remove generated files without invoking any shell
// ============================================================

static void
do_clean(const std::string &meas_dir, const std::string &structs_dir)
{
  // step 1: remove .hpcstruct files
  std::cout << "removing all hpcstruct files in " << structs_dir << "\n";
  {
    DIR *dir = opendir(structs_dir.c_str());
    if (dir) {
      struct dirent *ent;
      while ((ent = readdir(dir)) != nullptr) {
        std::string name(ent->d_name);
        const std::string suffix(".hpcstruct");
        if (name.size() > suffix.size() &&
            name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0) {
          unlink((structs_dir + "/" + name).c_str());
        }
      }
      closedir(dir);
    }
  }

  // step 2: remove .warnings files
  std::cout << "removing all warnings files in " << structs_dir << "\n";
  {
    DIR *dir = opendir(structs_dir.c_str());
    if (dir) {
      struct dirent *ent;
      while ((ent = readdir(dir)) != nullptr) {
        std::string name(ent->d_name);
        const std::string suffix(".warnings");
        if (name.size() > suffix.size() &&
            name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0) {
          unlink((structs_dir + "/" + name).c_str());
        }
      }
      closedir(dir);
    }
  }

  // step 3: remove the cpubins symlink directory
  std::string cpubins_dir = meas_dir + "/cpubins";
  std::cout << "removing all links to CPU binaries in " << cpubins_dir << "\n";
  {
    DIR *dir = opendir(cpubins_dir.c_str());
    if (dir) {
      struct dirent *ent;
      while ((ent = readdir(dir)) != nullptr) {
        std::string name(ent->d_name);
        if (name == "." || name == "..") continue;
        unlink((cpubins_dir + "/" + name).c_str());
      }
      closedir(dir);
      rmdir(cpubins_dir.c_str());  // best-effort
    }
  }

  // step 4: remove all.lm (ignore ENOENT)
  std::string all_lm = meas_dir + "/all.lm";
  unlink(all_lm.c_str());  // ENOENT silently ignored
}

// ============================================================
// verify_measurements_directory
// ============================================================

void
verify_measurements_directory
(
  string &measurements_dir
)
{
  DIR *dir = opendir(measurements_dir.c_str());

  if (dir != NULL) {
    struct dirent *ent;
    bool has_hpcrun = false;
    while ((ent = readdir(dir)) != NULL) {
      string file_name(ent->d_name);
      if (file_name.find(".hpcrun") != string::npos) {
        has_hpcrun = true;
        break;
      }
    }
    closedir(dir);
    if (!has_hpcrun) {
      DIAG_EMsg("Measurements directory " << measurements_dir <<
                " does not contain any .hpcrun measurement files ");
      exit(1);
    }
  } else {
    DIAG_EMsg("Unable to open measurements directory " << measurements_dir
              << ": " << strerror(errno));
    exit(1);
  }
}

// ============================================================
// create_structs_directory
// Invoked for a measurements-directory handling to ensure
// that it has a subdirectory for structure files
// ============================================================

static void
create_structs_directory
(
  string &structs_dir
)
{
  int result_dir = mkdir(structs_dir.c_str(), 0755);

  if (result_dir != 0 && errno != EEXIST) {
    DIAG_EMsg("Unable to create results directory " << structs_dir
              << ": " << strerror(errno));
    exit(1);
  }
}

// ============================================================
// doMeasurementsDir
//
// For a measurements directory, analyze CPU and GPU binaries
// associated with the measurements via direct fork/exec calls.
// No Makefile is written; no shell is involved.
// ============================================================

void
doMeasurementsDir
(
 Args &args,
 struct stat *sb
)
{
  std::string measurements_dir = RealPath(args.in_filenm.c_str());

  verify_measurements_directory(measurements_dir);

  //
  // Put hpctoolkit on PATH
  //
  char *path = getenv("PATH");
  string new_path = string(HPCTOOLKIT_INSTALL_PREFIX) + "/bin" + ":" + path;
  setenv("PATH", new_path.c_str(), 1);

  // Construct full paths for hpcproflm and hpcstruct
  string hpcproflm_path;
  {
    char* p = getenv("HPCTOOLKIT_HPCPROFLM");
    hpcproflm_path = (p != NULL && p[0] != '\0')
      ? p : HPCTOOLKIT_INSTALL_PREFIX "/libexec/hpctoolkit/hpcproflm";
  }

  string hpcstruct_path;
  {
    char* p = getenv("HPCTOOLKIT_HPCSTRUCT");
    hpcstruct_path = (p != NULL && p[0] != '\0')
      ? p : HPCTOOLKIT_INSTALL_PREFIX "/bin/hpcstruct";
  }

  const std::string &exclude_val = args.exclude_val;
  const std::string &include_val  = args.include_val;

  string structs_dir = measurements_dir + "/structs";

  //--------------------------------------------------
  // show module files that will be analyzed and exit
  //--------------------------------------------------
  if (args.show_files) {
    run_proflm(hpcproflm_path, measurements_dir, exclude_val, include_val, "", true);
    exit(0);
  }

  //--------------------------------------------------
  // clean: remove generated files and exit
  //--------------------------------------------------
  if (args.make_clean) {
    cout << "INFO: Cleaning measurements directory" << endl;
    create_structs_directory(structs_dir);  // ensure it exists before scanning
    do_clean(measurements_dir, structs_dir);
    exit(0);
  }

  create_structs_directory(structs_dir);

  // Figure out how many threads and jobs are to be used
  unsigned int pthreads;
  unsigned int jobs;

  if (args.jobs == 0) { // not specified
    // Set the default: half the number of CPUs
    unsigned int hwthreads = cpuset_hwthreads();
    jobs    = std::max(hwthreads / 2, 1U);
    pthreads = std::min(jobs, 16U);
  } else {
    jobs    = (unsigned int)args.jobs;
    pthreads = jobs;
  }

  string cache_path;

  // Initialize the structure cache, if specified
  if (!args.nocache) {
    char *cpath = NULL;

    try {
      cpath = setup_cache_dir(args.cache_directory.c_str(), &args);
    } catch(const Diagnostics::FatalException &e) {
      exit(1);
    };

    if (cpath) {
      cache_path = cpath;
      if (!hpcstruct_cache_writable(cpath)) {
        DIAG_EMsg("hpcstruct cache directory " << cpath << " not writable");
        exit(1);
      }
    }
  }

  // two threads per small binary unless concurrency is 1
  int small_jobs    = (jobs >= 2) ? (int)(jobs / 2) : (int)jobs;
  int small_threads = (jobs == 1) ? 1 : 2;
  int large_jobs    = (int)(jobs / pthreads);   // LJOBS
  int large_threads = (int)pthreads;             // LTHREADS

  // Print informational messages
  cout << "INFO: Using a pool of " << jobs
       << " threads to analyze binaries in a measurement directory\n"
       << "INFO: Analyzing each large binary of >= " << args.parallel_analysis_threshold
       << " bytes in parallel using " << pthreads << " threads\n"
       << "INFO: Analyzing each small binary using " << small_threads
       << " thread" << ((small_threads > 1) ? "s" : "") << "\n" << endl;

  // Delete any stale all.lm so hpcproflm always regenerates it
  // (needed when --exclude/--include options have changed since the last run)
  string all_lm_file = measurements_dir + "/all.lm";
  if (unlink(all_lm_file.c_str()) < 0 && errno != ENOENT) {
    DIAG_EMsg("unable to unlink all.lm: " << strerror(errno));
  }

  // Run hpcproflm to identify load modules and write all.lm
  cout << "INFO: identifying load modules that need binary analysis\n";
  {
    int status = run_proflm(hpcproflm_path, measurements_dir,
                            exclude_val, include_val,
                            measurements_dir + "/all.lm", false);
    if (status == -1 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
      DIAG_EMsg("hpcproflm failed");
      exit(1);
    }
  }

  // Parse all.lm into BinaryInfo records
  std::vector<BinaryInfo> bins = read_all_lm(
    measurements_dir, structs_dir,
    args.compute_gpu_cfg,
    args.analyze_gpu_binaries,
    args.analyze_cpu_binaries
  );

  long par_size = args.parallel_analysis_threshold;

  // Pass 1: large binaries (size > par_size), more threads per job
  bool failed1 = run_analysis_pass(bins, par_size, /*large_pass=*/true,
                                   large_jobs, large_threads,
                                   hpcstruct_path, cache_path, args.nocache,
                                   measurements_dir, structs_dir,
                                   args.compute_gpu_cfg);

  // Pass 2: small binaries (size <= par_size), more concurrent jobs
  bool failed2 = run_analysis_pass(bins, par_size, /*large_pass=*/false,
                                   small_jobs, small_threads,
                                   hpcstruct_path, cache_path, args.nocache,
                                   measurements_dir, structs_dir,
                                   args.compute_gpu_cfg);

  if (failed1 || failed2) {
    DIAG_EMsg("Running hpcstruct on one or more binaries failed.");
    // Do NOT exit — match the -k keep-going behaviour of the old make.
  }

  // Write a blank line and exit
  std::cout << std::endl;
  exit(0);
}
