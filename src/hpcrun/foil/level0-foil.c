// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

//******************************************************************************
// system includes
//******************************************************************************

#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <threads.h>

//******************************************************************************
// hpctoolkit includes
//******************************************************************************

#include "../hpcrun-sonames.h"
#include "common.h"
#include "level0-private.h"
#include "level0.h"

//******************************************************************************
// private variables
//******************************************************************************

static const struct hpcrun_foil_appdispatch_level0* dispatch_var = NULL;

static const char* dlmopen_error_format =
    "ERROR: hpcrun failed to open a library needed to support Level0 monitoring\n"
    "dlerror: '%s'\n";

static const char* dlsym_error_format =
    "ERROR: hpcrun failed to find a symbol needed to support Level0 monitoring: %s\n";

//******************************************************************************
// private operations
//******************************************************************************

static void init_dispatch(void) {
  void* handle = dlmopen(LM_ID_BASE, HPCRUN_DLOPEN_LEVEL0_SO,
                         RTLD_NOW | RTLD_GLOBAL | RTLD_DEEPBIND);
  if (handle == NULL) {
    fprintf(stderr, dlmopen_error_format, dlerror());
    exit(-1);
  }
  dispatch_var = dlsym(handle, "hpcrun_dispatch_level0");
  if (dispatch_var == NULL) {
    fprintf(stderr, dlsym_error_format, dlerror());
    exit(-1);
  }
}

static const struct hpcrun_foil_appdispatch_level0* dispatch(void) {
  static once_flag once = ONCE_FLAG_INIT;
  call_once(&once, init_dispatch);
  return dispatch_var;
}

//******************************************************************************
// interface operations
//******************************************************************************

ze_result_t f_zeInit(ze_init_flag_t flags) { return dispatch()->zeInit(flags); }
ze_result_t f_zeDriverGet(uint32_t* pCount, ze_driver_handle_t* phDriver) {
  return dispatch()->zeDriverGet(pCount, phDriver);
}
ze_result_t f_zeDriverGetExtensionFunctionAddress(ze_driver_handle_t hDriver,
                                                  const char* name,
                                                  void** ppFunctionAddress) {
  return dispatch()->zeDriverGetExtensionFunctionAddress(hDriver, name,
                                                         ppFunctionAddress);
}
ze_result_t f_zeDeviceGet(ze_driver_handle_t hDriver, uint32_t* pCount,
                          ze_device_handle_t* phDevices) {
  return dispatch()->zeDeviceGet(hDriver, pCount, phDevices);
}
ze_result_t f_zeDeviceGetProperties(ze_device_handle_t hDevice,
                                    ze_device_properties_t* pDeviceProperties) {
  return dispatch()->zeDeviceGetProperties(hDevice, pDeviceProperties);
}
ze_result_t f_zeEventCreate(ze_event_pool_handle_t hEventPool,
                            const ze_event_desc_t* desc, ze_event_handle_t* phEvent) {
  return dispatch()->zeEventCreate(hEventPool, desc, phEvent);
}
ze_result_t f_zeEventDestroy(ze_event_handle_t hEvent) {
  return dispatch()->zeEventDestroy(hEvent);
}
ze_result_t f_zeEventPoolCreate(ze_context_handle_t hContext,
                                const ze_event_pool_desc_t* desc, uint32_t numDevices,
                                ze_device_handle_t* phDevices,
                                ze_event_pool_handle_t* phEventPool) {
  return dispatch()->zeEventPoolCreate(hContext, desc, numDevices, phDevices,
                                       phEventPool);
}
ze_result_t f_zeEventPoolDestroy(ze_event_pool_handle_t hEventPool) {
  return dispatch()->zeEventPoolDestroy(hEventPool);
}
ze_result_t f_zeEventQueryStatus(ze_event_handle_t hEvent) {
  return dispatch()->zeEventQueryStatus(hEvent);
}
ze_result_t f_zeEventQueryKernelTimestamp(ze_event_handle_t hEvent,
                                          ze_kernel_timestamp_result_t* dstptr) {
  return dispatch()->zeEventQueryKernelTimestamp(hEvent, dstptr);
}
ze_result_t f_zeEventQueryKernelTimestampsExt(
    ze_event_handle_t hEvent, ze_device_handle_t hDevice, uint32_t* pCount,
    ze_event_query_kernel_timestamps_results_ext_properties_t* pResults) {
  return dispatch()->zeEventQueryKernelTimestampsExt(hEvent, hDevice, pCount, pResults);
}
ze_result_t
f_zeMemGetAllocProperties(ze_context_handle_t hContext, const void* ptr,
                          ze_memory_allocation_properties_t* pMemAllocProperties,
                          ze_device_handle_t* phDevice) {
  return dispatch()->zeMemGetAllocProperties(hContext, ptr, pMemAllocProperties,
                                             phDevice);
}
ze_result_t f_zeCommandListAppendLaunchKernel(ze_command_list_handle_t hCommandList,
                                              ze_kernel_handle_t hKernel,
                                              const ze_group_count_t* pLaunchFuncArgs,
                                              ze_event_handle_t hSignalEvent,
                                              uint32_t numWaitEvents,
                                              ze_event_handle_t* phWaitEvents) {
  return dispatch()->zeCommandListAppendLaunchKernel(hCommandList, hKernel,
                                                     pLaunchFuncArgs, hSignalEvent,
                                                     numWaitEvents, phWaitEvents);
}
ze_result_t f_zeCommandListAppendMemoryCopy(ze_command_list_handle_t hCommandList,
                                            void* dstptr, const void* srcptr,
                                            size_t size, ze_event_handle_t hSignalEvent,
                                            uint32_t numWaitEvents,
                                            ze_event_handle_t* phWaitEvents) {
  return dispatch()->zeCommandListAppendMemoryCopy(
      hCommandList, dstptr, srcptr, size, hSignalEvent, numWaitEvents, phWaitEvents);
}
ze_result_t f_zeCommandListCreate(ze_context_handle_t hContext,
                                  ze_device_handle_t hDevice,
                                  const ze_command_list_desc_t* desc,
                                  ze_command_list_handle_t* phCommandList) {
  return dispatch()->zeCommandListCreate(hContext, hDevice, desc, phCommandList);
}
ze_result_t f_zeCommandListCreateImmediate(ze_context_handle_t hContext,
                                           ze_device_handle_t hDevice,
                                           const ze_command_queue_desc_t* desc,
                                           ze_command_list_handle_t* phCommandList) {
  return dispatch()->zeCommandListCreateImmediate(hContext, hDevice, desc,
                                                  phCommandList);
}
ze_result_t f_zeCommandListDestroy(ze_command_list_handle_t hCommandList) {
  return dispatch()->zeCommandListDestroy(hCommandList);
}
ze_result_t f_zeCommandListReset(ze_command_list_handle_t hCommandList) {
  return dispatch()->zeCommandListReset(hCommandList);
}
ze_result_t f_zeCommandQueueExecuteCommandLists(
    ze_command_queue_handle_t hCommandQueue, uint32_t numCommandLists,
    ze_command_list_handle_t* phCommandLists, ze_fence_handle_t hFence) {
  return dispatch()->zeCommandQueueExecuteCommandLists(hCommandQueue, numCommandLists,
                                                       phCommandLists, hFence);
}
ze_result_t f_zeEventHostReset(ze_event_handle_t hEvent) {
  return dispatch()->zeEventHostReset(hEvent);
}
ze_result_t f_zeModuleCreate(ze_context_handle_t hContext, ze_device_handle_t hDevice,
                             const ze_module_desc_t* desc, ze_module_handle_t* phModule,
                             ze_module_build_log_handle_t* phBuildLog) {
  return dispatch()->zeModuleCreate(hContext, hDevice, desc, phModule, phBuildLog);
}
ze_result_t f_zeModuleDestroy(ze_module_handle_t hModule) {
  return dispatch()->zeModuleDestroy(hModule);
}
ze_result_t f_zeKernelCreate(ze_module_handle_t hModule, const ze_kernel_desc_t* desc,
                             ze_kernel_handle_t* phKernel) {
  return dispatch()->zeKernelCreate(hModule, desc, phKernel);
}
ze_result_t f_zeKernelDestroy(ze_kernel_handle_t hKernel) {
  return dispatch()->zeKernelDestroy(hKernel);
}
ze_result_t f_zeFenceDestroy(ze_fence_handle_t hFence) {
  return dispatch()->zeFenceDestroy(hFence);
}
ze_result_t f_zeFenceReset(ze_fence_handle_t hFence) {
  return dispatch()->zeFenceReset(hFence);
}
ze_result_t f_zeCommandQueueSynchronize(ze_command_queue_handle_t hCommandQueue,
                                        uint64_t timeout) {
  return dispatch()->zeCommandQueueSynchronize(hCommandQueue, timeout);
}
ze_result_t f_zeKernelGetName(ze_kernel_handle_t hKernel, size_t* pSize, char* pName) {
  return dispatch()->zeKernelGetName(hKernel, pSize, pName);
}
ze_result_t f_zetModuleGetDebugInfo(zet_module_handle_t hModule,
                                    zet_module_debug_info_format_t format,
                                    size_t* pSize, uint8_t* pDebugInfo) {
  return dispatch()->zetModuleGetDebugInfo(hModule, format, pSize, pDebugInfo);
}
ze_result_t f_zeDeviceGetGlobalTimestamps(ze_device_handle_t hDevice,
                                          uint64_t* hostTimestamp,
                                          uint64_t* deviceTimestamp) {
  return dispatch()->zeDeviceGetGlobalTimestamps(hDevice, hostTimestamp,
                                                 deviceTimestamp);
}
ze_result_t f_zetMetricGroupGet(zet_device_handle_t hDevice, uint32_t* pCount,
                                zet_metric_group_handle_t* phMetricGroups) {
  return dispatch()->zetMetricGroupGet(hDevice, pCount, phMetricGroups);
}
ze_result_t f_zetMetricGroupGetProperties(zet_metric_group_handle_t hMetricGroup,
                                          zet_metric_group_properties_t* pProperties) {
  return dispatch()->zetMetricGroupGetProperties(hMetricGroup, pProperties);
}
ze_result_t f_zeContextDestroy(ze_context_handle_t hContext) {
  return dispatch()->zeContextDestroy(hContext);
}
ze_result_t f_zeContextCreate(ze_driver_handle_t hDriver, const ze_context_desc_t* desc,
                              ze_context_handle_t* phContext) {
  return dispatch()->zeContextCreate(hDriver, desc, phContext);
}
ze_result_t f_zeDeviceGetSubDevices(ze_device_handle_t hDevice, uint32_t* pCount,
                                    ze_device_handle_t* phSubdevices) {
  return dispatch()->zeDeviceGetSubDevices(hDevice, pCount, phSubdevices);
}
ze_result_t f_zeDeviceGetRootDevice(ze_device_handle_t hDevice,
                                    ze_device_handle_t* phRootDevice) {
  return dispatch()->zeDeviceGetRootDevice(hDevice, phRootDevice);
}
ze_result_t f_zeDriverGetApiVersion(ze_driver_handle_t hDriver,
                                    ze_api_version_t* version) {
  return dispatch()->zeDriverGetApiVersion(hDriver, version);
}
ze_result_t f_zzeEventHostSynchronize(ze_event_handle_t hEvent, uint64_t timeout) {
  return dispatch()->zeEventHostSynchronize(hEvent, timeout);
}
ze_result_t f_zeEventHostSignal(ze_event_handle_t hEvent) {
  return dispatch()->zeEventHostSignal(hEvent);
}
ze_result_t f_zeModuleGetKernelNames(ze_module_handle_t hModule, uint32_t* pCount,
                                     const char** pNames) {
  return dispatch()->zeModuleGetKernelNames(hModule, pCount, pNames);
}
ze_result_t f_zeModuleGetFunctionPointer(ze_module_handle_t hModule,
                                         const char* pFunctionName,
                                         void** pfnFunction) {
  return dispatch()->zeModuleGetFunctionPointer(hModule, pFunctionName, pfnFunction);
}
ze_result_t f_zeKernelGetProperties(ze_kernel_handle_t hKernel,
                                    ze_kernel_properties_t* pKernelProperties) {
  return dispatch()->zeKernelGetProperties(hKernel, pKernelProperties);
}
ze_result_t f_zeCommandListGetDeviceHandle(ze_command_list_handle_t hCommandList,
                                           ze_device_handle_t* phDevice) {
  return dispatch()->zeCommandListGetDeviceHandle(hCommandList, phDevice);
}
ze_result_t f_zetMetricGet(zet_metric_group_handle_t hMetricGroup, uint32_t* pCount,
                           zet_metric_handle_t* phMetrics) {
  return dispatch()->zetMetricGet(hMetricGroup, pCount, phMetrics);
}
ze_result_t f_zetMetricGetProperties(zet_metric_handle_t hMetric,
                                     zet_metric_properties_t* pProperties) {
  return dispatch()->zetMetricGetProperties(hMetric, pProperties);
}
ze_result_t
f_zetContextActivateMetricGroups(zet_context_handle_t hContext,
                                 zet_device_handle_t hDevice, uint32_t count,
                                 zet_metric_group_handle_t* phMetricGroups) {
  return dispatch()->zetContextActivateMetricGroups(hContext, hDevice, count,
                                                    phMetricGroups);
}
ze_result_t f_zetMetricStreamerOpen(zet_context_handle_t hContext,
                                    zet_device_handle_t hDevice,
                                    zet_metric_group_handle_t hMetricGroup,
                                    zet_metric_streamer_desc_t* desc,
                                    ze_event_handle_t hNotificationEvent,
                                    zet_metric_streamer_handle_t* phMetricStreamer) {
  return dispatch()->zetMetricStreamerOpen(hContext, hDevice, hMetricGroup, desc,
                                           hNotificationEvent, phMetricStreamer);
}
ze_result_t f_zetMetricStreamerClose(zet_metric_streamer_handle_t hMetricStreamer) {
  return dispatch()->zetMetricStreamerClose(hMetricStreamer);
}
ze_result_t
f_zetMetricGroupGetzetMetricGroupGet(zet_device_handle_t hDevice, uint32_t* pCount,
                                     zet_metric_group_handle_t* phMetricGroups) {
  return dispatch()->zetMetricGroupGet(hDevice, pCount, phMetricGroups);
}
ze_result_t f_zetMetricStreamerReadData(zet_metric_streamer_handle_t hMetricStreamer,
                                        uint32_t maxReportCount, size_t* pRawDataSize,
                                        uint8_t* pRawData) {
  return dispatch()->zetMetricStreamerReadData(hMetricStreamer, maxReportCount,
                                               pRawDataSize, pRawData);
}
ze_result_t f_zetMetricGroupCalculateMultipleMetricValuesExp(
    zet_metric_group_handle_t hMetricGroup, zet_metric_group_calculation_type_t type,
    size_t rawDataSize, const uint8_t* pRawData, uint32_t* pSetCount,
    uint32_t* pTotalMetricValueCount, uint32_t* pMetricCounts,
    zet_typed_value_t* pMetricValues) {
  return dispatch()->zetMetricGroupCalculateMultipleMetricValuesExp(
      hMetricGroup, type, rawDataSize, pRawData, pSetCount, pTotalMetricValueCount,
      pMetricCounts, pMetricValues);
}
ze_result_t f_zelTracerSetPrologues(zel_tracer_handle_t hTracer,
                                    zel_core_callbacks_t* pCoreCbs) {
  return dispatch()->zelTracerSetPrologues(hTracer, pCoreCbs);
}
ze_result_t f_zelTracerSetEpilogues(zel_tracer_handle_t hTracer,
                                    zel_core_callbacks_t* pCoreCbs) {
  return dispatch()->zelTracerSetEpilogues(hTracer, pCoreCbs);
}
ze_result_t f_zelTracerSetEnabled(zel_tracer_handle_t hTracer, ze_bool_t enable) {
  return dispatch()->zelTracerSetEnabled(hTracer, enable);
}
ze_result_t f_zelTracerCreate(const zel_tracer_desc_t* desc,
                              zel_tracer_handle_t* phTracer) {
  return dispatch()->zelTracerCreate(desc, phTracer);
}
ze_result_t f_zelTracerDestroy(zel_tracer_handle_t hTracer) {
  return dispatch()->zelTracerDestroy(hTracer);
}
