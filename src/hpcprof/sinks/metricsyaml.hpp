// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*-

#ifndef HPCTOOLKIT_PROFILE_SINKS_MetricsYAML_H
#define HPCTOOLKIT_PROFILE_SINKS_MetricsYAML_H

#include "../sink.hpp"

#include <iosfwd>

namespace hpctoolkit::sinks {

/// ProfileSink to generate the metrics/*.yaml files for an HPCToolkit database.
class MetricsYAML final : public ProfileSink {
public:
  ~MetricsYAML() = default;

  /// Constructor, with a reference to the output database directory.
  MetricsYAML(stdshim::filesystem::path);

  // No-op write(), everything is performed during the attributes wavefront.
  void write() override {};

  void notifyWavefront(DataClass) override;

  DataClass accepts() const noexcept override {
    using namespace hpctoolkit::literals::data;
    return attributes;
  }
  DataClass wavefronts() const noexcept override { return accepts(); }
  ExtensionClass requirements() const noexcept override { return {}; }

  /// Emit the standard metric hierarchy YAML to the given stream.
  /// Exposed as public to allow direct invocation from unit tests without
  /// going through the filesystem-writing notifyWavefront() path.
  void standard(std::ostream&);

private:
  stdshim::filesystem::path dir;
};

} // namespace hpctoolkit::sinks

#endif // HPCTOOLKIT_PROFILE_SINKS_MetricsYAML_H
