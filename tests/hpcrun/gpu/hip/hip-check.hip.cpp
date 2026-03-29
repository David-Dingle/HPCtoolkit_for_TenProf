// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// Small helper program that exits 77 (the Automake/Meson "skip" code) when no
// ROCm/HIP GPU devices are discoverable at runtime.  The ROCm tests use this
// as an early-exit guard so that they are reported as SKIP rather than FAIL on
// machines that have the ROCm libraries installed but no compatible hardware
// (or no driver loaded).

#include <hip/hip_runtime.h>

#include <cstdlib>
#include <iostream>

int main() {
  int device_count = 0;
  hipError_t err = hipGetDeviceCount(&device_count);
  if (err != hipSuccess) {
    std::cerr << "hip-check: hipGetDeviceCount() failed: " << hipGetErrorString(err)
              << " – no ROCm/HIP support available\n";
    return 77;
  }
  if (device_count == 0) {
    std::cerr << "hip-check: no ROCm/HIP GPU devices found – skipping tests\n";
    return 77;
  }
  return 0;
}
