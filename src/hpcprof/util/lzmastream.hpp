// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*-

#ifndef HPCTOOLKIT_PROFILE_UTIL_LZMASTREAM_H
#define HPCTOOLKIT_PROFILE_UTIL_LZMASTREAM_H

#include <lzma.h>

#include <istream>
#include <streambuf>
#include <type_traits>

namespace hpctoolkit::util {

/// Normal ordinary streambuf to work with a single LZMA/XZ stream
///
/// Currently only input (decompression) is supported
class lzmastreambuf : public std::streambuf {
public:
  explicit lzmastreambuf(std::streambuf*);
  ~lzmastreambuf();
  int_type underflow() override;

private:
  std::streambuf* base;
  lzma_stream stream;
  char* in_buffer;
  char* in_dz_buffer;
  bool tail;
};

namespace detail {
class lzmastream_base {
protected:
  lzmastreambuf zbuf;
  lzmastream_base(std::streambuf* buf) : zbuf(buf) {};
};
} // namespace detail

/// Simple std::istream that passes bits through lzmastreambuf
class ilzmastream : virtual detail::lzmastream_base, public std::istream {
public:
  explicit ilzmastream(std::streambuf* buf)
      : detail::lzmastream_base(buf), std::ios(&zbuf), std::istream(&zbuf) {};
  ~ilzmastream() = default;
};

} // namespace hpctoolkit::util

#endif // HPCTOOLKIT_PROFILE_UTIL_LZMASTREAM_H
