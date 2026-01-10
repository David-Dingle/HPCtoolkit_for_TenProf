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

#include "level0-metric.hpp"
#include "level0-pc-api-receiver.hpp"


//*****************************************************************************
// private operations
//*****************************************************************************

static uint32_t
getNumberOfMetricGroups
(
  ze_device_handle_t device
)
{
  // Retrieve the number of metric groups available for the given device
  uint32_t num_groups = 0;
  ze_result_t status = f_zetMetricGroupGet(device, &num_groups, nullptr);
  level0_check_result(status, __LINE__);
  return num_groups;
}

static std::vector<zet_metric_group_handle_t>
getMetricGroups
(
  ze_device_handle_t device,
  uint32_t num_groups
)
{
  // Retrieve all metric group handles for the given device
  std::vector<zet_metric_group_handle_t> groups(num_groups, nullptr);
  ze_result_t status = f_zetMetricGroupGet(device, &num_groups, groups.data());
  level0_check_result(status, __LINE__);
  return groups;
}

static zet_metric_group_properties_t
getMetricGroupProperties
(
  zet_metric_group_handle_t group
)
{
  // Retrieve the properties of a metric group
  zet_metric_group_properties_t group_props{};
  group_props.stype = ZET_STRUCTURE_TYPE_METRIC_GROUP_PROPERTIES;
  ze_result_t status = f_zetMetricGroupGetProperties(group, &group_props);
  level0_check_result(status, __LINE__);
  return group_props;
}

static bool
isMatchingMetricGroup
(
  const zet_metric_group_properties_t& group_props,
  const std::string& metric_group_name
)
{
  return (group_props.name == metric_group_name) &&
         (group_props.samplingType & ZET_METRIC_GROUP_SAMPLING_TYPE_FLAG_TIME_BASED);
}

static zet_metric_group_handle_t
findMatchingMetricGroup
(
  const std::vector<zet_metric_group_handle_t>& groups,
  const std::string& metric_group_name
)
{
  // Find the metric group handle that matches the specified name and properties
  for (auto& current_group : groups) {
    zet_metric_group_properties_t group_props = getMetricGroupProperties(current_group);
    if (isMatchingMetricGroup(group_props, metric_group_name)) {
      return current_group;
    }
  }
  return nullptr;
}

static EuStalls
createEuStalls
(
  const zet_typed_value_t* value
)
{
  // Create an EuStalls structure from an array of metric values
  return {
    .active_    = value[1].value.ui64,
    .control_   = value[2].value.ui64,
    .pipe_      = value[3].value.ui64,
    .send_      = value[4].value.ui64,
    .dist_      = value[5].value.ui64,
    .sbid_      = value[6].value.ui64,
    .sync_      = value[7].value.ui64,
    .insfetch_  = value[8].value.ui64,
    .other_     = value[9].value.ui64
  };
}

static void
updateExistingEuStalls
(
  EuStalls& existing,
  const EuStalls& stall
)
{
  // Update an existing EuStalls structure by accumulating values from another
  existing.active_   += stall.active_;
  existing.control_  += stall.control_;
  existing.pipe_     += stall.pipe_;
  existing.send_     += stall.send_;
  existing.dist_     += stall.dist_;
  existing.sbid_     += stall.sbid_;
  existing.sync_     += stall.sync_;
  existing.insfetch_ += stall.insfetch_;
  existing.other_    += stall.other_;
}

// Intel GPU kernel address space constants
constexpr uint64_t GPU_KERNEL_BASE = 0x800000000000ULL;  // Intel GPU kernel address base
constexpr uint32_t GPU_OFFSET_MASK = 0xFFFFFFFF;         // 32-bit offset within kernel space
constexpr uint64_t TILE_ID_SHIFT = 48;                   // Use bits 48-63 for tile ID (IP uses bits 0-47)

static void
processMetricSample
(
  const zet_typed_value_t* value,
  std::map<uint64_t, EuStalls>& eustalls,
  uint32_t tile_index
)
{
  // Process a single metric sample and update the EuStalls map accordingly
  // Compute low instruction pointer (IP) value (left shift to restore 8-byte alignment)
  uint64_t low_ip = (value[0].value.ui64 << 3);
  if (low_ip == 0) return;

  // Combine base address with offset and encode tile index in high bits
  // Bits 0-47: actual IP address, Bits 48-63: tile index
  uint64_t full_ip = GPU_KERNEL_BASE | (low_ip & GPU_OFFSET_MASK) | ((uint64_t)tile_index << TILE_ID_SHIFT);

  EuStalls stall = createEuStalls(value);
  auto [it, inserted] = eustalls.try_emplace(full_ip, stall);
  if (!inserted) {
    updateExistingEuStalls(it->second, stall);
  }
}

static bool
calculateMetricValues
(
  zet_metric_group_handle_t metric_group,
  int raw_size,
  const std::vector<uint8_t>& raw_metrics,
  std::vector<uint32_t>& samples,
  std::vector<zet_typed_value_t>& metrics
)
{
  uint32_t num_samples = 0;
  uint32_t num_metrics = 0;

  // IMPORTANT: The num_samples value returned by
  // callZetMetricGroupCalculateMultipleMetricValuesExp depends on the device
  // hierarchy configuration:
  // - Explicit scaling (ZE_FLAT_DEVICE_HIERARCHY=flat):
  //   num_samples = 1
  //   Each tile is an independent device with its own metric streamer
  // - Implicit scaling (ZE_FLAT_DEVICE_HIERARCHY=composite or unset):
  //   num_samples = number of tiles per GPU
  //   Each root device's metric streamer collects data from all its tiles
  //   samples[0] contains data from tile 0, samples[1] from tile 1, etc.

  // First call: get the number of samples and metrics.
  ze_result_t status = f_zetMetricGroupCalculateMultipleMetricValuesExp(
    metric_group, ZET_METRIC_GROUP_CALCULATION_TYPE_METRIC_VALUES,
    raw_size, raw_metrics.data(), &num_samples, &num_metrics,
    nullptr, nullptr);

  if (status != ZE_RESULT_SUCCESS) {
    return false;
  }

  if (num_samples == 0 || num_metrics == 0) {
    return true;
  }

  // Resize the vectors to hold the results.
  samples.resize(num_samples);
  metrics.resize(num_metrics);

  // Second call: retrieve the calculated metric values.
  status = f_zetMetricGroupCalculateMultipleMetricValuesExp(
    metric_group, ZET_METRIC_GROUP_CALCULATION_TYPE_METRIC_VALUES,
    raw_size, raw_metrics.data(), &num_samples, &num_metrics,
    samples.data(), metrics.data());

  if (status != ZE_RESULT_SUCCESS && status != ZE_RESULT_WARNING_DROPPED_DATA) {
    return false;
  }
  return true;
}

static void
processSampleBlock
(
  const zet_typed_value_t* sample_data,
  uint32_t sample_size,
  uint32_t metrics_per_sample,
  std::map<uint64_t, EuStalls>& eustalls,
  uint32_t tile_index  // Tile index for attribution
)
{
  // Process a block of metric samples for a single sample set
  for (uint32_t j = 0; j < sample_size; j += metrics_per_sample) {
    processMetricSample(sample_data + j, eustalls, tile_index);
  }
}


//******************************************************************************
// interface operations
//******************************************************************************

void
level0GetMetricGroup
(
  ze_device_handle_t device,
  const std::string& metric_group_name,
  zet_metric_group_handle_t& group
)
{
  // Retrieve a matching metric group handle based on the metric group name
  uint32_t num_groups = getNumberOfMetricGroups(device);
  if (num_groups == 0) {
    pcsampling::warn("No metric groups found");
    group = nullptr;
    return;
  }

  std::vector<zet_metric_group_handle_t> groups = getMetricGroups(device, num_groups);
  group = findMatchingMetricGroup(groups, metric_group_name);
  if (group == nullptr) {
    pcsampling::error("Invalid metric group %s", metric_group_name.c_str());
    // Leave group as nullptr to indicate failure
    // Caller should check if group is valid before using it
  }
}

uint64_t
level0MetricStreamerReadData
(
  zet_metric_streamer_handle_t streamer,
  std::vector<uint8_t>& storage,
  uint64_t max_size
)
{
  // Read metric streamer data while ensuring the data does not exceed a maximum size
  uint64_t actual_data_size = 0;
  // First call: determine the available data size
  ze_result_t status = f_zetMetricStreamerReadData(streamer, UINT32_MAX, &actual_data_size, nullptr);
  level0_check_result(status, __LINE__);
  if (actual_data_size == 0) {
    // No data available yet, which is valid
    return 0;
  }

  // If available data exceeds our storage size, truncate and warn
  if (actual_data_size > max_size) {
    actual_data_size = max_size;
    pcsampling::warn("Metric samples dropped.");
  }

  // Second call: read the data into the storage buffer
  status = f_zetMetricStreamerReadData(streamer, UINT32_MAX, &actual_data_size, storage.data());
  level0_check_result(status, __LINE__);
  return actual_data_size;
}

void
level0MetricGroupCalculateMultipleMetricValuesExp
(
  zet_metric_group_handle_t metric_group,
  int raw_size,
  const std::vector<uint8_t>& raw_metrics,
  std::vector<uint32_t>& samples,
  std::vector<zet_typed_value_t>& metrics
)
{
  // Calculate multiple metric values from raw metric data
  bool success = calculateMetricValues(metric_group, raw_size, raw_metrics, samples, metrics);
  if (!success) {
    pcsampling::warn("Unable to calculate metrics");
    samples.clear();
    metrics.clear();
  }
}

void
level0ProcessMetrics
(
  const std::vector<std::string>& metric_list,
  const std::vector<uint32_t>& samples,
  const std::vector<zet_typed_value_t>& metrics,
  std::map<uint64_t, EuStalls>& eustalls,
  uint32_t gpu_id  // GPU ID for computing global tile ID
)
{
  // Process the raw metric values and update the EuStalls map
  // The samples array structure depends on device hierarchy:
  // - Explicit scaling (ZE_FLAT_DEVICE_HIERARCHY=flat): samples.size()=1, all data in samples[0]
  //   Global tile ID = gpu_id (since each tile is its own device)
  // - Implicit scaling: samples.size()=tiles_per_gpu, samples[i] contains data from tile i
  //   Global tile ID = gpu_id * tiles_per_gpu + sample_index
  const zet_typed_value_t* value = metrics.data();
  uint32_t metrics_per_sample = static_cast<uint32_t>(metric_list.size());
  uint32_t tiles_per_gpu = static_cast<uint32_t>(samples.size());

  for (uint32_t i = 0; i < samples.size(); ++i) {
    uint32_t sample_size = samples[i];
    // Calculate global tile ID:
    // - Implicit scaling: gpu_id * tiles_per_gpu + tile_index_within_gpu
    // - Explicit scaling: gpu_id (each tile is its own device)
    uint32_t global_tile_id = (tiles_per_gpu > 1) ? (gpu_id * tiles_per_gpu + i) : gpu_id;
    processSampleBlock(value, sample_size, metrics_per_sample, eustalls, global_tile_id);
    value += sample_size;
  }
}
