// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0
//
// SPDX-License-Identifier: MIT
// Copyright (C) 2024 Intel Corporation
// This file was inspired by and uses some code fragments from Intel's
// MIT-licensed pti-gpu (https://github.com/intel/pti-gpu)

// -*-Mode: C++;-*-

//*****************************************************************************
// local includes
//*****************************************************************************

#include "level0-driver.hpp"
#include "level0-pc-api-receiver.hpp"


//******************************************************************************
// private operations
//******************************************************************************

static uint32_t
fetchDriverCount
(
)
{
  uint32_t driver_count = 0;
  ze_result_t status = f_zeDriverGet(&driver_count, nullptr);
  level0_check_result(status, __LINE__);
  return driver_count;
}

static std::vector<ze_driver_handle_t>
fetchDriverHandles
(
)
{
  uint32_t driver_count = fetchDriverCount();
  if (driver_count == 0) {
    return {};
  }

  std::vector<ze_driver_handle_t> drivers(driver_count);
  ze_result_t status = f_zeDriverGet(&driver_count, drivers.data());
  level0_check_result(status, __LINE__);

  return drivers;
}

static void
fetchDriverVersion
(
  ze_driver_handle_t driver,
  ze_api_version_t& version
)
{
  if (driver == nullptr) {
    pcsampling::error("Null driver handle passed to fetchDriverVersion");
    // Set version to a known invalid value to indicate error condition
    // ZE_API_VERSION_FORCE_UINT32 is defined by Level Zero API as a special constant
    // that represents an invalid or uninitialized version
    version = ZE_API_VERSION_FORCE_UINT32;
    return;
  }

  ze_result_t status = f_zeDriverGetApiVersion(driver, &version);
  if (status != ZE_RESULT_SUCCESS) {
    pcsampling::error("Failed to get driver API version: %s", ze_result_to_string(status));
    // Set version to a known invalid value to indicate error condition
    version = ZE_API_VERSION_FORCE_UINT32;
  }
}

static bool
validateAndPrintDriverVersion
(
  const ze_api_version_t version,
  uint32_t requiredMajor,
  uint32_t requiredMinor,
  bool printVersion
)
{
  uint32_t major = ZE_MAJOR_VERSION(version);
  uint32_t minor = ZE_MINOR_VERSION(version);

  if (printVersion) {
    pcsampling::warn("Level Zero API version: %u.%u", major, minor);
  }

  // Verify that the driver version is acceptable.
  if ((major < requiredMajor) || (major == requiredMajor && minor < requiredMinor)) {
    pcsampling::error("Level Zero API version %u.%u is lower than required %u.%u",
                      major, minor, requiredMajor, requiredMinor);
    return false;
  }

  return true;
}

//*****************************************************************************
// Interface Operations
//*****************************************************************************

void
level0GetVersion
(
  ze_api_version_t& version
)
{
  auto drivers = level0GetDrivers();
  if (drivers.empty()) {
    pcsampling::error("No Level Zero drivers available");
    // Set version to a known invalid value to indicate error condition
    version = ZE_API_VERSION_FORCE_UINT32;
    return;
  }

  fetchDriverVersion(drivers[0], version);
}

std::vector<ze_driver_handle_t>
level0GetDrivers
(
)
{
  return fetchDriverHandles();
}

bool
level0CheckDriverVersion
(
  uint32_t requiredMajor,
  uint32_t requiredMinor,
  bool printVersion
)
{
  ze_api_version_t version;
  level0GetVersion(version);
  return validateAndPrintDriverVersion(version, requiredMajor, requiredMinor, printVersion);
}
