// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// TenProf: expose libstdc++ std::hash<std::string> to the C PC-sampling
// collector, so the pystates_hash it computes is byte-for-byte identical to the
// one redshow's torch_view writes (redshow uses std::hash<std::string>{}). The
// two runs MUST hash the same string with the same hash to join.

#include <cstddef>
#include <cstdint>
#include <string>

extern "C" uint64_t
pc_sampling_std_string_hash(const char *s, size_t n)
{
  return (uint64_t)std::hash<std::string>{}(std::string(s, n));
}
